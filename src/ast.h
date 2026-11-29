/*
 * ast.h — Структуры данных абстрактного синтаксического дерева (AST) для mysh.
 */
#ifndef MYSH_AST_H
#define MYSH_AST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef enum {
    REDIR_IN,     /* < */
    REDIR_OUT,    /* > */
    REDIR_APPEND  /* >> */
} RedirType;

typedef struct {
    RedirType type;
    char *target;
} Redirection;

typedef struct {
    Redirection *items;
    size_t count;
    size_t capacity;
} RedirList;

typedef enum {
    NODE_SIMPLE,
    NODE_SUBSHELL,
    NODE_PIPELINE,
    NODE_AND_OR,
    NODE_LIST
} NodeType;

typedef enum {
    OP_AND, /* && */
    OP_OR   /* || */
} AndOrOp;

typedef struct ASTNode ASTNode;

typedef struct {
    ASTNode *node;
    bool background; /* true если завершается '&', false если ';' или '\n' */
} ListItem;

struct ASTNode {
    NodeType type;
    union {
        struct {
            char **argv;
            size_t argc;
            RedirList redirs;
        } simple;

        struct {
            ASTNode *body;
            RedirList redirs;
        } subshell;

        struct {
            ASTNode **commands;
            size_t count;
        } pipeline;

        struct {
            AndOrOp op;
            ASTNode *left;
            ASTNode *right;
        } and_or;

        struct {
            ListItem *items;
            size_t count;
        } list;
    } data;
};

/* Освобождает все узлы AST рекурсивно. */
void ast_free(ASTNode *node);

/* Выводит AST в читаемом древовидном формате (--dump-ast). */
void ast_dump(const ASTNode *node, FILE *out);

/* Формирует строковое представление поддерева команд для отображения в таблице заданий. */
char *ast_to_string(const ASTNode *node);

#endif /* MYSH_AST_H */
