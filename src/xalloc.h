/*
    xalloc.h - выделение памяти без проверок у вызывающего.

    Если памяти не хватило, функции печатают одну строку в stderr и сразу завершают процесс через
   abort(). Поэтому результат никогда не равен NULL, и остальной код не проверяет его и не
   протаскивает ошибку "нет памяти" наверх.
*/
#ifndef XALLOC_H
#define XALLOC_H

#include <stddef.h>

void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);

#endif
