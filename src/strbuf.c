/*
 * strbuf.c - растущая строка.
 */
#include "strbuf.h"

#include <stdlib.h>
#include <string.h>

#include "xalloc.h"

#define STRBUF_INITIAL_CAP 32 // стартовый размер буфера, байт 

void strbuf_init(strbuf *b)
{
    b->cap = STRBUF_INITIAL_CAP;
    b->len = 0;
    b->data = xmalloc(b->cap);
    b->data[0] = '\0';
}

void strbuf_free(strbuf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

void strbuf_clear(strbuf *b)
{
    b->len = 0;
    b->data[0] = '\0';
}

static void reserve(strbuf *b, size_t extra)
{
    if (b->len + extra + 1 <= b->cap)
        return;
    while (b->len + extra + 1 > b->cap)
        b->cap *= 2;
    b->data = xrealloc(b->data, b->cap);
}

void strbuf_push(strbuf *b, char c)
{
    reserve(b, 1);
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

void strbuf_append(strbuf *b, const char *s)
{
    size_t n = strlen(s);
    reserve(b, n);
    memcpy(b->data + b->len, s, n + 1);
    b->len += n;
}

void strbuf_insert(strbuf *b, size_t pos, char c)
{
    reserve(b, 1);
    memmove(b->data + pos + 1, b->data + pos, b->len - pos + 1);
    b->data[pos] = c;
    b->len++;
}

void strbuf_erase(strbuf *b, size_t pos)
{
    memmove(b->data + pos, b->data + pos + 1, b->len - pos);
    b->len--;
}

char *strbuf_take(strbuf *b)
{
    char *s = b->data;
    strbuf_init(b);
    return s;
}
