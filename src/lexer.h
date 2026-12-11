/*
    lexer.h - лексический анализ: строка ввода -> поток лексем (токенов)

    Лексер превращает строку ввода в массив токенов (слова, операторы и переводы строки).
    Модуль не делает системных вызовов и ничего не знает ни о парсере,
    ни об исполнителе
*/

#ifndef LEXER_H
#define LEXER_H

#include <stddef.h>
#include <stdio.h>

#include "word.h"

typedef enum {
    TOK_WORD,
    TOK_PIPE,       // |
    TOK_PIPE_ERR,   // |&
    TOK_AMP_DGREAT, // &>>
    TOK_AMP_GREAT,  // &>
    TOK_AMP,        // &
    TOK_SEMI,       // ;
    TOK_AND_IF,     // &&
    TOK_OR_IF,      // ||
    TOK_LPAREN,     // (
    TOK_RPAREN,     // )
    TOK_LESS,       // <
    TOK_GREAT,      // >
    TOK_LESSGREAT,  // <>
    TOK_DGREAT,     // >>
    TOK_NEWLINE,
    TOK_EOF
} token_type;

typedef struct {
    token_type type;
    word word;
} token;

typedef struct {
    token *items;
    size_t count; // сколько тоекенов в списке
    size_t cap;   // сколько токенов может вместить список
} token_list;

typedef enum {
    LEX_OK,
    LEX_INCOMPLETE, // строка закончилась внутри кавычек или после \ //
} lex_status;

lex_status lex(const char *input, token_list *out);

void token_list_free(token_list *list);

const char *token_spelling(token_type type);

void token_list_dump(const token_list *list, FILE *out);

#endif
