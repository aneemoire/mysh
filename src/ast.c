/*
    ast.c — память и печать дерева команд
*/

#include "ast.h"
 
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define VEC_INIT 4 
#define TEXT_INIT 64 // начальная ёмкость буфера для текста команды
// символы, которые слову не нужно брать в кавычки при печати
#define TEXT_SAFE_CHARS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@%+=:,./-" 

struct ast_block {
    ast_block *next;
    _Alignas(max_align_t) char data[];
};

void *ast_alloc(ast_block **mem, size_t size)
{
    ast_block *b = calloc(1, sizeof *b + size);
 
    if (b == NULL)
        return NULL;
    b->next = *mem;
    *mem = b;
    return b->data;
}
 
void *ast_vec_add(ast_block **mem, ast_vec *v, size_t elem)
{
    if (v->n == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : VEC_INIT;
        void *data = ast_alloc(mem, cap * elem);
 
        if (data == NULL)
            return NULL;
        if (v->n > 0) 
            memcpy(data, v->data, v->n * elem);
        v->data = data;
        v->cap = cap;
    }
    return (char *)v->data + v->n++ * elem;
}
 
char *ast_strdup(ast_block **mem, const char *s)
{
    size_t n = strlen(s) + 1;
    char *copy = ast_alloc(mem, n);
 
    if (copy != NULL)
        memcpy(copy, s, n);
    return copy;
}
 
void ast_list_free(ast_list *list)
{
    ast_block *next;
 
    for (ast_block *b = list->mem; b != NULL; b = next) {
        next = b->next;
        free(b);
    }
    *list = (ast_list){ 0 };
}
 
static const char *const REDIR_SYM[] = {
    [REDIR_IN] = "<", [REDIR_OUT] = ">", [REDIR_APPEND] = ">>"
};
 
static void indent(FILE *out, int depth)
{
    fprintf(out, "%*s", depth * 2, "");
}
 
static void dump_list(const ast_list *l, FILE *out, int depth);
 
static void dump_command(const command *c, FILE *out, int depth)
{
    indent(out, depth);
    if (c->type == CMD_SIMPLE) {
        const simple_command *s = &c->as.simple;
 
        fputs("SIMPLE argv=[", out);
        for (size_t i = 0; i < s->argv_count; i++)
            fprintf(out, "%s%s", i ? " " : "", s->argv[i]);
        fputc(']', out);
        for (size_t i = 0; i < s->redirs_count; i++)
            fprintf(out, " %s%s", REDIR_SYM[s->redirs[i].op], s->redirs[i].file);
        fputc('\n', out);
        return;
    }
    fputs("SUBSHELL\n", out);
    dump_list(c->as.subshell.body, out, depth + 1);
    for (size_t i = 0; i < c->as.subshell.redirs_count; i++) {
        indent(out, depth + 1);
        fprintf(out, "REDIR %s%s\n", REDIR_SYM[c->as.subshell.redirs[i].op],
                c->as.subshell.redirs[i].file);
    }
}
 
static void dump_pipeline(const pipeline *pl, FILE *out, int depth)
{
    if (pl->count > 1) {
        indent(out, depth++);
        fputs("PIPELINE\n", out);
    }
    for (size_t i = 0; i < pl->count; i++)
        dump_command(&pl->commands[i], out, depth);
}
 
static void dump_and_or(const and_or *ao, FILE *out, int depth)
{
    if (ao->count > 1) {
        indent(out, depth++);
        fputs("AND_OR\n", out);
    }
    for (size_t i = 0; i < ao->count; i++) {
        dump_pipeline(&ao->pipelines[i], out, depth);
        if (i + 1 < ao->count) {
            indent(out, depth);
            fputs(ao->ops[i] == AND_IF_OP ? "&&\n" : "||\n", out);
        }
    }
}
 
static void dump_list(const ast_list *l, FILE *out, int depth)
{
    for (size_t i = 0; i < l->count; i++) {
        dump_and_or(&l->items[i], out, depth);
        if (l->seps[i] != SEP_NONE) {
            indent(out, depth);
            fputs(l->seps[i] == SEP_SEQ ? ";\n" : "&\n", out);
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

typedef struct {
    char *data;
    size_t len, cap;
    bool ok;
} text_buf;

static void text_add(text_buf *t, const char *s, size_t n)
{
    if (!t->ok)
        return;
    if (t->len + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap * 2 : TEXT_INIT;
        char *p;

        while (cap < t->len + n + 1)
            cap *= 2;
        p = realloc(t->data, cap);
        if (p == NULL) {
            t->ok = false;
            return;
        }
        t->data = p;
        t->cap = cap;
    }
    memcpy(t->data + t->len, s, n);
    t->len += n;
    t->data[t->len] = '\0';
}

static void text_str(text_buf *t, const char *s)
{
    text_add(t, s, strlen(s));
}

static void text_word(text_buf *t, const char *w)
{
    if (*w != '\0' && strspn(w, TEXT_SAFE_CHARS) == strlen(w)) {
        text_str(t, w);
        return;
    }
    text_str(t, "'");
    for (const char *p = w; *p != '\0'; p++) {
        if (*p == '\'')
            text_str(t, "'\\''");
        else
            text_add(t, p, 1);
    }
    text_str(t, "'");
}

static void text_redirs(text_buf *t, const redirection *r, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        text_str(t, " ");
        text_str(t, REDIR_SYM[r[i].op]);
        text_str(t, " ");
        text_word(t, r[i].file);
    }
}

static void text_list(text_buf *t, const ast_list *l);

static void text_command(text_buf *t, const command *c)
{
    if (c->type == CMD_SIMPLE) {
        const simple_command *s = &c->as.simple;

        for (size_t i = 0; i < s->argv_count; i++) {
            if (i > 0)
                text_str(t, " ");
            text_word(t, s->argv[i]);
        }
        text_redirs(t, s->redirs, s->redirs_count);
        return;
    }
    text_str(t, "( ");
    text_list(t, c->as.subshell.body);
    text_str(t, " )");
    text_redirs(t, c->as.subshell.redirs, c->as.subshell.redirs_count);
}

static void text_pipeline(text_buf *t, const pipeline *pl)
{
    for (size_t i = 0; i < pl->count; i++) {
        if (i > 0)
            text_str(t, " | ");
        text_command(t, &pl->commands[i]);
    }
}

static void text_and_or(text_buf *t, const and_or *ao)
{
    for (size_t i = 0; i < ao->count; i++) {
        text_pipeline(t, &ao->pipelines[i]);
        if (i + 1 < ao->count)
            text_str(t, ao->ops[i] == AND_IF_OP ? " && " : " || ");
    }
}

static void text_list(text_buf *t, const ast_list *l)
{
    for (size_t i = 0; i < l->count; i++) {
        text_and_or(t, &l->items[i]);
        if (i + 1 < l->count)
            text_str(t, l->seps[i] == SEP_BG ? " & " : "; ");
        else if (l->seps[i] == SEP_BG)
            text_str(t, " &");
    }
}

static char *text_finish(text_buf *t)
{
    if (!t->ok) {
        free(t->data);
        return NULL;
    }
    return t->data;
}

char *ast_pipeline_text(const pipeline *pl)
{
    text_buf t = { .ok = true };

    text_add(&t, "", 0);
    text_pipeline(&t, pl);
    return text_finish(&t);
}

char *ast_and_or_text(const and_or *ao)
{
    text_buf t = { .ok = true };

    text_add(&t, "", 0);
    text_and_or(&t, ao);
    return text_finish(&t);
}