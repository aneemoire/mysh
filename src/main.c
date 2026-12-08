/*
    main.c - точка входа: разбор аргументов командной строки.

    mysh - интерактивный режим (или команды из stdin)
    mysh -c 'строка' - выполнить одну строку
    mysh < файл - выполнить команды из файла

    Отладочные режимы (вместо выполнения печатают результат и завершаются):
    mysh --dump-tokens [-c 'строка'] - токены
    mysh --dump-ast [-c 'строка'] - дерево команд
*/
#include <stdio.h>
#include <string.h>

#include "shell.h"

#define EXIT_USAGE 2

int main(int argc, char **argv)
{
    run_mode mode = RUN_EXECUTE;
    int arg = 1;
 
    if (arg < argc && strcmp(argv[arg], "--dump-tokens") == 0) {
        mode = RUN_DUMP_TOKENS;
        arg++;
    } else if (arg < argc && strcmp(argv[arg], "--dump-ast") == 0) {
        mode = RUN_DUMP_AST;
        arg++;
    }

    if (arg == argc)
        return shell_run_stdin(mode);
    if (arg + 2 == argc && strcmp(argv[arg], "-c") == 0)
        return shell_run_string(argv[arg + 1], mode);
 
    fprintf(stderr, "usage: mysh [-c 'command'] | mysh --dump-tokens|--dump-ast [-c 'command']\n");
    return EXIT_USAGE;
}