/*
 * parser.h — Синтаксический анализатор (рекурсивный спуск) для mysh.
 * Строит явное дерево AST по грамматике EBNF из потока токенов.
 */
#ifndef MYSH_PARSER_H
#define MYSH_PARSER_H

#include <stdbool.h>
#include "ast.h"
#include "lexer.h"

/*
 * Разбирает поток токенов в дерево AST.
 * При пустом вводе возвращает NULL с *had_error = false.
 * При синтаксической ошибке выводит диагностику в stderr и возвращает NULL с *had_error = true.
 */
ASTNode *parse_tokens(const TokenList *tokens, bool *had_error);

#endif /* MYSH_PARSER_H */
