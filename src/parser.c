/*
 * parser.c — Реализация парсера методом рекурсивного спуска.
 *
 * Грамматика (EBNF):
 *   list        = and_or , { ( ";" | "&" ) , [ and_or ] } ;
 *   and_or      = pipeline , { ( "&&" | "||" ) , pipeline } ;
 *   pipeline    = command , { "|" , command } ;
 *   command     = simple | subshell ;
 *   subshell    = "(" , list , ")" , { redirection } ;
 *   simple      = { redirection } , word , { word | redirection } ;
 *   redirection = ( "<" | ">" | ">>" ) , word ;
 */
#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const TokenList *tokens;
    size_t pos;
    bool error;
} Parser;

static const Token *peek(const Parser *p) {
    if (p->pos >= p->tokens->count) {
        return &p->tokens->items[p->tokens->count - 1];
    }
    return &p->tokens->items[p->pos];
}

static const Token *advance(Parser *p) {
    const Token *cur = peek(p);
    if (cur->type != TOK_EOF) {
        p->pos++;
    }
    return cur;
}

static bool is_redir_token(TokenType type) {
    return type == TOK_REDIR_IN || type == TOK_REDIR_OUT || type == TOK_REDIR_APPEND;
}

static void syntax_error(Parser *p, const Token *tok, const char *msg) {
    if (p->error) {
        return;
    }
    p->error = true;
    if (tok->type == TOK_WORD && tok->value) {
        fprintf(stderr, "mysh: syntax error: %s near '%s' (line %zu, col %zu)\n",
                msg, tok->value, tok->line, tok->col);
    } else {
        fprintf(stderr, "mysh: syntax error: %s near %s (line %zu, col %zu)\n",
                msg, lex_token_type_name(tok->type), tok->line, tok->col);
    }
}

static bool redir_list_push(RedirList *list, RedirType type, char *target) {
    if (list->count == list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 4 : list->capacity * 2;
        Redirection *tmp = realloc(list->items, new_cap * sizeof(Redirection));
        if (!tmp) {
            return false;
        }
        list->items = tmp;
        list->capacity = new_cap;
    }
    list->items[list->count++] = (Redirection){
        .type = type,
        .target = target,
    };
    return true;
}

static ASTNode *parse_list(Parser *p);
static ASTNode *parse_and_or(Parser *p);
static ASTNode *parse_pipeline(Parser *p);
static ASTNode *parse_command(Parser *p);
static ASTNode *parse_subshell(Parser *p);
static ASTNode *parse_simple(Parser *p);

static bool parse_redirection(Parser *p, RedirList *redirs) {
    const Token *op = advance(p);
    RedirType rtype;
    switch (op->type) {
        case TOK_REDIR_IN:     rtype = REDIR_IN; break;
        case TOK_REDIR_OUT:    rtype = REDIR_OUT; break;
        case TOK_REDIR_APPEND: rtype = REDIR_APPEND; break;
        default:
            syntax_error(p, op, "expected redirection operator");
            return false;
    }

    const Token *target = peek(p);
    if (target->type != TOK_WORD) {
        syntax_error(p, target, "expected filename after redirection");
        return false;
    }
    advance(p);

    char *copy = strdup(target->value);
    if (!copy || !redir_list_push(redirs, rtype, copy)) {
        free(copy);
        p->error = true;
        fprintf(stderr, "mysh: memory allocation failure in parser\n");
        return false;
    }
    return true;
}

/* simple = { redirection } , word , { word | redirection } ; */
static ASTNode *parse_simple(Parser *p) {
    ASTNode *node = calloc(1, sizeof(ASTNode));
    if (!node) {
        p->error = true;
        return NULL;
    }
    node->type = NODE_SIMPLE;

    size_t argv_cap = 0;

    while (!p->error) {
        const Token *tok = peek(p);
        if (is_redir_token(tok->type)) {
            if (!parse_redirection(p, &node->data.simple.redirs)) {
                ast_free(node);
                return NULL;
            }
        } else if (tok->type == TOK_WORD) {
            advance(p);
            if (node->data.simple.argc + 2 > argv_cap) {
                size_t new_cap = (argv_cap == 0) ? 8 : argv_cap * 2;
                char **tmp = realloc(node->data.simple.argv, new_cap * sizeof(char *));
                if (!tmp) {
                    p->error = true;
                    ast_free(node);
                    return NULL;
                }
                node->data.simple.argv = tmp;
                argv_cap = new_cap;
            }
            char *word_copy = strdup(tok->value);
            if (!word_copy) {
                p->error = true;
                ast_free(node);
                return NULL;
            }
            node->data.simple.argv[node->data.simple.argc++] = word_copy;
            node->data.simple.argv[node->data.simple.argc] = NULL;
        } else {
            break;
        }
    }

    if (node->data.simple.argc == 0) {
        syntax_error(p, peek(p), "expected command word");
        ast_free(node);
        return NULL;
    }

    return node;
}

/* subshell = "(" , list , ")" , { redirection } ; */
static ASTNode *parse_subshell(Parser *p) {
    const Token *lparen = advance(p); /* '(' */
    (void)lparen;

    while (peek(p)->type == TOK_NEWLINE) {
        advance(p);
    }

    if (peek(p)->type == TOK_RPAREN) {
        syntax_error(p, peek(p), "empty subshell is not allowed");
        return NULL;
    }

    ASTNode *body = parse_list(p);
    if (!body) {
        return NULL;
    }

    if (peek(p)->type != TOK_RPAREN) {
        syntax_error(p, peek(p), "expected ')' to close subshell");
        ast_free(body);
        return NULL;
    }
    advance(p); /* ')' */

    ASTNode *node = calloc(1, sizeof(ASTNode));
    if (!node) {
        p->error = true;
        ast_free(body);
        return NULL;
    }
    node->type = NODE_SUBSHELL;
    node->data.subshell.body = body;

    while (is_redir_token(peek(p)->type)) {
        if (!parse_redirection(p, &node->data.subshell.redirs)) {
            ast_free(node);
            return NULL;
        }
    }

    return node;
}

/* command = simple | subshell ; */
static ASTNode *parse_command(Parser *p) {
    const Token *tok = peek(p);
    if (tok->type == TOK_LPAREN) {
        return parse_subshell(p);
    }
    if (tok->type == TOK_WORD || is_redir_token(tok->type)) {
        return parse_simple(p);
    }
    syntax_error(p, tok, "expected command or '('");
    return NULL;
}

/* pipeline = command , { "|" , command } ; */
static ASTNode *parse_pipeline(Parser *p) {
    ASTNode *first = parse_command(p);
    if (!first) {
        return NULL;
    }

    if (peek(p)->type != TOK_PIPE) {
        return first;
    }

    ASTNode *pipe_node = calloc(1, sizeof(ASTNode));
    if (!pipe_node) {
        p->error = true;
        ast_free(first);
        return NULL;
    }
    pipe_node->type = NODE_PIPELINE;

    size_t cap = 4;
    pipe_node->data.pipeline.commands = malloc(cap * sizeof(ASTNode *));
    if (!pipe_node->data.pipeline.commands) {
        p->error = true;
        ast_free(first);
        free(pipe_node);
        return NULL;
    }
    pipe_node->data.pipeline.commands[0] = first;
    pipe_node->data.pipeline.count = 1;

    while (peek(p)->type == TOK_PIPE) {
        advance(p); /* '|' */
        ASTNode *next_cmd = parse_command(p);
        if (!next_cmd) {
            ast_free(pipe_node);
            return NULL;
        }
        if (pipe_node->data.pipeline.count == cap) {
            cap *= 2;
            ASTNode **tmp = realloc(pipe_node->data.pipeline.commands, cap * sizeof(ASTNode *));
            if (!tmp) {
                p->error = true;
                ast_free(next_cmd);
                ast_free(pipe_node);
                return NULL;
            }
            pipe_node->data.pipeline.commands = tmp;
        }
        pipe_node->data.pipeline.commands[pipe_node->data.pipeline.count++] = next_cmd;
    }

    return pipe_node;
}

/* and_or = pipeline , { ( "&&" | "||" ) , pipeline } ; */
static ASTNode *parse_and_or(Parser *p) {
    ASTNode *left = parse_pipeline(p);
    if (!left) {
        return NULL;
    }

    while (peek(p)->type == TOK_AND_IF || peek(p)->type == TOK_OR_IF) {
        TokenType op_tok = advance(p)->type;
        ASTNode *right = parse_pipeline(p);
        if (!right) {
            ast_free(left);
            return NULL;
        }
        ASTNode *parent = calloc(1, sizeof(ASTNode));
        if (!parent) {
            p->error = true;
            ast_free(left);
            ast_free(right);
            return NULL;
        }
        parent->type = NODE_AND_OR;
        parent->data.and_or.op = (op_tok == TOK_AND_IF) ? OP_AND : OP_OR;
        parent->data.and_or.left = left;
        parent->data.and_or.right = right;
        left = parent;
    }

    return left;
}

/* list = and_or , { ( ";" | "&" | "\n" ) , [ and_or ] } ; */
static ASTNode *parse_list(Parser *p) {
    ASTNode *first = parse_and_or(p);
    if (!first) {
        return NULL;
    }

    ASTNode *list_node = calloc(1, sizeof(ASTNode));
    if (!list_node) {
        p->error = true;
        ast_free(first);
        return NULL;
    }
    list_node->type = NODE_LIST;

    size_t cap = 4;
    list_node->data.list.items = malloc(cap * sizeof(ListItem));
    if (!list_node->data.list.items) {
        p->error = true;
        ast_free(first);
        free(list_node);
        return NULL;
    }
    list_node->data.list.items[0] = (ListItem){.node = first, .background = false};
    list_node->data.list.count = 1;

    while (peek(p)->type == TOK_SEMI || peek(p)->type == TOK_AMP || peek(p)->type == TOK_NEWLINE) {
        TokenType sep = advance(p)->type;
        if (sep == TOK_AMP) {
            list_node->data.list.items[list_node->data.list.count - 1].background = true;
        }

        /* Пропускаем дополнительные переводы строк после разделителя */
        while (peek(p)->type == TOK_NEWLINE) {
            advance(p);
        }

        /* Опциональный [ and_or ] может отсутствовать в конце списка */
        TokenType next_type = peek(p)->type;
        if (next_type == TOK_EOF || next_type == TOK_RPAREN) {
            break;
        }

        ASTNode *next_ao = parse_and_or(p);
        if (!next_ao) {
            ast_free(list_node);
            return NULL;
        }

        if (list_node->data.list.count == cap) {
            cap *= 2;
            ListItem *tmp = realloc(list_node->data.list.items, cap * sizeof(ListItem));
            if (!tmp) {
                p->error = true;
                ast_free(next_ao);
                ast_free(list_node);
                return NULL;
            }
            list_node->data.list.items = tmp;
        }
        list_node->data.list.items[list_node->data.list.count++] = (ListItem){
            .node = next_ao,
            .background = false,
        };
    }

    return list_node;
}

ASTNode *parse_tokens(const TokenList *tokens, bool *had_error) {
    *had_error = false;
    if (!tokens || tokens->count == 0) {
        return NULL;
    }

    Parser p = {
        .tokens = tokens,
        .pos = 0,
        .error = false,
    };

    while (peek(&p)->type == TOK_NEWLINE) {
        advance(&p);
    }

    if (peek(&p)->type == TOK_EOF) {
        return NULL;
    }

    ASTNode *root = parse_list(&p);
    if (!root) {
        *had_error = true;
        return NULL;
    }

    while (peek(&p)->type == TOK_NEWLINE) {
        advance(&p);
    }

    if (peek(&p)->type != TOK_EOF) {
        syntax_error(&p, peek(&p), "unexpected token");
        ast_free(root);
        *had_error = true;
        return NULL;
    }

    return root;
}
