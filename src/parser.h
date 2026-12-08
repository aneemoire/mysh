/*
    parser.h - синтаксический анализ: поток лексем -> дерево команд (AST).
    Вторая фаза интерпретатора. Разбор ведётся рекурсивным спуском по грамматике из ТЗ; 
    результат - явная структура данных (ast.h), никакие действия по ходу разбора не выполняются. 
    Модуль не делает системных вызовов.
*/
#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>

#include "ast.h"
#include "lexer.h"


typedef enum {
    PARSE_OK,
    PARSE_ERROR,
    PARSE_INCOMPLETE // строка закончилась внутри кавычек или после \ //
} parse_status;

parse_status parse(const token_list *tokens, ast_list *out, char *error, size_t error_size);

#endif