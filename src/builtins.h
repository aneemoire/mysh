/*
    builtins.h - встроенные команды: cd, pwd, echo, help, exit, exec, umask, jobs, fg, bg, kill,
   wait, disown.

    Встроенная команда выполняется самим интерпретатором, без запуска программы.
    Стоящая отдельно - прямо в его процессе (поэтому cd и exit меняют его состояние);
    в конвейере, подоболочке или в фоне - в дочернем процессе.
*/
#ifndef BUILTINS_H
#define BUILTINS_H

#include <stdbool.h>

#include "executor.h"

bool builtin_exists(const char *name);

// Выполняет встроенную команду argv[0]; argv завершается NULL.
int builtin_run(char **argv, shell_state *sh);

#endif
