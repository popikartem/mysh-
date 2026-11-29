/*
 * jobs.c — Реализация таблицы заданий, управления группами процессов (setpgid)
 * и передачи терминала переднего плана (tcsetpgrp).
 */
#include "jobs.h"
#include "signals.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_JOBS 64

typedef struct {
    pid_t pid;
    int status;
    bool completed;
    bool stopped;
} JobProcess;

typedef struct {
    bool in_use;
    int id;
    pid_t pgid;
    char *command;
    JobState state;
    bool notified;
    JobProcess *procs;
    size_t proc_count;
} Job;

static Job job_table[MAX_JOBS];
static pid_t shell_pgid = 0;
static int shell_terminal = STDIN_FILENO;
static bool interactive_mode = false;
static int last_active_job_id = 0;

static const char *job_state_str(JobState state) {
    switch (state) {
        case JOB_RUNNING: return "Running";
        case JOB_STOPPED: return "Stopped";
        case JOB_DONE:    return "Done";
    }
    return "Unknown";
}

static void free_job_slot(Job *j) {
    if (!j || !j->in_use) {
        return;
    }
    free(j->command);
    free(j->procs);
    memset(j, 0, sizeof(*j));
}

static Job *find_job_by_id(int job_id) {
    if (job_id <= 0 || job_id > MAX_JOBS) {
        return NULL;
    }
    if (job_table[job_id - 1].in_use) {
        return &job_table[job_id - 1];
    }
    return NULL;
}

static bool job_is_completed(const Job *j) {
    for (size_t i = 0; i < j->proc_count; i++) {
        if (!j->procs[i].completed) {
            return false;
        }
    }
    return true;
}

static bool job_is_stopped_or_completed(const Job *j) {
    for (size_t i = 0; i < j->proc_count; i++) {
        if (!j->procs[i].completed && !j->procs[i].stopped) {
            return false;
        }
    }
    return true;
}

static int status_to_exit_code(int status) {
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    if (WIFSTOPPED(status)) {
        return 128 + WSTOPSIG(status);
    }
    return 1;
}

static void give_terminal_to(pid_t pgid) {
    if (!interactive_mode) {
        return;
    }
    if (tcsetpgrp(shell_terminal, pgid) == -1 && errno != ENOTTY) {
        fprintf(stderr, "mysh: tcsetpgrp: %s\n", strerror(errno));
    }
}

void jobs_init(bool interactive) {
    memset(job_table, 0, sizeof(job_table));
    interactive_mode = interactive;
    shell_terminal = STDIN_FILENO;

    if (!interactive_mode) {
        shell_pgid = getpgrp();
        return;
    }

    /* Ожидаем, пока оболочка сама не окажется на переднем плане терминала */
    while (tcgetpgrp(shell_terminal) != (shell_pgid = getpgrp())) {
        kill(-shell_pgid, SIGTTIN);
    }

    /* Помещаем интерпретатор в собственную группу процессов */
    shell_pgid = getpid();
    if (setpgid(shell_pgid, shell_pgid) == -1 && errno != EACCES && errno != EPERM) {
        fprintf(stderr, "mysh: setpgid: %s\n", strerror(errno));
    }

    give_terminal_to(shell_pgid);
}

bool jobs_is_interactive(void) {
    return interactive_mode;
}

int jobs_add(pid_t pgid, const pid_t *pids, size_t proc_count, const char *command, bool foreground) {
    sigset_t old_mask;
    signals_block_sigchld(&old_mask);

    int slot = -1;
    for (int i = 0; i < MAX_JOBS; i++) {
        if (!job_table[i].in_use) {
            slot = i;
            break;
        }
    }

    if (slot == -1) {
        signals_restore_mask(&old_mask);
        fprintf(stderr, "mysh: job table is full\n");
        return -1;
    }

    Job *j = &job_table[slot];
    j->procs = calloc(proc_count, sizeof(JobProcess));
    if (!j->procs) {
        signals_restore_mask(&old_mask);
        fprintf(stderr, "mysh: memory allocation failure in jobs_add\n");
        return -1;
    }

    j->command = strdup(command ? command : "");
    if (!j->command) {
        free(j->procs);
        j->procs = NULL;
        signals_restore_mask(&old_mask);
        fprintf(stderr, "mysh: memory allocation failure in jobs_add\n");
        return -1;
    }

    for (size_t i = 0; i < proc_count; i++) {
        j->procs[i].pid = pids[i];
        j->procs[i].status = 0;
        j->procs[i].completed = false;
        j->procs[i].stopped = false;
    }

    j->in_use = true;
    j->id = slot + 1;
    j->pgid = pgid;
    j->state = JOB_RUNNING;
    j->notified = foreground;
    j->proc_count = proc_count;
    last_active_job_id = j->id;

    int job_id = j->id;
    signals_restore_mask(&old_mask);
    return job_id;
}

static void record_process_status(pid_t pid, int status) {
    for (int i = 0; i < MAX_JOBS; i++) {
        Job *j = &job_table[i];
        if (!j->in_use) {
            continue;
        }
        for (size_t k = 0; k < j->proc_count; k++) {
            if (j->procs[k].pid == pid) {
                j->procs[k].status = status;
                if (WIFSTOPPED(status)) {
                    j->procs[k].stopped = true;
                } else if (WIFCONTINUED(status)) {
                    j->procs[k].stopped = false;
                } else {
                    j->procs[k].completed = true;
                    j->procs[k].stopped = false;
                }

                if (job_is_completed(j)) {
                    j->state = JOB_DONE;
                } else if (job_is_stopped_or_completed(j)) {
                    if (j->state != JOB_STOPPED) {
                        j->state = JOB_STOPPED;
                        j->notified = false;
                    }
                } else {
                    j->state = JOB_RUNNING;
                }
                return;
            }
        }
    }
}

void jobs_update_status(void) {
    sigset_t old_mask;
    signals_block_sigchld(&old_mask);
    signals_consume_sigchld();

    while (true) {
        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED);
        if (pid > 0) {
            record_process_status(pid, status);
        } else if (pid == -1 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }

    signals_restore_mask(&old_mask);
}

void jobs_notify_and_cleanup(void) {
    jobs_update_status();

    sigset_t old_mask;
    signals_block_sigchld(&old_mask);

    for (int i = 0; i < MAX_JOBS; i++) {
        Job *j = &job_table[i];
        if (!j->in_use) {
            continue;
        }
        if (j->state == JOB_DONE) {
            if (interactive_mode && !j->notified) {
                printf("[%d]   %-24s %s\n", j->id, job_state_str(j->state), j->command);
            }
            if (last_active_job_id == j->id) {
                last_active_job_id = 0;
            }
            free_job_slot(j);
        } else if (j->state == JOB_STOPPED && !j->notified) {
            if (interactive_mode) {
                printf("[%d]+  %-24s %s\n", j->id, job_state_str(j->state), j->command);
            }
            j->notified = true;
        }
    }

    signals_restore_mask(&old_mask);
}

int jobs_wait_foreground(int job_id) {
    Job *j = find_job_by_id(job_id);
    if (!j) {
        return 1;
    }

    if (interactive_mode) {
        give_terminal_to(j->pgid);
    }

    int last_proc_exit = 0;

    while (true) {
        sigset_t old_mask;
        signals_block_sigchld(&old_mask);

        bool done = job_is_completed(j);
        bool stopped = job_is_stopped_or_completed(j);
        if (done || stopped) {
            if (j->proc_count > 0) {
                last_proc_exit = status_to_exit_code(j->procs[j->proc_count - 1].status);
            }
            if (done) {
                if (last_active_job_id == j->id) {
                    last_active_job_id = 0;
                }
                free_job_slot(j);
            } else {
                j->state = JOB_STOPPED;
                j->notified = true;
                last_active_job_id = j->id;
                if (interactive_mode) {
                    printf("\n[%d]+  %-24s %s\n", j->id, job_state_str(j->state), j->command);
                }
            }
            signals_restore_mask(&old_mask);
            break;
        }

        signals_restore_mask(&old_mask);

        int status = 0;
        pid_t pid = waitpid(-j->pgid, &status, WUNTRACED);
        if (pid > 0) {
            signals_block_sigchld(&old_mask);
            record_process_status(pid, status);
            signals_restore_mask(&old_mask);
        } else if (pid == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ECHILD) {
                signals_block_sigchld(&old_mask);
                if (j->proc_count > 0) {
                    last_proc_exit = status_to_exit_code(j->procs[j->proc_count - 1].status);
                }
                free_job_slot(j);
                signals_restore_mask(&old_mask);
                break;
            }
            fprintf(stderr, "mysh: waitpid: %s\n", strerror(errno));
            break;
        }
    }

    if (interactive_mode) {
        give_terminal_to(shell_pgid);
    }

    return last_proc_exit;
}

int jobs_resolve_spec(const char *spec) {
    jobs_update_status();

    if (!spec || spec[0] == '\0' || strcmp(spec, "%") == 0 || strcmp(spec, "%+") == 0 || strcmp(spec, "%%") == 0) {
        if (last_active_job_id > 0 && find_job_by_id(last_active_job_id)) {
            return last_active_job_id;
        }
        for (int i = MAX_JOBS; i >= 1; i--) {
            if (job_table[i - 1].in_use) {
                return i;
            }
        }
        return -1;
    }

    if (spec[0] == '%') {
        char *endptr = NULL;
        errno = 0;
        long id = strtol(spec + 1, &endptr, 10);
        if (errno != 0 || endptr == spec + 1 || *endptr != '\0' || id <= 0 || id > MAX_JOBS) {
            return -1;
        }
        if (find_job_by_id((int)id)) {
            return (int)id;
        }
    }

    return -1;
}

int jobs_continue(int job_id, bool foreground) {
    Job *j = find_job_by_id(job_id);
    if (!j) {
        fprintf(stderr, "mysh: %s: no such job\n", foreground ? "fg" : "bg");
        return 1;
    }

    for (size_t i = 0; i < j->proc_count; i++) {
        j->procs[i].stopped = false;
    }
    j->state = JOB_RUNNING;
    j->notified = foreground;
    last_active_job_id = j->id;

    if (foreground) {
        if (interactive_mode) {
            printf("%s\n", j->command);
            give_terminal_to(j->pgid);
        }
        if (kill(-j->pgid, SIGCONT) == -1) {
            fprintf(stderr, "mysh: fg: kill: %s\n", strerror(errno));
            if (interactive_mode) {
                give_terminal_to(shell_pgid);
            }
            return 1;
        }
        return jobs_wait_foreground(j->id);
    } else {
        if (kill(-j->pgid, SIGCONT) == -1) {
            fprintf(stderr, "mysh: bg: kill: %s\n", strerror(errno));
            return 1;
        }
        printf("[%d]+ %s &\n", j->id, j->command);
        return 0;
    }
}

int jobs_wait_all(void) {
    while (true) {
        jobs_update_status();

        bool any_running = false;
        for (int i = 0; i < MAX_JOBS; i++) {
            Job *j = &job_table[i];
            if (!j->in_use) {
                continue;
            }
            if (j->state == JOB_DONE) {
                if (interactive_mode && !j->notified) {
                    printf("[%d]   %-24s %s\n", j->id, job_state_str(j->state), j->command);
                }
                free_job_slot(j);
            } else if (j->state == JOB_RUNNING) {
                any_running = true;
            }
        }

        if (!any_running) {
            break;
        }

        int status = 0;
        pid_t pid = waitpid(-1, &status, WUNTRACED);
        if (pid > 0) {
            sigset_t old_mask;
            signals_block_sigchld(&old_mask);
            record_process_status(pid, status);
            signals_restore_mask(&old_mask);
        } else if (pid == -1) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
    }
    return 0;
}

int jobs_wait_spec(const char *spec) {
    if (spec[0] == '%') {
        int job_id = jobs_resolve_spec(spec);
        Job *j = find_job_by_id(job_id);
        if (!j) {
            fprintf(stderr, "mysh: wait: %s: no such job\n", spec);
            return 127;
        }
        int exit_code = 0;
        while (true) {
            jobs_update_status();
            if (!j->in_use || job_is_completed(j)) {
                if (j->in_use && j->proc_count > 0) {
                    exit_code = status_to_exit_code(j->procs[j->proc_count - 1].status);
                    free_job_slot(j);
                }
                break;
            }
            int status = 0;
            pid_t pid = waitpid(-j->pgid, &status, WUNTRACED);
            if (pid > 0) {
                sigset_t old_mask;
                signals_block_sigchld(&old_mask);
                record_process_status(pid, status);
                signals_restore_mask(&old_mask);
                if (WIFSTOPPED(status)) {
                    exit_code = 128 + WSTOPSIG(status);
                    break;
                }
            } else if (pid == -1) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
        }
        return exit_code;
    }

    char *endptr = NULL;
    errno = 0;
    long raw_pid = strtol(spec, &endptr, 10);
    if (errno != 0 || endptr == spec || *endptr != '\0' || raw_pid <= 0) {
        fprintf(stderr, "mysh: wait: `%s': not a pid or valid job spec\n", spec);
        return 2;
    }

    pid_t target_pid = (pid_t)raw_pid;
    while (true) {
        jobs_update_status();
        bool found = false;
        for (int i = 0; i < MAX_JOBS; i++) {
            Job *j = &job_table[i];
            if (!j->in_use) {
                continue;
            }
            for (size_t k = 0; k < j->proc_count; k++) {
                if (j->procs[k].pid == target_pid) {
                    found = true;
                    if (j->procs[k].completed) {
                        int code = status_to_exit_code(j->procs[k].status);
                        if (job_is_completed(j)) {
                            free_job_slot(j);
                        }
                        return code;
                    }
                    if (j->procs[k].stopped) {
                        return 128 + WSTOPSIG(j->procs[k].status);
                    }
                }
            }
        }
        if (!found) {
            fprintf(stderr, "mysh: wait: pid %d is not a child of this shell\n", (int)target_pid);
            return 127;
        }

        int status = 0;
        pid_t pid = waitpid(target_pid, &status, WUNTRACED);
        if (pid > 0) {
            sigset_t old_mask;
            signals_block_sigchld(&old_mask);
            record_process_status(pid, status);
            signals_restore_mask(&old_mask);
        } else if (pid == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ECHILD) {
                return 127;
            }
        }
    }
}

int jobs_kill_job(int job_id, int sig) {
    Job *j = find_job_by_id(job_id);
    if (!j) {
        fprintf(stderr, "mysh: kill: %%%d: no such job\n", job_id);
        return 1;
    }
    if (kill(-j->pgid, sig) == -1) {
        fprintf(stderr, "mysh: kill: %%%d: %s\n", job_id, strerror(errno));
        return 1;
    }
    return 0;
}

void jobs_print_all(FILE *out) {
    jobs_update_status();

    for (int i = 0; i < MAX_JOBS; i++) {
        Job *j = &job_table[i];
        if (!j->in_use) {
            continue;
        }
        char marker = (j->id == last_active_job_id) ? '+' : ' ';
        fprintf(out, "[%d]%c  %-24s %s%s\n",
                j->id,
                marker,
                job_state_str(j->state),
                j->command,
                j->state == JOB_RUNNING ? " &" : "");
        if (j->state == JOB_DONE) {
            free_job_slot(j);
        }
    }
}

void jobs_cleanup(void) {
    for (int i = 0; i < MAX_JOBS; i++) {
        free_job_slot(&job_table[i]);
    }
}
