/*
    word.c - копирование и освобождение слов.
*/
#include "word.h"

#include <stdlib.h>
#include <string.h>

#include "xalloc.h"

word word_copy(const word *w)
{
    size_t len = strlen(w->text);
    word copy = {.text = xstrdup(w->text), .quoting = xmalloc(len + 1)};

    memcpy(copy.quoting, w->quoting, len + 1);
    return copy;
}

void word_free(word *w)
{
    free(w->text);
    free(w->quoting);
    w->text = NULL;
    w->quoting = NULL;
}
