/*
    shell.c - главный цикл интерпретатора.

    Строки копятся в буфере pending, пока команда не станет законченной:
    лексер или парсер отвечают "не закончено", если ввод оборвался внутри
    кавычек, скобок или после оператора вроде | и &&.
    Законченная команда выполняется, буфер очищается.
*/
#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "ast.h"
#include "executor.h"
#include "jobs.h"
#include "lexer.h"
#include "lineedit.h"
#include "mysh_getline.h"
#include "parser.h"
#include "strbuf.h"
#include "xalloc.h"

#define EXIT_SYNTAX_ERROR 2
#define EXIT_INTERRUPTED  130 // 128 + SIGINT: строку отменили Ctrl-C
#define ERROR_TEXT_SIZE   128
#define PROMPT_SIZE       4096
#define SECONDARY_PROMPT  "> "
#define EOF_ERROR         "mysh: syntax error: unexpected end of file\n"

typedef enum {
    TEXT_DONE,
    TEXT_INCOMPLETE,
    TEXT_SYNTAX_ERROR,
} text_result;

// Прогоняет текст через все фазы
static text_result run_text(const char *text, run_mode mode, shell_state *sh)
{
    token_list tokens;

    if (lex(text, &tokens) == LEX_INCOMPLETE)
        return TEXT_INCOMPLETE;
    if (mode == RUN_DUMP_TOKENS) {
        token_list_dump(&tokens, stdout);
        token_list_free(&tokens);
        return TEXT_DONE;
    }

    ast_list tree;
    char error[ERROR_TEXT_SIZE];
    parse_status st = parse(&tokens, &tree, error, sizeof error);
    token_list_free(&tokens);

    if (st == PARSE_INCOMPLETE)
        return TEXT_INCOMPLETE;
    if (st == PARSE_ERROR) {
        fprintf(stderr, "mysh: %s\n", error);
        sh->last_status = EXIT_SYNTAX_ERROR;
        return TEXT_SYNTAX_ERROR;
    }

    if (mode == RUN_DUMP_AST)
        ast_list_dump(&tree, stdout);
    else
        exec_list(&tree, sh);
    ast_list_free(&tree);
    return TEXT_DONE;
}

static int final_status(const shell_state *sh)
{
    return sh->exit_requested ? sh->exit_code : sh->last_status;
}

int shell_run_string(const char *text, run_mode mode)
{
    shell_state sh = {0};

    if (mode == RUN_EXECUTE)
        jobs_init(false);

    switch (run_text(text, mode, &sh)) {
    case TEXT_INCOMPLETE:
        fputs(EOF_ERROR, stderr);
        return EXIT_SYNTAX_ERROR;
    case TEXT_SYNTAX_ERROR:
        return EXIT_SYNTAX_ERROR;
    case TEXT_DONE:
        break;
    }
    return final_status(&sh);
}

// Приглашение: "/текущий/каталог$ " или "> " для продолжения команды.
static char *make_prompt(bool continuation)
{
    char dir[PROMPT_SIZE];
    strbuf prompt;

    if (continuation)
        return xstrdup(SECONDARY_PROMPT);
    strbuf_init(&prompt);
    strbuf_append(&prompt, getcwd(dir, sizeof dir) != NULL ? dir : "mysh");
    strbuf_append(&prompt, "$ ");
    return prompt.data;
}

// Читает следующую строку без '\n': с терминала через редактор строки, иначе собственным
// mysh_getline.
static line_status read_line(const shell_state *sh, bool continuation, char **line)
{
    if (sh->interactive) {
        char *prompt = make_prompt(continuation);
        line_status st = lineedit_read(prompt, line);
        free(prompt);
        return st;
    }

    size_t cap = 0;
    *line = NULL;
    long n = mysh_getline(line, &cap, stdin);
    if (n < 0) {
        if (ferror(stdin))
            fprintf(stderr, "mysh: read: %s\n", strerror(errno));
        free(*line);
        *line = NULL;
        return LINE_EOF;
    }
    if (n > 0 && (*line)[n - 1] == '\n')
        (*line)[n - 1] = '\0';
    return LINE_OK;
}

// Конец ввода (Ctrl-D) на пустой строке. Возвращает true, если пора выйти; при остановленных
// заданиях первый раз только предупреждает.
static bool accept_eof(shell_state *sh)
{
    if (sh->job_control && jobs_have_stopped() && !sh->exit_warned) {
        fprintf(stderr, "mysh: There are stopped jobs.\n");
        sh->exit_warned = true;
        return false;
    }
    if (sh->interactive)
        fputs("exit\n", stderr);
    return true;
}

int shell_run_stdin(run_mode mode)
{
    shell_state sh = {0};
    strbuf pending;

    if (mode == RUN_EXECUTE) {
        sh.interactive = isatty(STDIN_FILENO);
        sh.job_control = jobs_init(sh.interactive);
    }
    if (!sh.interactive)
        setvbuf(stdin, NULL, _IONBF, 0);

    strbuf_init(&pending);
    for (;;) {
        bool continuation = pending.len > 0;
        char *line;

        if (sh.job_control && !continuation)
            jobs_notify();

        line_status st = read_line(&sh, continuation, &line);
        if (st == LINE_CANCELLED) {
            strbuf_clear(&pending);
            sh.last_status = EXIT_INTERRUPTED;
            continue;
        }
        if (st == LINE_EOF) {
            if (continuation) {
                fputs(EOF_ERROR, stderr);
                sh.last_status = EXIT_SYNTAX_ERROR;
                if (!sh.interactive)
                    break;
                strbuf_clear(&pending);
                continue;
            }
            if (accept_eof(&sh))
                break;
            continue;
        }

        strbuf_append(&pending, line);
        strbuf_push(&pending, '\n');
        free(line);

        text_result r = run_text(pending.data, mode, &sh);
        if (r == TEXT_INCOMPLETE)
            continue;
        strbuf_clear(&pending);
        if ((r == TEXT_SYNTAX_ERROR && !sh.interactive) || sh.exit_requested)
            break;
    }
    strbuf_free(&pending);

    if (sh.interactive)
        jobs_hangup_all();
    return final_status(&sh);
}