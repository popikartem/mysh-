/*
 * signals.h — Настройка и обработка сигналов интерпретатора и дочерних процессов.
 */
#ifndef MYSH_SIGNALS_H
#define MYSH_SIGNALS_H

#include <signal.h>
#include <stdbool.h>

/* Инициализация сигналов для интерактивного режима (игнорирование Ctrl-C, Ctrl-Z и др.). */
void signals_init_interactive(void);

/* Инициализация сигналов для неинтерактивного режима (-c или чтение из файла). */
void signals_init_noninteractive(void);

/* Восстановление обработчиков сигналов в SIG_DFL в дочернем процессе перед exec. */
void signals_reset_child(void);

/* Блокировка и разблокировка SIGCHLD для безопасного доступа к таблице заданий. */
void signals_block_sigchld(sigset_t *old_mask);
void signals_restore_mask(const sigset_t *old_mask);

/* Проверяет и сбрасывает флаг поступления SIGCHLD. */
bool signals_consume_sigchld(void);

#endif /* MYSH_SIGNALS_H */
