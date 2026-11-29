/*
 * redir.h — Модуль перенаправления стандартных потоков ввода-вывода (<, >, >>).
 */
#ifndef MYSH_REDIR_H
#define MYSH_REDIR_H

#include <stdbool.h>
#include "ast.h"

typedef struct {
    int saved_stdin;
    int saved_stdout;
    bool stdin_saved;
    bool stdout_saved;
} SavedFds;

/*
 * Применяет список перенаправлений слева направо в текущем процессе.
 * При ошибке выводит диагностику в stderr и возвращает -1.
 */
int redir_apply(const RedirList *redirs);

/*
 * Сохраняет текущие STDIN_FILENO / STDOUT_FILENO через dup() и применяет перенаправления.
 * Используется для встроенных команд, выполняемых без конвейера в процессе mysh.
 */
int redir_save_and_apply(const RedirList *redirs, SavedFds *saved);

/* Восстанавливает ранее сохранённые дескрипторы и закрывает дубликаты. */
void redir_restore(SavedFds *saved);

#endif /* MYSH_REDIR_H */
