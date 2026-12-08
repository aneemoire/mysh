/*
    jobs.h - таблица заданий, сигналы и управление терминалом.

    Задание - один конвейер, одна команда или одна подоболочка; состоит из
    одного или нескольких процессов. Модуль хранит таблицу заданий, собирает
    статусы процессов через waitpid, ждёт задания переднего плана, передаёт им
    терминал и печатает состояния заданий.
*/
#ifndef JOBS_H
#define JOBS_H

#include <stdbool.h>
#include <sys/types.h>

typedef struct job job;

typedef enum {
    JOB_RUNNING,
    JOB_STOPPED,
    JOB_DONE
} job_state;

// запуск интерпретатора и дочерних процессов 
bool jobs_init(bool interactive);

void jobs_setup_child(pid_t pgid, bool foreground, bool ignore_interrupts);

void jobs_reset_signals(void);

// жизнь задания

job *job_create(char *text);

// Добавляет запущенный процесс; первый процесс задаёт группу задания
void job_add_process(job *j, pid_t pid);

pid_t job_pgid(const job *j);

// Убивает задание после неудачного запуска и удаляет его.
void job_abort(job *j);

// Ждёт завершения или остановки задания на переднем плане и возвращает код возврата. Завершённое задание удаляется. 
int job_run_foreground(job *j);

// Оставляет задание работать в фоне.
void job_run_background(job *j);

// таблица заданий

// Собирает статусы завершившихся и остановившихся процессов, не блокируясь. 
void jobs_update(void);

// Печатает (перед приглашением) завершившиеся и новые остановленные фоновые задания; завершившиеся удаляет.
void jobs_notify(void);

// Вывод встроенной команды jobs.
void jobs_print(void);

bool jobs_have_stopped(void);

void jobs_hangup_all(void);

job *jobs_find(const char *spec);

// Задание, в котором есть процесс pid.
job *jobs_find_pid(pid_t pid);

int job_number(const job *j);
const char *job_text(const job *j);
job_state job_get_state(const job *j);

// действия встроенных команд

// fg и bg: продолжить остановленное задание на переднем плане или в фоне. 
int job_continue(job *j, bool foreground);

// kill: послать сигнал всем процессам задания, -1 и errno при ошибке.
int job_signal(job *j, int sig);

// wait: дождаться задания и вернуть его код возврата
int job_wait(job *j);

// wait без аргументов: дождаться всех фоновых заданий.
void jobs_wait_all(void);

// disown: убрать задание из таблицы, не трогая процессы.
void job_disown(job *j);

#endif