/*
    executor.h - выполнение дерева команд.

    Третья фаза интерпретатора: на входе дерево от парсера, на выходе код возврата.
    Здесь появляются системные вызовы fork, exec, pipe, dup2;
    ожидание процессов и таблица фоновых заданий.

*/
#ifndef EXECUTOR_H
#define EXECUTOR_H

#include <stdbool.h>

#include "ast.h"

// Состояние интерпретатора, которое нужно исполнителю и встроенным командам
typedef struct {
    bool interactive;    // ввод с терминала
    bool job_control;    // поддержка фоновых заданий
    int last_status;     // код возврата последней команды
    bool exit_requested; // интерпретатор должен завершиться
    int exit_code;       // код возврата интерпретатора
    bool exit_warned; // предупреждение о выходе при остановленных заданиях уже выдано
} shell_state;

int exec_list(const ast_list *list, shell_state *sh);

#endif