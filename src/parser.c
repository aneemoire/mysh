/*
    parser.c - синтаксический анализ

    Разбор методом рекурсивного спуска: каждому правилу грамматики соответствует функция
   parse_<имя_правила> Функция читает лексемы с позиции p->tok и заполняет переданный ей узел. Новый
   элемент массива сначала добавляется обнулённым, а потом заполняется, поэтому даже недостроенное
   при ошибке дерево корректно освобождается через ast_list_free.
*/
#include "parser.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "xalloc.h"

#define MAX_NESTING 1000 // Максимальная глубина вложенности скобок

typedef struct {
    const token *tok; // Указатель на текущий токен
    int nesting;      // Глубина вложенности скобок
    bool incomplete;
    char *error; // Сообщение об ошибке
    size_t error_size;
} parser;

// Добавляет в конец массива один обнулённый элемент размера elem_size.
static void *grow(void *array, size_t count, size_t elem_size)
{
    char *p = xrealloc(array, (count + 1) * elem_size);
    memset(p + count * elem_size, 0, elem_size);
    return p;
}

static token_type peek(const parser *p)
{
    return p->tok->type;
}

static void advance(parser *p)
{
    if (p->tok->type != TOK_EOF)
        p->tok++;
}

static void skip_newlines(parser *p)
{
    while (peek(p) == TOK_NEWLINE)
        advance(p);
}

static bool syntax_error(parser *p)
{
    if (peek(p) == TOK_EOF) {
        p->incomplete = true;
        snprintf(p->error, p->error_size, "syntax error: unexpected end of file");
    } else {
        const char *shown = peek(p) == TOK_WORD ? p->tok->word.text : token_spelling(peek(p));
        snprintf(p->error, p->error_size, "syntax error near unexpected token `%s'", shown);
    }
    return false;
}

static bool is_redirect_op(token_type t)
{
    return t == TOK_LESS || t == TOK_GREAT || t == TOK_DGREAT || t == TOK_LESSGREAT ||
           t == TOK_AMP_GREAT || t == TOK_AMP_DGREAT;
}

static redir_kind redirect_kind(token_type t)
{
    switch (t) {
    case TOK_LESS:
        return REDIR_IN;
    case TOK_GREAT:
        return REDIR_OUT;
    case TOK_DGREAT:
        return REDIR_APPEND;
    case TOK_LESSGREAT:
        return REDIR_READWRITE;
    case TOK_AMP_GREAT:
        return REDIR_ALL;
    default:
        return REDIR_ALL_APPEND;
    }
}

static bool parse_redirection(parser *p, command *c)
{
    redir_kind kind = redirect_kind(peek(p));

    advance(p);
    if (peek(p) != TOK_WORD)
        return syntax_error(p);

    c->redirs = grow(c->redirs, c->redir_count, sizeof *c->redirs);
    c->redirs[c->redir_count++] = (redirection){.kind = kind, .file = word_copy(&p->tok->word)};
    advance(p);
    return true;
}

static bool parse_simple(parser *p, command *c)
{
    c->kind = CMD_SIMPLE;
    for (;;) {
        if (is_redirect_op(peek(p))) {
            if (!parse_redirection(p, c))
                return false;
        } else if (peek(p) == TOK_WORD) {
            c->words = grow(c->words, c->word_count, sizeof *c->words);
            c->words[c->word_count++] = word_copy(&p->tok->word);
            advance(p);
        } else {
            break;
        }
    }
    if (c->word_count == 0)
        return syntax_error(p);
    return true;
}

static bool parse_list(parser *p, ast_list *list);

static bool parse_subshell(parser *p, command *c)
{
    c->kind = CMD_SUBSHELL;
    c->body = xcalloc(1, sizeof *c->body);

    if (p->nesting >= MAX_NESTING) {
        snprintf(p->error, p->error_size, "syntax error: nesting too deep");
        return false;
    }
    p->nesting++;
    advance(p); /* ( */
    skip_newlines(p);
    if (!parse_list(p, c->body))
        return false;
    if (peek(p) != TOK_RPAREN)
        return syntax_error(p);
    advance(p); /* ) */
    p->nesting--;

    while (is_redirect_op(peek(p)))
        if (!parse_redirection(p, c))
            return false;
    return true;
}

static bool parse_command(parser *p, command *c)
{
    if (peek(p) == TOK_LPAREN)
        return parse_subshell(p, c);
    return parse_simple(p, c);
}

static bool parse_pipeline(parser *p, pipeline *pl)
{
    for (;;) {
        pl->commands = grow(pl->commands, pl->count, sizeof *pl->commands);
        command *c = &pl->commands[pl->count++];

        if (!parse_command(p, c))
            return false;
        if (peek(p) != TOK_PIPE && peek(p) != TOK_PIPE_ERR)
            return true;
        c->pipe_stderr = peek(p) == TOK_PIPE_ERR;
        advance(p);
        skip_newlines(p);
    }
}

static bool parse_and_or(parser *p, and_or *ao)
{
    for (;;) {
        ao->pipelines = grow(ao->pipelines, ao->count, sizeof *ao->pipelines);
        if (!parse_pipeline(p, &ao->pipelines[ao->count++]))
            return false;
        if (peek(p) != TOK_AND_IF && peek(p) != TOK_OR_IF)
            return true;

        ao->ops = grow(ao->ops, ao->count - 1, sizeof *ao->ops);
        ao->ops[ao->count - 1] = peek(p) == TOK_AND_IF ? OP_AND : OP_OR;
        advance(p);
        skip_newlines(p);
    }
}

static bool parse_list(parser *p, ast_list *list)
{
    for (;;) {
        list->items = grow(list->items, list->count, sizeof *list->items);
        list_item *item = &list->items[list->count++];

        if (!parse_and_or(p, &item->body))
            return false;

        token_type sep = peek(p);
        if (sep != TOK_SEMI && sep != TOK_AMP && sep != TOK_NEWLINE)
            return true;
        item->background = sep == TOK_AMP;
        advance(p);
        skip_newlines(p);
        if (peek(p) == TOK_EOF || peek(p) == TOK_RPAREN)
            return true;
    }
}

parse_status parse(const token_list *tokens, ast_list *out, char *error, size_t error_size)
{
    parser p = {.tok = tokens->items, .error = error, .error_size = error_size};
    bool ok = true;

    *out = (ast_list){0};
    skip_newlines(&p);
    if (peek(&p) != TOK_EOF) {
        ok = parse_list(&p, out);
        if (ok && peek(&p) != TOK_EOF)
            ok = syntax_error(&p);
    }
    if (ok)
        return PARSE_OK;

    ast_list_free(out);
    return p.incomplete ? PARSE_INCOMPLETE : PARSE_ERROR;
}