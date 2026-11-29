/*
 * exec.c — Реализация исполнения AST через системные вызовы POSIX.
 */
#include "exec.h"
#include "builtins.h"
#include "jobs.h"
#include "redir.h"
#include "signals.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int exec_node(const ASTNode *node, int last_status, bool *should_exit, int *exit_code, bool background);

static void close_fd_eintr(int fd) {
    if (fd < 0) {
        return;
    }
    int res;
    do {
        res = close(fd);
    } while (res == -1 && errno == EINTR);
}

static int dup2_fd_eintr(int oldfd, int newfd) {
    int res;
    do {
        res = dup2(oldfd, newfd);
    } while (res == -1 && errno == EINTR);
    return res;
}

/* Запуск команды в дочернем процессе (после fork, установки pgid и настройки pipe). */
[[noreturn]] static void run_command_in_child(const ASTNode *cmd_node, int last_status) {
    signals_reset_child();

    if (cmd_node->type == NODE_SIMPLE) {
        if (redir_apply(&cmd_node->data.simple.redirs) == -1) {
            _exit(1);
        }

        char *const *argv = cmd_node->data.simple.argv;
        size_t argc = cmd_node->data.simple.argc;

        if (builtin_is_builtin(argv[0])) {
            bool dummy_exit = false;
            int dummy_code = 0;
            int status = builtin_exec(argv, argc, last_status, &dummy_exit, &dummy_code);
            fflush(stdout);
            fflush(stderr);
            _exit(status);
        }

        execvp(argv[0], argv);
        int err = errno;
        fprintf(stderr, "mysh: %s: %s\n", argv[0], strerror(err));
        _exit(err == ENOENT ? 127 : 126);
    }

    if (cmd_node->type == NODE_SUBSHELL) {
        if (redir_apply(&cmd_node->data.subshell.redirs) == -1) {
            _exit(1);
        }
        bool sub_exit = false;
        int sub_code = 0;
        int status = exec_node(cmd_node->data.subshell.body, last_status, &sub_exit, &sub_code, false);
        fflush(stdout);
        fflush(stderr);
        _exit(sub_exit ? sub_code : status);
    }

    /* Произвольный узел в фоне (например, `(a && b) &`) */
    bool sub_exit = false;
    int sub_code = 0;
    int status = exec_node(cmd_node, last_status, &sub_exit, &sub_code, false);
    fflush(stdout);
    fflush(stderr);
    _exit(sub_exit ? sub_code : status);
}

/* Выполнение одиночной команды (встроенной, внешней или подоболочки). */
static int exec_single_command(const ASTNode *cmd_node, int last_status, bool *should_exit, int *exit_code, bool background) {
    /* Встроенная команда без конвейера и не в фоне выполняется в процессе самого mysh */
    if (!background && cmd_node->type == NODE_SIMPLE && builtin_is_builtin(cmd_node->data.simple.argv[0])) {
        SavedFds saved;
        if (redir_save_and_apply(&cmd_node->data.simple.redirs, &saved) == -1) {
            return 1;
        }
        int status = builtin_exec(cmd_node->data.simple.argv, cmd_node->data.simple.argc,
                                  last_status, should_exit, exit_code);
        redir_restore(&saved);
        return status;
    }

    char *job_str = ast_to_string(cmd_node);
    fflush(stdout);
    fflush(stderr);

    sigset_t old_mask;
    signals_block_sigchld(&old_mask);

    pid_t pid = fork();
    if (pid == -1) {
        signals_restore_mask(&old_mask);
        fprintf(stderr, "mysh: fork: %s\n", strerror(errno));
        free(job_str);
        return 1;
    }

    if (pid == 0) {
        setpgid(0, 0);
        if (!background && jobs_is_interactive()) {
            tcsetpgrp(STDIN_FILENO, getpid());
        }
        run_command_in_child(cmd_node, last_status);
    }

    /* Родительский процесс */
    setpgid(pid, pid);
    int job_id = jobs_add(pid, &pid, 1, job_str, !background);
    free(job_str);
    signals_restore_mask(&old_mask);

    if (job_id < 0) {
        return 1;
    }

    if (background) {
        printf("[%d] %d\n", job_id, (int)pid);
        fflush(stdout);
        return 0;
    }

    return jobs_wait_foreground(job_id);
}

/* Выполнение конвейера из произвольного числа команд (N >= 1). */
static int exec_pipeline(const ASTNode *pipe_node, int last_status, bool *should_exit, int *exit_code, bool background) {
    size_t n = pipe_node->data.pipeline.count;
    if (n == 0) {
        return 0;
    }
    if (n == 1) {
        return exec_single_command(pipe_node->data.pipeline.commands[0], last_status, should_exit, exit_code, background);
    }

    size_t num_pipes = n - 1;
    int (*pipes)[2] = malloc(num_pipes * sizeof(int[2]));
    pid_t *pids = calloc(n, sizeof(pid_t));
    if (!pipes || !pids) {
        free(pipes);
        free(pids);
        fprintf(stderr, "mysh: memory allocation failure in pipeline\n");
        return 1;
    }

    for (size_t i = 0; i < num_pipes; i++) {
        if (pipe(pipes[i]) == -1) {
            fprintf(stderr, "mysh: pipe: %s\n", strerror(errno));
            for (size_t j = 0; j < i; j++) {
                close_fd_eintr(pipes[j][0]);
                close_fd_eintr(pipes[j][1]);
            }
            free(pipes);
            free(pids);
            return 1;
        }
    }

    char *job_str = ast_to_string(pipe_node);
    fflush(stdout);
    fflush(stderr);

    sigset_t old_mask;
    signals_block_sigchld(&old_mask);

    pid_t pgid = 0;
    size_t forked_count = 0;

    for (size_t i = 0; i < n; i++) {
        pid_t pid = fork();
        if (pid == -1) {
            fprintf(stderr, "mysh: fork: %s\n", strerror(errno));
            break;
        }

        if (pid == 0) {
            pid_t target_pgid = (i == 0) ? 0 : pgid;
            setpgid(0, target_pgid);
            if (!background && jobs_is_interactive()) {
                tcsetpgrp(STDIN_FILENO, (i == 0) ? getpid() : pgid);
            }

            /* Подключаем вход от предыдущего канала (кроме первой команды) */
            if (i > 0) {
                if (dup2_fd_eintr(pipes[i - 1][0], STDIN_FILENO) == -1) {
                    fprintf(stderr, "mysh: dup2: %s\n", strerror(errno));
                    _exit(1);
                }
            }

            /* Подключаем выход к следующему каналу (кроме последней команды) */
            if (i + 1 < n) {
                if (dup2_fd_eintr(pipes[i][1], STDOUT_FILENO) == -1) {
                    fprintf(stderr, "mysh: dup2: %s\n", strerror(errno));
                    _exit(1);
                }
            }

            /* Закрываем все дескрипторы каналов в потомке */
            for (size_t k = 0; k < num_pipes; k++) {
                close_fd_eintr(pipes[k][0]);
                close_fd_eintr(pipes[k][1]);
            }

            run_command_in_child(pipe_node->data.pipeline.commands[i], last_status);
        }

        if (i == 0) {
            pgid = pid;
        }
        setpgid(pid, pgid);
        pids[forked_count++] = pid;
    }

    /* Родитель обязан закрыть все концы всех каналов */
    for (size_t k = 0; k < num_pipes; k++) {
        close_fd_eintr(pipes[k][0]);
        close_fd_eintr(pipes[k][1]);
    }
    free(pipes);

    if (forked_count == 0) {
        signals_restore_mask(&old_mask);
        free(pids);
        free(job_str);
        return 1;
    }

    int job_id = jobs_add(pgid, pids, forked_count, job_str, !background);
    free(pids);
    free(job_str);
    signals_restore_mask(&old_mask);

    if (job_id < 0) {
        return 1;
    }

    if (background) {
        printf("[%d] %d\n", job_id, (int)pgid);
        fflush(stdout);
        return 0;
    }

    return jobs_wait_foreground(job_id);
}

static int exec_and_or(const ASTNode *ao_node, int last_status, bool *should_exit, int *exit_code, bool background) {
    /* Если весь список `cmd1 && cmd2 &` отправлен в фон, запускаем его в фоновом подпроцессе */
    if (background) {
        return exec_single_command(ao_node, last_status, should_exit, exit_code, true);
    }

    int status = exec_node(ao_node->data.and_or.left, last_status, should_exit, exit_code, false);
    if (*should_exit) {
        return status;
    }

    if (ao_node->data.and_or.op == OP_AND) {
        if (status == 0) {
            return exec_node(ao_node->data.and_or.right, status, should_exit, exit_code, false);
        }
        return status;
    } else {
        if (status != 0) {
            return exec_node(ao_node->data.and_or.right, status, should_exit, exit_code, false);
        }
        return status;
    }
}

static int exec_list(const ASTNode *list_node, int last_status, bool *should_exit, int *exit_code) {
    int status = last_status;
    for (size_t i = 0; i < list_node->data.list.count; i++) {
        const ListItem *item = &list_node->data.list.items[i];
        status = exec_node(item->node, status, should_exit, exit_code, item->background);
        if (*should_exit) {
            break;
        }
    }
    return status;
}

static int exec_node(const ASTNode *node, int last_status, bool *should_exit, int *exit_code, bool background) {
    if (!node) {
        return last_status;
    }

    switch (node->type) {
        case NODE_SIMPLE:
        case NODE_SUBSHELL:
            return exec_single_command(node, last_status, should_exit, exit_code, background);

        case NODE_PIPELINE:
            return exec_pipeline(node, last_status, should_exit, exit_code, background);

        case NODE_AND_OR:
            return exec_and_or(node, last_status, should_exit, exit_code, background);

        case NODE_LIST:
            return exec_list(node, last_status, should_exit, exit_code);
    }

    return 1;
}

int exec_ast(const ASTNode *node, int last_status, bool *should_exit, int *exit_code) {
    return exec_node(node, last_status, should_exit, exit_code, false);
}
