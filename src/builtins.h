/*
 * builtins.h — Встроенные команды интерпретатора mysh:
 * cd, pwd, echo, help, exit, jobs, fg, bg, kill, wait.
 */
#ifndef MYSH_BUILTINS_H
#define MYSH_BUILTINS_H

#include <stdbool.h>
#include <stddef.h>

/* Проверяет, является ли команда встроенной. */
bool builtin_is_builtin(const char *cmd);

/*
 * Выполняет встроенную команду.
 * Возвращает код возврата команды (0 при успехе, != 0 при ошибке).
 * Если вызвана команда exit, устанавливает *should_exit = true и *exit_code.
 */
int builtin_exec(char *const argv[], size_t argc, int last_status, bool *should_exit, int *exit_code);

#endif /* MYSH_BUILTINS_H */
