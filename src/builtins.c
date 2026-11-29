/*
 * builtins.c — Реализация базового набора встроенных команд интерпретатора.
 */
#include "builtins.h"
#include "jobs.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

bool builtin_is_builtin(const char *cmd) {
    if (!cmd) {
        return false;
    }
    return strcmp(cmd, "cd") == 0 ||
           strcmp(cmd, "pwd") == 0 ||
           strcmp(cmd, "echo") == 0 ||
           strcmp(cmd, "help") == 0 ||
           strcmp(cmd, "exit") == 0 ||
           strcmp(cmd, "jobs") == 0 ||
           strcmp(cmd, "fg") == 0 ||
           strcmp(cmd, "bg") == 0 ||
           strcmp(cmd, "kill") == 0 ||
           strcmp(cmd, "wait") == 0;
}

static int builtin_cd(char *const argv[], size_t argc) {
    if (argc > 2) {
        fprintf(stderr, "mysh: cd: too many arguments\n");
        return 1;
    }

    const char *target = NULL;
    if (argc == 1) {
        target = getenv("HOME");
        if (!target || target[0] == '\0') {
            fprintf(stderr, "mysh: cd: HOME not set\n");
            return 1;
        }
    } else if (strcmp(argv[1], "-") == 0) {
        target = getenv("OLDPWD");
        if (!target || target[0] == '\0') {
            fprintf(stderr, "mysh: cd: OLDPWD not set\n");
            return 1;
        }
        printf("%s\n", target);
    } else {
        target = argv[1];
    }

    char old_cwd[PATH_MAX];
    bool has_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);

    if (chdir(target) == -1) {
        fprintf(stderr, "mysh: cd: %s: %s\n", target, strerror(errno));
        return 1;
    }

    if (has_old) {
        setenv("OLDPWD", old_cwd, 1);
    }

    char new_cwd[PATH_MAX];
    if (getcwd(new_cwd, sizeof(new_cwd)) != NULL) {
        setenv("PWD", new_cwd, 1);
    }

    return 0;
}

static int builtin_pwd(char *const argv[], size_t argc) {
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0') {
        fprintf(stderr, "mysh: pwd: %s: invalid option\n", argv[1]);
        return 1;
    }

    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        fprintf(stderr, "mysh: pwd: %s\n", strerror(errno));
        return 1;
    }

    printf("%s\n", cwd);
    return 0;
}

static int builtin_echo(char *const argv[], size_t argc) {
    bool no_newline = false;
    size_t start_idx = 1;

    if (argc > 1 && strcmp(argv[1], "-n") == 0) {
        no_newline = true;
        start_idx = 2;
    }

    for (size_t i = start_idx; i < argc; i++) {
        if (i > start_idx) {
            putchar(' ');
        }
        fputs(argv[i], stdout);
    }

    if (!no_newline) {
        putchar('\n');
    }
    fflush(stdout);
    return 0;
}

static int builtin_help(void) {
    printf("mysh — учебный командный интерпретатор (C23 / POSIX)\n");
    printf("Встроенные команды:\n");
    printf("  cd [каталог]        смена текущего рабочего каталога\n");
    printf("  pwd                 вывод абсолютного пути текущего каталога\n");
    printf("  echo [-n] [арг...]  вывод аргументов (-n отключает перевод строки)\n");
    printf("  help                краткая справка по встроенным командам\n");
    printf("  exit [код]          завершение работы интерпретатора\n");
    printf("  jobs                вывод списка активных и остановленных заданий\n");
    printf("  fg [%%n]             перевод задания на передний план\n");
    printf("  bg [%%n]             продолжение остановленного задания в фоне\n");
    printf("  kill [-sig] pid|%%n  отправка сигнала процессу или заданию\n");
    printf("  wait [pid|%%n]       ожидание завершения фоновых процессов или заданий\n");
    return 0;
}

static int builtin_exit(char *const argv[], size_t argc, int last_status, bool *should_exit, int *exit_code) {
    if (argc > 2) {
        fprintf(stderr, "mysh: exit: too many arguments\n");
        return 1;
    }

    if (argc == 1) {
        *should_exit = true;
        *exit_code = last_status;
        return last_status;
    }

    char *endptr = NULL;
    errno = 0;
    long val = strtol(argv[1], &endptr, 10);
    if (errno != 0 || endptr == argv[1] || *endptr != '\0') {
        fprintf(stderr, "mysh: exit: %s: numeric argument required\n", argv[1]);
        *should_exit = true;
        *exit_code = 2;
        return 2;
    }

    *should_exit = true;
    *exit_code = (int)(val & 0xFF);
    return *exit_code;
}

static int builtin_fg(char *const argv[], size_t argc) {
    if (argc > 2) {
        fprintf(stderr, "mysh: fg: too many arguments\n");
        return 1;
    }
    const char *spec = (argc == 2) ? argv[1] : NULL;
    int job_id = jobs_resolve_spec(spec);
    if (job_id < 0) {
        fprintf(stderr, "mysh: fg: %s: no such job\n", spec ? spec : "current");
        return 1;
    }
    return jobs_continue(job_id, true);
}

static int builtin_bg(char *const argv[], size_t argc) {
    if (argc > 2) {
        fprintf(stderr, "mysh: bg: too many arguments\n");
        return 1;
    }
    const char *spec = (argc == 2) ? argv[1] : NULL;
    int job_id = jobs_resolve_spec(spec);
    if (job_id < 0) {
        fprintf(stderr, "mysh: bg: %s: no such job\n", spec ? spec : "current");
        return 1;
    }
    return jobs_continue(job_id, false);
}

static int parse_signal_name(const char *str) {
    static const struct {
        const char *name;
        int num;
    } sig_map[] = {
        {"HUP", SIGHUP},   {"INT", SIGINT},   {"QUIT", SIGQUIT}, {"ILL", SIGILL},
        {"TRAP", SIGTRAP}, {"ABRT", SIGABRT}, {"BUS", SIGBUS},   {"FPE", SIGFPE},
        {"KILL", SIGKILL}, {"USR1", SIGUSR1}, {"SEGV", SIGSEGV}, {"USR2", SIGUSR2},
        {"PIPE", SIGPIPE}, {"ALRM", SIGALRM}, {"TERM", SIGTERM}, {"CHLD", SIGCHLD},
        {"CONT", SIGCONT}, {"STOP", SIGSTOP}, {"TSTP", SIGTSTP}, {"TTIN", SIGTTIN},
        {"TTOU", SIGTTOU}
    };

    if (strncmp(str, "SIG", 3) == 0) {
        str += 3;
    }

    char *endptr = NULL;
    errno = 0;
    long num = strtol(str, &endptr, 10);
    if (errno == 0 && endptr != str && *endptr == '\0' && num >= 0 && num < 64) {
        return (int)num;
    }

    for (size_t i = 0; i < sizeof(sig_map) / sizeof(sig_map[0]); i++) {
        if (strcmp(str, sig_map[i].name) == 0) {
            return sig_map[i].num;
        }
    }
    return -1;
}

static int builtin_kill(char *const argv[], size_t argc) {
    if (argc < 2) {
        fprintf(stderr, "mysh: kill: usage: kill [-s sigspec | -sigspec] pid | %%jobspec ...\n");
        return 1;
    }

    if (strcmp(argv[1], "-l") == 0) {
        printf("HUP INT QUIT ILL TRAP ABRT BUS FPE KILL USR1 SEGV USR2 PIPE ALRM TERM CHLD CONT STOP TSTP TTIN TTOU\n");
        return 0;
    }

    int sig = SIGTERM;
    size_t idx = 1;

    if (strcmp(argv[idx], "-s") == 0) {
        if (idx + 1 >= argc) {
            fprintf(stderr, "mysh: kill: -s: option requires an argument\n");
            return 1;
        }
        sig = parse_signal_name(argv[idx + 1]);
        if (sig < 0) {
            fprintf(stderr, "mysh: kill: %s: invalid signal specification\n", argv[idx + 1]);
            return 1;
        }
        idx += 2;
    } else if (argv[idx][0] == '-' && argv[idx][1] != '\0') {
        sig = parse_signal_name(argv[idx] + 1);
        if (sig < 0) {
            fprintf(stderr, "mysh: kill: %s: invalid signal specification\n", argv[idx]);
            return 1;
        }
        idx += 1;
    }

    if (idx >= argc) {
        fprintf(stderr, "mysh: kill: usage: kill [-s sigspec | -sigspec] pid | %%jobspec ...\n");
        return 1;
    }

    int ret = 0;
    for (; idx < argc; idx++) {
        const char *target = argv[idx];
        if (target[0] == '%') {
            int job_id = jobs_resolve_spec(target);
            if (job_id < 0) {
                fprintf(stderr, "mysh: kill: %s: no such job\n", target);
                ret = 1;
            } else if (jobs_kill_job(job_id, sig) != 0) {
                ret = 1;
            }
        } else {
            char *endptr = NULL;
            errno = 0;
            long pid = strtol(target, &endptr, 10);
            if (errno != 0 || endptr == target || *endptr != '\0') {
                fprintf(stderr, "mysh: kill: %s: arguments must be process or job IDs\n", target);
                ret = 1;
            } else if (kill((pid_t)pid, sig) == -1) {
                fprintf(stderr, "mysh: kill: (%ld) - %s\n", pid, strerror(errno));
                ret = 1;
            }
        }
    }

    return ret;
}

static int builtin_wait(char *const argv[], size_t argc) {
    if (argc == 1) {
        return jobs_wait_all();
    }
    int status = 0;
    for (size_t i = 1; i < argc; i++) {
        status = jobs_wait_spec(argv[i]);
    }
    return status;
}

int builtin_exec(char *const argv[], size_t argc, int last_status, bool *should_exit, int *exit_code) {
    if (argc == 0 || !argv || !argv[0]) {
        return 0;
    }

    const char *cmd = argv[0];
    if (strcmp(cmd, "cd") == 0)   return builtin_cd(argv, argc);
    if (strcmp(cmd, "pwd") == 0)  return builtin_pwd(argv, argc);
    if (strcmp(cmd, "echo") == 0) return builtin_echo(argv, argc);
    if (strcmp(cmd, "help") == 0) return builtin_help();
    if (strcmp(cmd, "exit") == 0) return builtin_exit(argv, argc, last_status, should_exit, exit_code);
    if (strcmp(cmd, "jobs") == 0) {
        jobs_print_all(stdout);
        return 0;
    }
    if (strcmp(cmd, "fg") == 0)   return builtin_fg(argv, argc);
    if (strcmp(cmd, "bg") == 0)   return builtin_bg(argv, argc);
    if (strcmp(cmd, "kill") == 0) return builtin_kill(argv, argc);
    if (strcmp(cmd, "wait") == 0) return builtin_wait(argv, argc);

    fprintf(stderr, "mysh: %s: unknown builtin\n", cmd);
    return 1;
}
