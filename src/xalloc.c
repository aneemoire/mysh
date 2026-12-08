/*
    xalloc.c - обёртки над malloc, которые завершают процесс при нехватке памяти.
*/
#include "xalloc.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char OOM_MESSAGE[] = "mysh: out of memory\n";

[[noreturn]] static void out_of_memory(void)
{
    ssize_t ignored = write(STDERR_FILENO, OOM_MESSAGE, sizeof OOM_MESSAGE - 1);
    (void)ignored;
    abort();
}

void *xmalloc(size_t size)
{
    void *p = malloc(size);
    if (p == NULL)
        out_of_memory();
    return p;
}

void *xcalloc(size_t count, size_t size)
{
    void *p = calloc(count, size);
    if (p == NULL)
        out_of_memory();
    return p;
}

void *xrealloc(void *ptr, size_t size)
{
    void *p = realloc(ptr, size);
    if (p == NULL)
        out_of_memory();
    return p;
}

char *xstrdup(const char *s)
{
    size_t size = strlen(s) + 1;
    char *copy = xmalloc(size);
    memcpy(copy, s, size);
    return copy;
}
