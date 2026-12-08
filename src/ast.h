/*
    ast.h — дерево команд (AST): типы узлов, освобождение, печать.
    Дерево строит парсер, выполняет исполнитель. 
    Уровни дерева повторяют грамматику:

    ast_list - элементы через ; & или перевод строки
    and_or - конвейеры через && и ||
    pipeline - команды через | и |&
    command - простая команда или подоболочка ( список )

    Каждый узел владеет своими массивами и строками; всё дерево
    освобождается одним вызовом ast_list_free.
*/
#ifndef AST_H
#define AST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "word.h"

typedef enum { 
    REDIR_IN, // <
    REDIR_OUT, // >
    REDIR_APPEND, // >>
    REDIR_READWRITE, // <>
    REDIR_ALL, // &>
    REDIR_ALL_APPEND // &>>
} redir_kind;
 
typedef struct {
    redir_kind kind;
    word file;
} redirection;

typedef struct ast_list ast_list;

typedef enum { 
    CMD_SIMPLE, 
    CMD_SUBSHELL 
} command_kind;
 
typedef struct {
    command_kind kind;

    word *words;
    size_t word_count;

    ast_list *body;

    redirection *redirs;
    size_t redir_count;

    bool pipe_stderr;
} command;

typedef struct {
    command *commands;
    size_t count;
} pipeline;
 
typedef enum { 
    OP_AND, 
    OP_OR 
} and_or_op;
 
typedef struct {
    pipeline *pipelines;
    and_or_op *ops; 
    size_t count;  
} and_or;

typedef struct {
    and_or body;
    bool background;
} list_item;

struct ast_list {
    list_item *items; 
    size_t count;
};

void ast_list_free(ast_list *list);

void ast_list_dump(const ast_list *list, FILE *out);

char *ast_pipeline_text(const pipeline *pl);
char *ast_and_or_text(const and_or *ao);

#endif