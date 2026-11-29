/*
 * redir.c — Реализация перенаправлений (<, >, >>) с обработкой EINTR и восстановлением FD.
 */
#include "redir.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int open_eintr(const char *path, int flags, mode_t mode) {
    int fd;
    do {
        fd = open(path, flags, mode);
    } while (fd == -1 && errno == EINTR);
    return fd;
}

static int dup2_eintr(int oldfd, int newfd) {
    int res;
    do {
        res = dup2(oldfd, newfd);
    } while (res == -1 && errno == EINTR);
    return res;
}

static void close_eintr(int fd) {
    if (fd < 0) {
        return;
    }
    int res;
    do {
        res = close(fd);
    } while (res == -1 && errno == EINTR);
}

int redir_apply(const RedirList *redirs) {
    if (!redirs || redirs->count == 0) {
        return 0;
    }

    for (size_t i = 0; i < redirs->count; i++) {
        const Redirection *r = &redirs->items[i];
        int fd = -1;
        int target_std = -1;

        if (r->type == REDIR_IN) {
            fd = open_eintr(r->target, O_RDONLY, 0);
            target_std = STDIN_FILENO;
        } else if (r->type == REDIR_OUT) {
            fd = open_eintr(r->target, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            target_std = STDOUT_FILENO;
        } else if (r->type == REDIR_APPEND) {
            fd = open_eintr(r->target, O_WRONLY | O_CREAT | O_APPEND, 0666);
            target_std = STDOUT_FILENO;
        }

        if (fd == -1) {
            fprintf(stderr, "mysh: %s: %s\n", r->target, strerror(errno));
            return -1;
        }

        if (fd != target_std) {
            if (dup2_eintr(fd, target_std) == -1) {
                fprintf(stderr, "mysh: dup2: %s\n", strerror(errno));
                close_eintr(fd);
                return -1;
            }
            close_eintr(fd);
        }
    }

    return 0;
}

int redir_save_and_apply(const RedirList *redirs, SavedFds *saved) {
    saved->saved_stdin = -1;
    saved->saved_stdout = -1;
    saved->stdin_saved = false;
    saved->stdout_saved = false;

    if (!redirs || redirs->count == 0) {
        return 0;
    }

    bool need_in = false;
    bool need_out = false;
    for (size_t i = 0; i < redirs->count; i++) {
        if (redirs->items[i].type == REDIR_IN) {
            need_in = true;
        } else {
            need_out = true;
        }
    }

    if (need_in) {
        saved->saved_stdin = dup(STDIN_FILENO);
        if (saved->saved_stdin == -1) {
            fprintf(stderr, "mysh: dup: %s\n", strerror(errno));
            return -1;
        }
        saved->stdin_saved = true;
    }

    if (need_out) {
        saved->saved_stdout = dup(STDOUT_FILENO);
        if (saved->saved_stdout == -1) {
            fprintf(stderr, "mysh: dup: %s\n", strerror(errno));
            redir_restore(saved);
            return -1;
        }
        saved->stdout_saved = true;
    }

    if (redir_apply(redirs) == -1) {
        redir_restore(saved);
        return -1;
    }

    return 0;
}

void redir_restore(SavedFds *saved) {
    if (!saved) {
        return;
    }
    if (saved->stdin_saved && saved->saved_stdin >= 0) {
        if (dup2_eintr(saved->saved_stdin, STDIN_FILENO) == -1) {
            fprintf(stderr, "mysh: dup2 restore stdin: %s\n", strerror(errno));
        }
        close_eintr(saved->saved_stdin);
        saved->saved_stdin = -1;
        saved->stdin_saved = false;
    }
    if (saved->stdout_saved && saved->saved_stdout >= 0) {
        if (dup2_eintr(saved->saved_stdout, STDOUT_FILENO) == -1) {
            fprintf(stderr, "mysh: dup2 restore stdout: %s\n", strerror(errno));
        }
        close_eintr(saved->saved_stdout);
        saved->saved_stdout = -1;
        saved->stdout_saved = false;
    }
}
