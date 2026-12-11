/*
    shell.h - главный цикл интерпретатора.

    Связывает фазы: строка -> лексер -> парсер -> исполнитель,
    читает команды из разных источников (аргумент -c или стандартный ввод), склеивает строки
   незаконченной команды и решает, что делать при ошибках в интерактивном и неинтерактивном режимах.
*/
#ifndef SHELL_H
#define SHELL_H

typedef enum {
    RUN_EXECUTE,     // выполнять команды
    RUN_DUMP_TOKENS, // только печатать токены (--dump-tokens)
    RUN_DUMP_AST     // только печатать дерево команд (--dump-ast)
} run_mode;

// mysh -c 'текст'
int shell_run_string(const char *text, run_mode mode);

// mysh (интерактивно) и mysh < файл
int shell_run_stdin(run_mode mode);

#endif