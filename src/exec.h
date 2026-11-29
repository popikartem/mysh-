/*
 * exec.h — Исполнитель дерева AST (fork, execvp, pipe, dup2, подоболочки, списки).
 */
#ifndef MYSH_EXEC_H
#define MYSH_EXEC_H

#include <stdbool.h>
#include "ast.h"

/*
 * Выполняет построенное AST.
 * Не взаимодействует с исходной строкой команды — работает только со структурой AST.
 */
int exec_ast(const ASTNode *node, int last_status, bool *should_exit, int *exit_code);

#endif /* MYSH_EXEC_H */
