/*
 * jobs.h — Модуль управления заданиями (Job Control), группами процессов и терминалом.
 */
#ifndef MYSH_JOBS_H
#define MYSH_JOBS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>

typedef enum {
    JOB_RUNNING,
    JOB_STOPPED,
    JOB_DONE
} JobState;

/* Инициализация подсистемы управления заданиями и перевод shell в группу переднего плана. */
void jobs_init(bool interactive);

/* Возвращает true, если shell работает в интерактивном режиме с управлением терминалом. */
bool jobs_is_interactive(void);

/* Добавляет новое задание в таблицу (переиспользует минимальный свободный номер). */
int jobs_add(pid_t pgid, const pid_t *pids, size_t proc_count, const char *command, bool foreground);

/* Опрашивает ядро (waitpid WNOHANG|WUNTRACED) и обновляет статусы всех дочерних процессов. */
void jobs_update_status(void);

/* Выводит уведомления о завершившихся/остановленных фоновых заданиях перед приглашением и очищает завершённые. */
void jobs_notify_and_cleanup(void);

/* Ожидает завершения или остановки задания на переднем плане, управляя tcsetpgrp. */
int jobs_wait_foreground(int job_id);

/* Переводит задание на передний план (fg) или возобновляет в фоне (bg). */
int jobs_continue(int job_id, bool foreground);

/* Ожидает завершения всех фоновых заданий (wait без аргументов). */
int jobs_wait_all(void);

/* Ожидает завершения конкретного процесса (pid) или задания (%n). */
int jobs_wait_spec(const char *spec);

/* Посылает сигнал группе процессов задания %n. */
int jobs_kill_job(int job_id, int sig);

/* Разрешает спецификатор задания ("%1", "%", или NULL для текущего) в номер задания. */
int jobs_resolve_spec(const char *spec);

/* Выводит таблицу текущих заданий (команда jobs). */
void jobs_print_all(FILE *out);

/* Освобождает ресурсы таблицы заданий при завершении работы интерпретатора. */
void jobs_cleanup(void);

#endif /* MYSH_JOBS_H */
