/*
 * main.c — Точка входа mysh: разбор аргументов CLI (-c, --dump-tokens, --dump-ast),
 * интерактивный и неинтерактивный циклы чтения и исполнения команд.
 */
#include "ast.h"
#include "exec.h"
#include "jobs.h"
#include "lexer.h"
#include "parser.h"
#include "signals.h"

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    bool dump_tokens;
    bool dump_ast;
    const char *cmd_string;
} CliOptions;

static void print_usage(FILE *out) {
    fprintf(out, "Usage: mysh [OPTIONS] [-c 'command']\n");
    fprintf(out, "Options:\n");
    fprintf(out, "  -c <command>     Execute command string and exit\n");
    fprintf(out, "  --dump-tokens    Print lexical token stream and exit\n");
    fprintf(out, "  --dump-ast       Print abstract syntax tree and exit\n");
    fprintf(out, "  --help           Display this help message\n");
}

static bool parse_cli(int argc, char *argv[], CliOptions *opts) {
    memset(opts, 0, sizeof(*opts));

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dump-tokens") == 0) {
            opts->dump_tokens = true;
        } else if (strcmp(argv[i], "--dump-ast") == 0) {
            opts->dump_ast = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(stdout);
            exit(EXIT_SUCCESS);
        } else if (strcmp(argv[i], "-c") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "mysh: -c: option requires an argument\n");
                return false;
            }
            opts->cmd_string = argv[++i];
        } else {
            fprintf(stderr, "mysh: %s: unsupported option or script argument\n", argv[i]);
            return false;
        }
    }

    return true;
}

/* Чтение строки из потока с повторной попыткой при прерывании сигналом (EINTR). */
static ssize_t read_line_safe(char **lineptr, size_t *n, FILE *stream) {
    while (true) {
        errno = 0;
        ssize_t len = getline(lineptr, n, stream);
        if (len >= 0) {
            return len;
        }
        if (feof(stream)) {
            return -1;
        }
        if (errno == EINTR) {
            clearerr(stream);
            continue;
        }
        return -1;
    }
}

/* Обработка одной порции входного текста (лексинг -> парсинг -> исполнение). */
static int process_input(const char *input, const CliOptions *opts, int last_status,
                         bool *should_exit, int *exit_code) {
    TokenList tokens;
    if (!lex_tokenize(input, &tokens)) {
        return 2;
    }

    if (opts->dump_tokens) {
        lex_dump_tokens(&tokens, stdout);
        lex_free_tokens(&tokens);
        *should_exit = true;
        *exit_code = 0;
        return 0;
    }

    bool parse_error = false;
    ASTNode *ast = parse_tokens(&tokens, &parse_error);
    lex_free_tokens(&tokens);

    if (parse_error) {
        return 2;
    }

    if (opts->dump_ast) {
        ast_dump(ast, stdout);
        ast_free(ast);
        *should_exit = true;
        *exit_code = 0;
        return 0;
    }

    if (!ast) {
        return last_status;
    }

    int status = exec_ast(ast, last_status, should_exit, exit_code);
    ast_free(ast);
    return status;
}

int main(int argc, char *argv[]) {
    CliOptions opts;
    if (!parse_cli(argc, argv, &opts)) {
        return 2;
    }

    bool interactive = (opts.cmd_string == NULL) &&
                       !opts.dump_tokens &&
                       !opts.dump_ast &&
                       (isatty(STDIN_FILENO) == 1);

    if (interactive) {
        signals_init_interactive();
    } else {
        signals_init_noninteractive();
    }
    jobs_init(interactive);

    int last_status = 0;
    bool should_exit = false;
    int exit_code = 0;

    if (opts.cmd_string != NULL) {
        last_status = process_input(opts.cmd_string, &opts, last_status, &should_exit, &exit_code);
        jobs_cleanup();
        return should_exit ? exit_code : last_status;
    }

    /* Чтение всего stdin разом для --dump-tokens / --dump-ast при перенаправлении входа */
    if (opts.dump_tokens || opts.dump_ast) {
        char *buf = NULL;
        size_t cap = 0;
        size_t total = 0;
        char chunk[4096];

        while (true) {
            size_t r = fread(chunk, 1, sizeof(chunk), stdin);
            if (r > 0) {
                if (total + r + 1 > cap) {
                    size_t new_cap = (cap == 0) ? 8192 : cap * 2;
                    while (new_cap < total + r + 1) {
                        new_cap *= 2;
                    }
                    char *tmp = realloc(buf, new_cap);
                    if (!tmp) {
                        free(buf);
                        jobs_cleanup();
                        return 1;
                    }
                    buf = tmp;
                    cap = new_cap;
                }
                memcpy(buf + total, chunk, r);
                total += r;
                buf[total] = '\0';
            }
            if (r < sizeof(chunk)) {
                if (ferror(stdin) && errno == EINTR) {
                    clearerr(stdin);
                    continue;
                }
                break;
            }
        }

        last_status = process_input(buf ? buf : "", &opts, last_status, &should_exit, &exit_code);
        free(buf);
        jobs_cleanup();
        return should_exit ? exit_code : last_status;
    }

    /* Интерактивный REPL или построчное чтение из stdin (mysh < файл) */
    char *line = NULL;
    size_t line_cap = 0;
    char cwd[PATH_MAX];

    while (!should_exit) {
        jobs_notify_and_cleanup();

        if (interactive) {
            if (getcwd(cwd, sizeof(cwd)) != NULL) {
                printf("mysh:%s$ ", cwd);
            } else {
                printf("mysh$ ");
            }
            fflush(stdout);
        }

        ssize_t nread = read_line_safe(&line, &line_cap, stdin);
        if (nread < 0) {
            if (interactive) {
                putchar('\n');
            }
            break;
        }

        last_status = process_input(line, &opts, last_status, &should_exit, &exit_code);
    }

    free(line);
    jobs_notify_and_cleanup();
    jobs_cleanup();
    return should_exit ? exit_code : last_status;
}
