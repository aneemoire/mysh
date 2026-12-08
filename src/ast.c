/*
    ast.c — освобождение, текст и печать дерева команд
*/

#include "ast.h"
 
#include <stdlib.h>
#include <string.h>
#include "strbuf.h"

#define INDENT_WIDTH 2 

// освобождение

static void command_free(command *c)
{
    for (size_t i = 0; i < c->word_count; i++)
        word_free(&c->words[i]);
    free(c->words);

    for (size_t i = 0; i < c->redir_count; i++)
        word_free(&c->redirs[i].file);
    free(c->redirs);

    if (c->body != NULL) {
        ast_list_free(c->body);
        free(c->body);
    }
}

static void pipeline_free(pipeline *pl)
{
    for (size_t i = 0; i < pl->count; i++)
        command_free(&pl->commands[i]);
    free(pl->commands);
}

static void and_or_free(and_or *ao)
{
    for (size_t i = 0; i < ao->count; i++)
        pipeline_free(&ao->pipelines[i]);
    free(ao->pipelines);
    free(ao->ops);
}

void ast_list_free(ast_list *list)
{
    for (size_t i = 0; i < list->count; i++)
        and_or_free(&list->items[i].body);
    free(list->items);
    *list = (ast_list){0};
}

// текст команды

static const char *const REDIR_TEXT[] = {
    [REDIR_IN] = "<",         [REDIR_OUT] = ">",  [REDIR_APPEND] = ">>",
    [REDIR_READWRITE] = "<>", [REDIR_ALL] = "&>", [REDIR_ALL_APPEND] = "&>>",
};

static void append_list(strbuf *b, const ast_list *list);

static void append_word(strbuf *b, const word *w)
{
    const char *t = w->text;
    const char *q = w->quoting;

    if (t[0] == '\0') { 
        strbuf_append(b, "''");
        return;
    }
    for (size_t i = 0; t[i] != '\0';) {
        char kind = q[i];

        if (kind == QUOTE_NONE) {
            strbuf_push(b, t[i++]);
        } else if (kind == QUOTE_ESCAPED) {
            strbuf_push(b, '\\');
            strbuf_push(b, t[i++]);
        } else {
            char mark = kind == QUOTE_SINGLE ? '\'' : '"';

            strbuf_push(b, mark);
            for (; t[i] != '\0' && q[i] == kind; i++) {
                if (kind == QUOTE_DOUBLE && (t[i] == '"' || t[i] == '\\'))
                    strbuf_push(b, '\\'); 
                strbuf_push(b, t[i]);
            }
            strbuf_push(b, mark);
        }
    }
}

static void append_redirs(strbuf *b, const command *c)
{
    for (size_t i = 0; i < c->redir_count; i++) {
        strbuf_append(b, " ");
        strbuf_append(b, REDIR_TEXT[c->redirs[i].kind]);
        strbuf_append(b, " ");
        append_word(b, &c->redirs[i].file);
    }
}

static void append_command(strbuf *b, const command *c)
{
    if (c->kind == CMD_SUBSHELL) {
        strbuf_append(b, "(");
        append_list(b, c->body);
        strbuf_append(b, ")");
    } else {
        for (size_t i = 0; i < c->word_count; i++) {
            if (i > 0)
                strbuf_append(b, " ");
            append_word(b, &c->words[i]);
        }
    }
    append_redirs(b, c);
}

static void append_pipeline(strbuf *b, const pipeline *pl)
{
    for (size_t i = 0; i < pl->count; i++) {
        append_command(b, &pl->commands[i]);
        if (i + 1 < pl->count)
            strbuf_append(b, pl->commands[i].pipe_stderr ? " |& " : " | ");
    }
}

static void append_and_or(strbuf *b, const and_or *ao)
{
    for (size_t i = 0; i < ao->count; i++) {
        append_pipeline(b, &ao->pipelines[i]);
        if (i + 1 < ao->count)
            strbuf_append(b, ao->ops[i] == OP_AND ? " && " : " || ");
    }
}

static void append_list(strbuf *b, const ast_list *list)
{
    for (size_t i = 0; i < list->count; i++) {
        append_and_or(b, &list->items[i].body);
        if (list->items[i].background)
            strbuf_append(b, " &");
        else if (i + 1 < list->count)
            strbuf_append(b, ";");
        if (i + 1 < list->count)
            strbuf_append(b, " ");
    }
}

static void indent(FILE *out, int depth)
{
    fprintf(out, "%*s", depth * INDENT_WIDTH, "");
}
 
static void dump_list(const ast_list *list, FILE *out, int depth);
 
static void dump_command(const command *c, FILE *out, int depth)
{
    indent(out, depth);
    if (c->kind == CMD_SIMPLE) {
        fputs("SIMPLE argv=[", out);
        for (size_t i = 0; i < c->word_count; i++)
            fprintf(out, "%s%s", i > 0 ? " " : "", c->words[i].text);
        fputc(']', out);
        for (size_t i = 0; i < c->redir_count; i++)
            fprintf(out, " %s%s", REDIR_TEXT[c->redirs[i].kind], c->redirs[i].file.text);
        fputc('\n', out);
    } else {
        fputs("SUBSHELL\n", out);
        dump_list(c->body, out, depth + 1);
        for (size_t i = 0; i < c->redir_count; i++) {
            indent(out, depth + 1);
            fprintf(out, "REDIR %s%s\n", REDIR_TEXT[c->redirs[i].kind], c->redirs[i].file.text);
        }
    }
    if (c->pipe_stderr) {
        indent(out, depth);
        fputs("|&\n", out);
    }
}
 
static void dump_pipeline(const pipeline *pl, FILE *out, int depth)
{
    if (pl->count > 1) {
        indent(out, depth);
        fputs("PIPELINE\n", out);
        depth++;
    }
    for (size_t i = 0; i < pl->count; i++)
        dump_command(&pl->commands[i], out, depth);
}
 
static void dump_and_or(const and_or *ao, FILE *out, int depth)
{
    if (ao->count > 1) {
        indent(out, depth);
        fputs("AND_OR\n", out);
        depth++;
    }
    for (size_t i = 0; i < ao->count; i++) {
        dump_pipeline(&ao->pipelines[i], out, depth);
        if (i + 1 < ao->count) {
            indent(out, depth);
            fputs(ao->ops[i] == OP_AND ? "&&\n" : "||\n", out);
        }
    }
}
 
static void dump_list(const ast_list *list, FILE *out, int depth)
{
    for (size_t i = 0; i < list->count; i++) {
        dump_and_or(&list->items[i].body, out, depth);
        if (list->items[i].background || i + 1 < list->count) {
            indent(out, depth);
            fputs(list->items[i].background ? "&\n" : ";\n", out);
        }
    }
}
 
void ast_list_dump(const ast_list *list, FILE *out)
{
    if (list->count == 0)
        fputs("(empty)\n", out);
    else
        dump_list(list, out, 0);
}

char *ast_pipeline_text(const pipeline *pl)
{
    strbuf b;
    strbuf_init(&b);
    append_pipeline(&b, pl);
    return b.data;
}

char *ast_and_or_text(const and_or *ao)
{
    strbuf b;
    strbuf_init(&b);
    append_and_or(&b, ao);
    return b.data;
}