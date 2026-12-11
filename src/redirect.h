/*
    redirect.h - перенаправления ввода-вывода (< > >> <> &> &>>).

    Модуль превращает список redirection из дерева команд в вызовы open и dup2.
    Вызывается в дочернем процессе после fork и до exec.
    Для встроенной команды, выполняемой в самом интерпретаторе, исходные stdin, stdout и stderr
   сначала сохраняются, а потом восстанавливаются.
*/
#ifndef REDIRECT_H
#define REDIRECT_H

#include <stdbool.h>
#include <stddef.h>

#include "ast.h"

bool redirect_apply(const redirection *redirs, size_t count);

typedef struct {
    int fds[3];
} saved_fds;

bool redirect_save(saved_fds *saved);
void redirect_restore(saved_fds *saved);

#endif