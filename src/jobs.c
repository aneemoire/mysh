/*
    jobs.c - управление заданиями и их таблица.

    Модель: у задания есть список процессов;
    состояние задания выводится из состояний процессов (Done - все завершены, Stopped - все живые
   остановлены, иначе Running). Статусы собираются вызовом waitpid(-1, ...) с флагами WUNTRACED |
   WCONTINUED: так один вызов видит и завершение, и остановку, и продолжение любого процесса, в том
   числе фонового.
*/
#include "jobs.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "xalloc.h"

#define TTY_FD                  STDIN_FILENO // дескриптор терминала, с которым работает интерпретатор
#define EXIT_SIGNAL_BASE        128
#define EXIT_CHILD_SETUP_FAILED 126
#define STATE_COLUMN_WIDTH      24
#define STATE_TEXT_SIZE         64

typedef struct {
    pid_t pid;
    bool done;
    bool stopped;
    int status;
} process;

struct job {
    int number; // уникальный номер задания, который видит пользователь
    pid_t pgid;
    process *procs;
    char *text;
    size_t proc_count;
    bool in_background; // true, если задание запущено в фоне
    bool notified; // true, если пользователь видел сообщение о завершении или остановке
    unsigned long touched;
    job *next;
};

// глобальное состояние

static job *job_list;
static unsigned long touch_counter;
static bool job_control;
static pid_t shell_pgid;

// Сигналы, которые интерактивный интерпретатор не должен получать сам.
static const int IGNORED_SIGNALS[] = {SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU};
// Сигналы, которым дочерний процесс возвращает обработку по умолчанию.
static const int CHILD_SIGNALS[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU};

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

// сигналы

// Пустой обработчик: Ctrl-C не завершает интерпретатор, но и не игнорируется
static void on_sigint(int sig)
{
    (void)sig;
}

static void set_signal(int sig, void (*handler)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(sig, &sa, NULL) < 0)
        fprintf(stderr, "mysh: sigaction: %s\n", strerror(errno));
}

void jobs_reset_signals(void)
{
    for (size_t i = 0; i < COUNT_OF(CHILD_SIGNALS); i++)
        set_signal(CHILD_SIGNALS[i], SIG_DFL);
}

// инициализация

bool jobs_init(bool interactive)
{
    pid_t fg;

    shell_pgid = getpgrp();
    job_control = false;
    if (!interactive)
        return false;

    while ((fg = tcgetpgrp(TTY_FD)) != -1 && fg != getpgrp())
        kill(-getpgrp(), SIGTTIN);

    for (size_t i = 0; i < COUNT_OF(IGNORED_SIGNALS); i++)
        set_signal(IGNORED_SIGNALS[i], SIG_IGN);
    set_signal(SIGINT, on_sigint);

    if (setpgid(0, 0) < 0 && errno != EPERM) {
        fprintf(stderr, "mysh: setpgid: %s\n", strerror(errno));
        return false;
    }
    shell_pgid = getpgrp();
    if (tcsetpgrp(TTY_FD, shell_pgid) < 0) {
        fprintf(stderr, "mysh: tcsetpgrp: %s\n", strerror(errno));
        return false;
    }
    job_control = true;
    return true;
}

static void job_free(job *j)
{
    free(j->procs);
    free(j->text);
    free(j);
}

void jobs_setup_child(pid_t pgid, bool foreground, bool ignore_interrupts)
{
    if (job_control) {
        if (setpgid(0, pgid) < 0) {
            fprintf(stderr, "mysh: setpgid: %s\n", strerror(errno));
            _exit(EXIT_CHILD_SETUP_FAILED);
        }
        if (foreground && tcsetpgrp(TTY_FD, getpgrp()) < 0) {
            fprintf(stderr, "mysh: tcsetpgrp: %s\n", strerror(errno));
            _exit(EXIT_CHILD_SETUP_FAILED);
        }
    }
    jobs_reset_signals();
    if (ignore_interrupts) {
        set_signal(SIGINT, SIG_IGN);
        set_signal(SIGQUIT, SIG_IGN);
    }

    while (job_list != NULL) {
        job *next = job_list->next;
        job_free(job_list);
        job_list = next;
    }
    job_control = false;
}

// состояние заданий

job_state job_get_state(const job *j)
{
    size_t alive = 0, stopped = 0;

    for (size_t i = 0; i < j->proc_count; i++) {
        if (!j->procs[i].done) {
            alive++;
            if (j->procs[i].stopped)
                stopped++;
        }
    }
    if (alive == 0)
        return JOB_DONE;
    return stopped == alive ? JOB_STOPPED : JOB_RUNNING;
}

// Код возврата по статусу waitpid.
static int status_to_code(int status)
{
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return EXIT_SIGNAL_BASE + WTERMSIG(status);
    if (WIFSTOPPED(status))
        return EXIT_SIGNAL_BASE + WSTOPSIG(status);
    return EXIT_FAILURE;
}

// Код возврата задания - код последнего процесса конвейера.
static int job_exit_code(const job *j)
{
    if (j->proc_count == 0)
        return EXIT_FAILURE;
    return status_to_code(j->procs[j->proc_count - 1].status);
}

// Код возврата остановленного задания: 128 + номер сигнала остановки.
static int stopped_code(const job *j)
{
    for (size_t i = 0; i < j->proc_count; i++)
        if (j->procs[i].stopped)
            return status_to_code(j->procs[i].status);
    return EXIT_SIGNAL_BASE + SIGTSTP;
}

// таблица

job *job_create(char *text)
{
    job *j = xcalloc(1, sizeof *j);
    job **link = &job_list;
    int number = 1;

    // Ищем наименьший свободный номер: номера завершённых переиспользуются.
    while (*link != NULL && (*link)->number == number) {
        link = &(*link)->next;
        number++;
    }
    j->number = number;
    j->text = text;
    j->next = *link;
    *link = j;
    return j;
}

static void job_remove(job *j)
{
    job **link = &job_list;

    while (*link != j)
        link = &(*link)->next;
    *link = j->next;
    job_free(j);
}

void job_add_process(job *j, pid_t pid)
{
    j->procs = xrealloc(j->procs, (j->proc_count + 1) * sizeof *j->procs);
    j->procs[j->proc_count++] = (process){.pid = pid};

    if (job_control) {
        if (j->pgid == 0)
            j->pgid = pid;
        if (setpgid(pid, j->pgid) < 0 && errno != EACCES && errno != ESRCH)
            fprintf(stderr, "mysh: setpgid: %s\n", strerror(errno));
    }
}

pid_t job_pgid(const job *j)
{
    return j->pgid;
}

int job_number(const job *j)
{
    return j->number;
}

const char *job_text(const job *j)
{
    return j->text;
}

static void touch(job *j)
{
    j->touched = ++touch_counter;
}

static job *latest_background(const job *exclude)
{
    job *best = NULL;

    for (job *j = job_list; j != NULL; j = j->next)
        if (j->in_background && j != exclude && (best == NULL || j->touched > best->touched))
            best = j;
    return best;
}

static job *current_job(void)
{
    return latest_background(NULL);
}

static job *previous_job(void)
{
    job *current = current_job();
    return current == NULL ? NULL : latest_background(current);
}

job *jobs_find(const char *spec)
{
    if (spec == NULL || strcmp(spec, "%") == 0 || strcmp(spec, "%%") == 0 ||
        strcmp(spec, "%+") == 0)
        return current_job();
    if (strcmp(spec, "%-") == 0)
        return previous_job();
    if (spec[0] != '%')
        return NULL;

    char *end;
    long number = strtol(spec + 1, &end, 10);
    if (end == spec + 1 || *end != '\0')
        return NULL;
    for (job *j = job_list; j != NULL; j = j->next)
        if (j->in_background && j->number == number)
            return j;
    return NULL;
}

job *jobs_find_pid(pid_t pid)
{
    for (job *j = job_list; j != NULL; j = j->next)
        for (size_t i = 0; i < j->proc_count; i++)
            if (j->in_background && j->procs[i].pid == pid)
                return j;
    return NULL;
}
// сбор статусов

static void record_status(pid_t pid, int status)
{
    for (job *j = job_list; j != NULL; j = j->next) {
        for (size_t i = 0; i < j->proc_count; i++) {
            process *p = &j->procs[i];

            if (p->pid != pid)
                continue;
            if (WIFSTOPPED(status)) {
                p->stopped = true;
                p->status = status;
            } else if (WIFCONTINUED(status)) {
                p->stopped = false;
            } else {
                p->done = true;
                p->stopped = false;
                p->status = status;
            }
            return;
        }
    }
}

// Один вызов waitpid(-1). Возвращает true, если статус получен.
static bool collect_one(bool block)
{
    int flags = WUNTRACED | WCONTINUED | (block ? 0 : WNOHANG);
    int status;
    pid_t pid;

    do
        pid = waitpid(-1, &status, flags);
    while (pid < 0 && errno == EINTR);

    if (pid > 0) {
        record_status(pid, status);
        return true;
    }
    if (pid < 0 && errno != ECHILD)
        fprintf(stderr, "mysh: waitpid: %s\n", strerror(errno));
    return false;
}

void jobs_update(void)
{
    while (collect_one(false))
        ;
}

// Ждёт, пока задание не перестанет быть Running.
static void wait_while_running(job *j)
{
    while (job_get_state(j) == JOB_RUNNING) {
        if (!collect_one(true)) {
            // Ждать больше некого: считаем процессы завершёнными.
            for (size_t i = 0; i < j->proc_count; i++)
                j->procs[i].done = true;
        }
    }
}

// вывод

static void describe_state(const job *j, char *buf, size_t size)
{
    int last = j->proc_count > 0 ? j->procs[j->proc_count - 1].status : 0;

    switch (job_get_state(j)) {
    case JOB_RUNNING:
        snprintf(buf, size, "Running");
        break;
    case JOB_STOPPED:
        snprintf(buf, size, "Stopped");
        break;
    case JOB_DONE:
        if (WIFSIGNALED(last))
            snprintf(buf, size, "%s", strsignal(WTERMSIG(last)));
        else if (WEXITSTATUS(last) != 0)
            snprintf(buf, size, "Exit %d", WEXITSTATUS(last));
        else
            snprintf(buf, size, "Done");
        break;
    }
}

static char job_marker(const job *j)
{
    if (j == current_job())
        return '+';
    if (j == previous_job())
        return '-';
    return ' ';
}

static void print_job_line(FILE *out, const job *j)
{
    char state[STATE_TEXT_SIZE];

    describe_state(j, state, sizeof state);
    fprintf(out, "[%d]%c  %-*s%s%s\n", j->number, job_marker(j), STATE_COLUMN_WIDTH, state, j->text,
            job_get_state(j) == JOB_RUNNING ? " &" : "");
}

void jobs_print(void)
{
    jobs_update();
    for (job *j = job_list, *next; j != NULL; j = next) {
        next = j->next;
        if (!j->in_background)
            continue;
        print_job_line(stdout, j);
        if (job_get_state(j) == JOB_DONE && job_control)
            job_remove(j);
        else
            j->notified = true;
    }
}

void jobs_notify(void)
{
    jobs_update();
    for (job *j = job_list, *next; j != NULL; j = next) {
        next = j->next;
        if (!j->in_background)
            continue;
        job_state state = job_get_state(j);
        if (state == JOB_DONE) {
            print_job_line(stderr, j);
            job_remove(j);
        } else if (state == JOB_STOPPED && !j->notified) {
            print_job_line(stderr, j);
            j->notified = true;
        }
    }
}

bool jobs_have_stopped(void)
{
    for (job *j = job_list; j != NULL; j = j->next)
        if (j->in_background && job_get_state(j) == JOB_STOPPED)
            return true;
    return false;
}

// передний план и фон

static void give_terminal(pid_t pgid)
{
    if (tcsetpgrp(TTY_FD, pgid) < 0)
        fprintf(stderr, "mysh: tcsetpgrp: %s\n", strerror(errno));
}

int job_run_foreground(job *j)
{
    bool use_tty = job_control && j->pgid > 0;

    j->in_background = false;
    if (use_tty)
        give_terminal(j->pgid);
    wait_while_running(j);
    if (use_tty)
        give_terminal(shell_pgid);

    if (job_get_state(j) == JOB_STOPPED) {
        // Ctrl-Z: задание уходит в таблицу как остановленное.
        j->in_background = true;
        j->notified = true;
        touch(j);
        if (job_control) {
            fputc('\n', stderr);
            print_job_line(stderr, j);
        }
        return stopped_code(j);
    }

    int code = job_exit_code(j);
    if (job_control && code == EXIT_SIGNAL_BASE + SIGINT)
        fputc('\n', stderr);
    job_remove(j);
    return code;
}

void job_run_background(job *j)
{
    j->in_background = true;
    touch(j);
    if (job_control && j->proc_count > 0)
        fprintf(stderr, "[%d] %d\n", j->number, (int)j->procs[j->proc_count - 1].pid);
}

void job_abort(job *j)
{
    for (size_t i = 0; i < j->proc_count; i++)
        if (kill(j->procs[i].pid, SIGKILL) < 0 && errno != ESRCH)
            fprintf(stderr, "mysh: kill: %s\n", strerror(errno));
    wait_while_running(j);
    job_remove(j);
}

// встроенные команды

int job_signal(job *j, int sig)
{
    if (j->pgid > 0)
        return kill(-j->pgid, sig);

    int result = 0;
    for (size_t i = 0; i < j->proc_count; i++)
        if (!j->procs[i].done && kill(j->procs[i].pid, sig) < 0)
            result = -1;
    return result;
}

int job_continue(job *j, bool foreground)
{
    for (size_t i = 0; i < j->proc_count; i++)
        j->procs[i].stopped = false;
    j->notified = false;
    if (job_signal(j, SIGCONT) < 0 && errno != ESRCH)
        fprintf(stderr, "mysh: kill: %s\n", strerror(errno));

    if (foreground)
        return job_run_foreground(j);
    touch(j);
    printf("[%d]%c %s &\n", j->number, job_marker(j), j->text);
    return 0;
}

int job_wait(job *j)
{
    wait_while_running(j);
    if (job_get_state(j) == JOB_STOPPED)
        return stopped_code(j);

    int code = job_exit_code(j);
    job_remove(j);
    return code;
}

void jobs_wait_all(void)
{
    for (job *j = job_list, *next; j != NULL; j = next) {
        next = j->next;
        if (j->in_background && job_get_state(j) != JOB_STOPPED)
            job_wait(j);
    }
}

void job_disown(job *j)
{
    job_remove(j);
}

void jobs_hangup_all(void)
{
    for (job *j = job_list; j != NULL; j = j->next) {
        if (!j->in_background)
            continue;
        bool stopped = job_get_state(j) == JOB_STOPPED;
        job_signal(j, SIGHUP);
        if (stopped)
            job_signal(j, SIGCONT);
    }
}
