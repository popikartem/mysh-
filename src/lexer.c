/*
 * lexer.c — Реализация лексического анализатора mysh.
 * Не выполняет системных вызовов; работает исключительно с буфером строки.
 */
#include "lexer.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static bool sb_init(StrBuf *sb) {
    sb->cap = 32;
    sb->len = 0;
    sb->data = malloc(sb->cap);
    if (!sb->data) {
        return false;
    }
    sb->data[0] = '\0';
    return true;
}

static bool sb_push_char(StrBuf *sb, char c) {
    if (sb->len + 2 > sb->cap) {
        size_t new_cap = sb->cap * 2;
        char *tmp = realloc(sb->data, new_cap);
        if (!tmp) {
            return false;
        }
        sb->data = tmp;
        sb->cap = new_cap;
    }
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
    return true;
}

static bool token_list_push(TokenList *list, TokenType type, char *value, size_t line, size_t col) {
    if (list->count == list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 16 : list->capacity * 2;
        Token *tmp = realloc(list->items, new_cap * sizeof(Token));
        if (!tmp) {
            return false;
        }
        list->items = tmp;
        list->capacity = new_cap;
    }
    list->items[list->count++] = (Token){
        .type = type,
        .value = value,
        .line = line,
        .col = col,
    };
    return true;
}

static bool is_meta_char(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
           c == '|' || c == '&' || c == ';' ||
           c == '(' || c == ')' || c == '<' || c == '>';
}

const char *lex_token_type_name(TokenType type) {
    switch (type) {
        case TOK_WORD:         return "WORD";
        case TOK_SEMI:         return "SEMI";
        case TOK_AMP:          return "AMP";
        case TOK_AND_IF:       return "AND_IF";
        case TOK_OR_IF:        return "OR_IF";
        case TOK_PIPE:         return "PIPE";
        case TOK_LPAREN:       return "LPAREN";
        case TOK_RPAREN:       return "RPAREN";
        case TOK_REDIR_IN:     return "REDIR_IN";
        case TOK_REDIR_OUT:    return "REDIR_OUT";
        case TOK_REDIR_APPEND: return "REDIR_APPEND";
        case TOK_NEWLINE:      return "NEWLINE";
        case TOK_EOF:          return "EOF";
    }
    return "UNKNOWN";
}

bool lex_tokenize(const char *input, TokenList *out_tokens) {
    out_tokens->items = NULL;
    out_tokens->count = 0;
    out_tokens->capacity = 0;

    size_t i = 0;
    size_t line = 1;
    size_t col = 1;

    while (input[i] != '\0') {
        char c = input[i];

        /* Пробелы и табуляция */
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            col++;
            continue;
        }

        /* Перевод строки */
        if (c == '\n') {
            if (!token_list_push(out_tokens, TOK_NEWLINE, NULL, line, col)) {
                goto oom_error;
            }
            i++;
            line++;
            col = 1;
            continue;
        }

        /* Метасимволы и операторы */
        if (c == ';') {
            if (!token_list_push(out_tokens, TOK_SEMI, NULL, line, col)) {
                goto oom_error;
            }
            i++;
            col++;
            continue;
        }

        if (c == '(') {
            if (!token_list_push(out_tokens, TOK_LPAREN, NULL, line, col)) {
                goto oom_error;
            }
            i++;
            col++;
            continue;
        }

        if (c == ')') {
            if (!token_list_push(out_tokens, TOK_RPAREN, NULL, line, col)) {
                goto oom_error;
            }
            i++;
            col++;
            continue;
        }

        if (c == '|') {
            if (input[i + 1] == '|') {
                if (!token_list_push(out_tokens, TOK_OR_IF, NULL, line, col)) {
                    goto oom_error;
                }
                i += 2;
                col += 2;
            } else {
                if (!token_list_push(out_tokens, TOK_PIPE, NULL, line, col)) {
                    goto oom_error;
                }
                i++;
                col++;
            }
            continue;
        }

        if (c == '&') {
            if (input[i + 1] == '>') {
                fprintf(stderr, "mysh: syntax error: unsupported operator '&>' at line %zu, col %zu\n", line, col);
                lex_free_tokens(out_tokens);
                return false;
            }
            if (input[i + 1] == '&') {
                if (!token_list_push(out_tokens, TOK_AND_IF, NULL, line, col)) {
                    goto oom_error;
                }
                i += 2;
                col += 2;
            } else {
                if (!token_list_push(out_tokens, TOK_AMP, NULL, line, col)) {
                    goto oom_error;
                }
                i++;
                col++;
            }
            continue;
        }

        if (c == '<') {
            if (input[i + 1] == '<' || input[i + 1] == '>' || input[i + 1] == '&') {
                fprintf(stderr, "mysh: syntax error: unsupported redirection operator at line %zu, col %zu\n", line, col);
                lex_free_tokens(out_tokens);
                return false;
            }
            if (!token_list_push(out_tokens, TOK_REDIR_IN, NULL, line, col)) {
                goto oom_error;
            }
            i++;
            col++;
            continue;
        }

        if (c == '>') {
            if (input[i + 1] == '|' || input[i + 1] == '&') {
                fprintf(stderr, "mysh: syntax error: unsupported redirection operator at line %zu, col %zu\n", line, col);
                lex_free_tokens(out_tokens);
                return false;
            }
            if (input[i + 1] == '>') {
                if (!token_list_push(out_tokens, TOK_REDIR_APPEND, NULL, line, col)) {
                    goto oom_error;
                }
                i += 2;
                col += 2;
            } else {
                if (!token_list_push(out_tokens, TOK_REDIR_OUT, NULL, line, col)) {
                    goto oom_error;
                }
                i++;
                col++;
            }
            continue;
        }

        /* Разбор слова (word): обычные символы, '\.', '...' и "..." */
        size_t start_line = line;
        size_t start_col = col;
        StrBuf sb;
        if (!sb_init(&sb)) {
            goto oom_error;
        }

        while (input[i] != '\0' && !is_meta_char(input[i])) {
            char cur = input[i];

            if (cur == '\\') {
                i++;
                col++;
                if (input[i] == '\0') {
                    fprintf(stderr, "mysh: syntax error: trailing backslash at line %zu, col %zu\n", start_line, start_col);
                    free(sb.data);
                    lex_free_tokens(out_tokens);
                    return false;
                }
                if (input[i] == '\n') {
                    /* Продолжение строки */
                    i++;
                    line++;
                    col = 1;
                } else {
                    if (!sb_push_char(&sb, input[i])) {
                        free(sb.data);
                        goto oom_error;
                    }
                    i++;
                    col++;
                }
            } else if (cur == '\'') {
                i++;
                col++;
                while (input[i] != '\0' && input[i] != '\'') {
                    if (!sb_push_char(&sb, input[i])) {
                        free(sb.data);
                        goto oom_error;
                    }
                    if (input[i] == '\n') {
                        line++;
                        col = 1;
                    } else {
                        col++;
                    }
                    i++;
                }
                if (input[i] != '\'') {
                    fprintf(stderr, "mysh: syntax error: unclosed single quote at line %zu, col %zu\n", start_line, start_col);
                    free(sb.data);
                    lex_free_tokens(out_tokens);
                    return false;
                }
                i++;
                col++;
            } else if (cur == '"') {
                i++;
                col++;
                while (input[i] != '\0' && input[i] != '"') {
                    if (input[i] == '\\') {
                        i++;
                        col++;
                        if (input[i] == '\0') {
                            fprintf(stderr, "mysh: syntax error: unclosed double quote at line %zu, col %zu\n", start_line, start_col);
                            free(sb.data);
                            lex_free_tokens(out_tokens);
                            return false;
                        }
                        char next = input[i];
                        if (next == '"' || next == '\\' || next == '$' || next == '`') {
                            if (!sb_push_char(&sb, next)) {
                                free(sb.data);
                                goto oom_error;
                            }
                            i++;
                            col++;
                        } else if (next == '\n') {
                            i++;
                            line++;
                            col = 1;
                        } else {
                            /* Внутри двойных кавычек обратный слэш перед прочими символами сохраняется */
                            if (!sb_push_char(&sb, '\\') || !sb_push_char(&sb, next)) {
                                free(sb.data);
                                goto oom_error;
                            }
                            i++;
                            col++;
                        }
                    } else {
                        if (!sb_push_char(&sb, input[i])) {
                            free(sb.data);
                            goto oom_error;
                        }
                        if (input[i] == '\n') {
                            line++;
                            col = 1;
                        } else {
                            col++;
                        }
                        i++;
                    }
                }
                if (input[i] != '"') {
                    fprintf(stderr, "mysh: syntax error: unclosed double quote at line %zu, col %zu\n", start_line, start_col);
                    free(sb.data);
                    lex_free_tokens(out_tokens);
                    return false;
                }
                i++;
                col++;
            } else {
                if (!sb_push_char(&sb, cur)) {
                    free(sb.data);
                    goto oom_error;
                }
                i++;
                col++;
            }
        }

        if (!token_list_push(out_tokens, TOK_WORD, sb.data, start_line, start_col)) {
            free(sb.data);
            goto oom_error;
        }
    }

    if (!token_list_push(out_tokens, TOK_EOF, NULL, line, col)) {
        goto oom_error;
    }
    return true;

oom_error:
    fprintf(stderr, "mysh: memory allocation failure in lexer\n");
    lex_free_tokens(out_tokens);
    return false;
}

void lex_free_tokens(TokenList *tokens) {
    if (!tokens || !tokens->items) {
        return;
    }
    for (size_t i = 0; i < tokens->count; i++) {
        free(tokens->items[i].value);
    }
    free(tokens->items);
    tokens->items = NULL;
    tokens->count = 0;
    tokens->capacity = 0;
}

void lex_dump_tokens(const TokenList *tokens, FILE *out) {
    if (!tokens || !out) {
        return;
    }
    for (size_t i = 0; i < tokens->count; i++) {
        const Token *t = &tokens->items[i];
        if (t->type == TOK_WORD) {
            fprintf(out, "[%zu:%zu] %s(\"%s\")\n", t->line, t->col, lex_token_type_name(t->type), t->value ? t->value : "");
        } else {
            fprintf(out, "[%zu:%zu] %s\n", t->line, t->col, lex_token_type_name(t->type));
        }
    }
}
