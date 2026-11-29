/*
 * ast.c — Операции над узлами AST: освобождение памяти, дамп и сериализация в строку.
 */
#include "ast.h"

#include <stdlib.h>
#include <string.h>

static void redir_list_free(RedirList *list) {
    if (!list || !list->items) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].target);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void ast_free(ASTNode *node) {
    if (!node) {
        return;
    }
    switch (node->type) {
        case NODE_SIMPLE:
            if (node->data.simple.argv) {
                for (size_t i = 0; i < node->data.simple.argc; i++) {
                    free(node->data.simple.argv[i]);
                }
                free(node->data.simple.argv);
            }
            redir_list_free(&node->data.simple.redirs);
            break;

        case NODE_SUBSHELL:
            ast_free(node->data.subshell.body);
            redir_list_free(&node->data.subshell.redirs);
            break;

        case NODE_PIPELINE:
            if (node->data.pipeline.commands) {
                for (size_t i = 0; i < node->data.pipeline.count; i++) {
                    ast_free(node->data.pipeline.commands[i]);
                }
                free(node->data.pipeline.commands);
            }
            break;

        case NODE_AND_OR:
            ast_free(node->data.and_or.left);
            ast_free(node->data.and_or.right);
            break;

        case NODE_LIST:
            if (node->data.list.items) {
                for (size_t i = 0; i < node->data.list.count; i++) {
                    ast_free(node->data.list.items[i].node);
                }
                free(node->data.list.items);
            }
            break;
    }
    free(node);
}

static void print_indent(FILE *out, int depth) {
    for (int i = 0; i < depth; i++) {
        fprintf(out, "  ");
    }
}

static const char *redir_symbol(RedirType type) {
    switch (type) {
        case REDIR_IN:     return "<";
        case REDIR_OUT:    return ">";
        case REDIR_APPEND: return ">>";
    }
    return "?";
}

static void dump_redirs(const RedirList *redirs, FILE *out, int depth) {
    for (size_t i = 0; i < redirs->count; i++) {
        print_indent(out, depth);
        fprintf(out, "Redir(%s \"%s\")\n", redir_symbol(redirs->items[i].type), redirs->items[i].target);
    }
}

static void ast_dump_rec(const ASTNode *node, FILE *out, int depth) {
    if (!node) {
        print_indent(out, depth);
        fprintf(out, "(empty)\n");
        return;
    }

    switch (node->type) {
        case NODE_SIMPLE:
            print_indent(out, depth);
            fprintf(out, "SimpleCommand(");
            for (size_t i = 0; i < node->data.simple.argc; i++) {
                fprintf(out, "%s\"%s\"", i > 0 ? ", " : "", node->data.simple.argv[i]);
            }
            fprintf(out, ")\n");
            dump_redirs(&node->data.simple.redirs, out, depth + 1);
            break;

        case NODE_SUBSHELL:
            print_indent(out, depth);
            fprintf(out, "Subshell\n");
            ast_dump_rec(node->data.subshell.body, out, depth + 1);
            dump_redirs(&node->data.subshell.redirs, out, depth + 1);
            break;

        case NODE_PIPELINE:
            print_indent(out, depth);
            fprintf(out, "Pipeline(%zu)\n", node->data.pipeline.count);
            for (size_t i = 0; i < node->data.pipeline.count; i++) {
                ast_dump_rec(node->data.pipeline.commands[i], out, depth + 1);
            }
            break;

        case NODE_AND_OR:
            print_indent(out, depth);
            fprintf(out, "AndOr(%s)\n", node->data.and_or.op == OP_AND ? "&&" : "||");
            ast_dump_rec(node->data.and_or.left, out, depth + 1);
            ast_dump_rec(node->data.and_or.right, out, depth + 1);
            break;

        case NODE_LIST:
            print_indent(out, depth);
            fprintf(out, "List(%zu)\n", node->data.list.count);
            for (size_t i = 0; i < node->data.list.count; i++) {
                print_indent(out, depth + 1);
                fprintf(out, "Item[%zu] (%s)\n", i, node->data.list.items[i].background ? "background &" : "foreground ;");
                ast_dump_rec(node->data.list.items[i].node, out, depth + 2);
            }
            break;
    }
}

void ast_dump(const ASTNode *node, FILE *out) {
    if (!out) {
        return;
    }
    ast_dump_rec(node, out, 0);
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} DynStr;

static void ds_append(DynStr *ds, const char *s) {
    if (!s) {
        return;
    }
    size_t slen = strlen(s);
    if (ds->len + slen + 1 > ds->cap) {
        size_t new_cap = (ds->cap == 0) ? 64 : ds->cap * 2;
        while (new_cap < ds->len + slen + 1) {
            new_cap *= 2;
        }
        char *tmp = realloc(ds->buf, new_cap);
        if (!tmp) {
            return;
        }
        ds->buf = tmp;
        ds->cap = new_cap;
    }
    memcpy(ds->buf + ds->len, s, slen + 1);
    ds->len += slen;
}

static void ast_format_rec(const ASTNode *node, DynStr *ds) {
    if (!node) {
        return;
    }
    switch (node->type) {
        case NODE_SIMPLE:
            for (size_t i = 0; i < node->data.simple.argc; i++) {
                if (i > 0) {
                    ds_append(ds, " ");
                }
                ds_append(ds, node->data.simple.argv[i]);
            }
            for (size_t i = 0; i < node->data.simple.redirs.count; i++) {
                ds_append(ds, " ");
                ds_append(ds, redir_symbol(node->data.simple.redirs.items[i].type));
                ds_append(ds, " ");
                ds_append(ds, node->data.simple.redirs.items[i].target);
            }
            break;

        case NODE_SUBSHELL:
            ds_append(ds, "( ");
            ast_format_rec(node->data.subshell.body, ds);
            ds_append(ds, " )");
            for (size_t i = 0; i < node->data.subshell.redirs.count; i++) {
                ds_append(ds, " ");
                ds_append(ds, redir_symbol(node->data.subshell.redirs.items[i].type));
                ds_append(ds, " ");
                ds_append(ds, node->data.subshell.redirs.items[i].target);
            }
            break;

        case NODE_PIPELINE:
            for (size_t i = 0; i < node->data.pipeline.count; i++) {
                if (i > 0) {
                    ds_append(ds, " | ");
                }
                ast_format_rec(node->data.pipeline.commands[i], ds);
            }
            break;

        case NODE_AND_OR:
            ast_format_rec(node->data.and_or.left, ds);
            ds_append(ds, node->data.and_or.op == OP_AND ? " && " : " || ");
            ast_format_rec(node->data.and_or.right, ds);
            break;

        case NODE_LIST:
            for (size_t i = 0; i < node->data.list.count; i++) {
                if (i > 0) {
                    ds_append(ds, " ");
                }
                ast_format_rec(node->data.list.items[i].node, ds);
                if (node->data.list.items[i].background) {
                    ds_append(ds, " &");
                } else if (i + 1 < node->data.list.count) {
                    ds_append(ds, ";");
                }
            }
            break;
    }
}

char *ast_to_string(const ASTNode *node) {
    DynStr ds = {0};
    ds_append(&ds, "");
    ast_format_rec(node, &ds);
    return ds.buf ? ds.buf : strdup("");
}
