/*
 * signals.c — Асинхронно-безопасная обработка SIGCHLD и управление масками сигналов.
 */
#include "signals.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile sig_atomic_t sigchld_flag = 0;

static void sigchld_handler(int sig) {
    (void)sig;
    int saved_errno = errno;
    sigchld_flag = 1;
    errno = saved_errno;
}

static void set_signal_disposition(int sig, void (*handler)(int), int flags) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = flags;
    if (sigaction(sig, &sa, NULL) == -1) {
        fprintf(stderr, "mysh: sigaction(%d): %s\n", sig, strerror(errno));
        exit(EXIT_FAILURE);
    }
}

void signals_init_interactive(void) {
    set_signal_disposition(SIGINT, SIG_IGN, 0);
    set_signal_disposition(SIGQUIT, SIG_IGN, 0);
    set_signal_disposition(SIGTSTP, SIG_IGN, 0);
    set_signal_disposition(SIGTTIN, SIG_IGN, 0);
    set_signal_disposition(SIGTTOU, SIG_IGN, 0);
    set_signal_disposition(SIGCHLD, sigchld_handler, SA_RESTART);
}

void signals_init_noninteractive(void) {
    set_signal_disposition(SIGCHLD, sigchld_handler, SA_RESTART);
}

void signals_reset_child(void) {
    set_signal_disposition(SIGINT, SIG_DFL, 0);
    set_signal_disposition(SIGQUIT, SIG_DFL, 0);
    set_signal_disposition(SIGTSTP, SIG_DFL, 0);
    set_signal_disposition(SIGTTIN, SIG_DFL, 0);
    set_signal_disposition(SIGTTOU, SIG_DFL, 0);
    set_signal_disposition(SIGCHLD, SIG_DFL, 0);

    sigset_t empty_mask;
    sigemptyset(&empty_mask);
    sigprocmask(SIG_SETMASK, &empty_mask, NULL);
}

void signals_block_sigchld(sigset_t *old_mask) {
    sigset_t block_mask;
    sigemptyset(&block_mask);
    sigaddset(&block_mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &block_mask, old_mask);
}

void signals_restore_mask(const sigset_t *old_mask) {
    if (old_mask) {
        sigprocmask(SIG_SETMASK, old_mask, NULL);
    }
}

bool signals_consume_sigchld(void) {
    if (sigchld_flag) {
        sigchld_flag = 0;
        return true;
    }
    return false;
}
