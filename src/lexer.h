/*
 * lexer.h — Лексический анализатор (токенизатор) командной строки mysh.
 * Преобразует входную строку в поток лексем с поддержкой кавычек и экранирования.
 */
#ifndef MYSH_LEXER_H
#define MYSH_LEXER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef enum {
    TOK_WORD,
    TOK_SEMI,         /* ; */
    TOK_AMP,          /* & */
    TOK_AND_IF,       /* && */
    TOK_OR_IF,        /* || */
    TOK_PIPE,         /* | */
    TOK_LPAREN,       /* ( */
    TOK_RPAREN,       /* ) */
    TOK_REDIR_IN,     /* < */
    TOK_REDIR_OUT,    /* > */
    TOK_REDIR_APPEND, /* >> */
    TOK_NEWLINE,      /* \n */
    TOK_EOF
} TokenType;

typedef struct {
    TokenType type;
    char *value;
    size_t line;
    size_t col;
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t capacity;
} TokenList;

/* Разбирает входную строку в список токенов. Возвращает false при лексической ошибке. */
bool lex_tokenize(const char *input, TokenList *out_tokens);

/* Освобождает всю память, занятую списком токенов. */
void lex_free_tokens(TokenList *tokens);

/* Выводит поток токенов в читаемом формате (--dump-tokens). */
void lex_dump_tokens(const TokenList *tokens, FILE *out);

/* Возвращает строковое имя типа токена. */
const char *lex_token_type_name(TokenType type);

#endif /* MYSH_LEXER_H */
