/*
    executor.c — выполнение дерева команд

    Обход дерева сверху вниз:

    exec_list - элементы по очереди; элемент с & уходит в фон
    run_and_or - конвейеры с учётом && и ||
    run_pipeline - одиночная встроенная команда выполняется прямо в интерпретаторе, всё остальное -
   как задание launch_job - fork на каждую команду конвейера, каналы между ними run_child - код
   дочернего процесса: каналы, перенаправления, затем exec, встроенная команда или подоболочка

    Фоновый элемент из нескольких конвейеров (a && b &) выполняется как подоболочка (a && b) & -
   одним процессом и одним заданием.
*/
#include "executor.h"
#include "redirect.h"
#include "jobs.h"
#include "builtins.h"
#include "xalloc.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define EXIT_REDIRECT_FAILED 1 // не удалось открыть файл перенаправления
#define EXIT_CANNOT_EXECUTE  126 // команда найдена, но не может быть выполнена
#define EXIT_NOT_FOUND       127 // команда не найдена

// Дескрипторы, которые дочерний процесс ставит на место stdin и stdout.
typedef struct {
    int in;
    int out;
    int unused;
} child_io;

static void close_fd(int fd)
{
    if (fd >= 0 && close(fd) < 0)
        fprintf(stderr, "mysh: close: %s\n", strerror(errno));
}

// argv для exec: указатели на тексты слов и NULL в конце.

static char **build_argv(const command *c)
{
    char **argv = xmalloc((c->word_count + 1) * sizeof *argv);

    for (size_t i = 0; i < c->word_count; i++)
        argv[i] = c->words[i].text;
    argv[c->word_count] = NULL;
    return argv;
}

static bool is_builtin_command(const command *c)
{
    return c->kind == CMD_SIMPLE && builtin_exists(c->words[0].text);
}

// дочерний процесс

[[noreturn]] static void child_fail(const char *what)
{
    fprintf(stderr, "mysh: %s: %s\n", what, strerror(errno));
    _exit(EXIT_CANNOT_EXECUTE);
}

// Завершает дочерний процесс, в котором выполнялся код интерпретатора (встроенная команда или
// подоболочка)
[[noreturn]] static void child_exit(int code, const shell_state *sh)
{
    if (sh->exit_requested)
        code = sh->exit_code;
    if (fflush(stdout) != 0 && code == 0)
        code = EXIT_FAILURE;
    _exit(code);
}

// exec не удался: сообщение и код 127 или 126
[[noreturn]] static void exec_failed(const char *name)
{
    int err = errno;
    struct stat st;

    if (err == ENOENT && strchr(name, '/') == NULL)
        fprintf(stderr, "mysh: %s: command not found\n", name);
    else if (err == EACCES && stat(name, &st) == 0 && S_ISDIR(st.st_mode))
        fprintf(stderr, "mysh: %s: Is a directory\n", name);
    else
        fprintf(stderr, "mysh: %s: %s\n", name, strerror(err));
    _exit(err == ENOENT ? EXIT_NOT_FOUND : EXIT_CANNOT_EXECUTE);
}

// Ставит from на место to и закрывает from
static void move_fd(int from, int to)
{
    if (from < 0 || from == to)
        return;
    if (dup2(from, to) < 0)
        child_fail("dup2");
    if (close(from) < 0)
        child_fail("close");
}

[[noreturn]] static void run_child(const command *c, child_io io, pid_t pgid, bool background,
                                   shell_state *sh)
{
    jobs_setup_child(pgid, !background, background && !sh->job_control);
    sh->job_control = false;
    sh->interactive = false;

    move_fd(io.in, STDIN_FILENO);
    move_fd(io.out, STDOUT_FILENO);
    if (io.unused >= 0 && close(io.unused) < 0)
        child_fail("close");

    if (!redirect_apply(c->redirs, c->redir_count))
        _exit(EXIT_REDIRECT_FAILED);
    if (c->pipe_stderr && dup2(STDOUT_FILENO, STDERR_FILENO) < 0)
        child_fail("dup2");

    if (c->kind == CMD_SUBSHELL)
        child_exit(exec_list(c->body, sh), sh);

    assert(c->word_count > 0);
    char **argv = build_argv(c);
    const char *name = argv[0];
    if (builtin_exists(name)) {
        int code = builtin_run(argv, sh);
        free(argv);
        child_exit(code, sh);
    }
    execvp(name, argv);
    free(argv);
    exec_failed(name);
}

// задания

static int open_dev_null(void)
{
    int fd;
    do
        fd = open("/dev/null", O_RDONLY);
    while (fd < 0 && errno == EINTR);
    if (fd < 0)
        fprintf(stderr, "mysh: /dev/null: %s\n", strerror(errno));
    return fd;
}
// Запускает конвейер как задание: по процессу на команду, между соседними командами - канал, text -
// текст для таблицы заданий.
static int launch_job(const pipeline *pl, char *text, bool background, shell_state *sh)
{
    job *j = job_create(text);
    int prev_read = -1; // читающий конец канала от предыдущей команды

    if (background && !sh->job_control)
        prev_read = open_dev_null();

    fflush(NULL);

    for (size_t i = 0; i < pl->count; i++) {
        int pipe_fds[2] = {-1, -1};
        bool last = i + 1 == pl->count;

        if (!last && pipe(pipe_fds) < 0) {
            fprintf(stderr, "mysh: pipe: %s\n", strerror(errno));
            close_fd(prev_read);
            job_abort(j);
            return EXIT_FAILURE;
        }

        pid_t pid = fork();
        if (pid < 0) {
            fprintf(stderr, "mysh: fork: %s\n", strerror(errno));
            close_fd(prev_read);
            close_fd(pipe_fds[0]);
            close_fd(pipe_fds[1]);
            job_abort(j);
            return EXIT_FAILURE;
        }
        if (pid == 0) {
            child_io io = {.in = prev_read, .out = pipe_fds[1], .unused = pipe_fds[0]};
            run_child(&pl->commands[i], io, job_pgid(j), background, sh);
        }

        job_add_process(j, pid);
        close_fd(prev_read);
        close_fd(pipe_fds[1]);
        prev_read = pipe_fds[0];
    }

    if (background) {
        job_run_background(j);
        return 0;
    }
    return job_run_foreground(j);
}

// Встроенная команда без конвейера: выполняется в самом интерпретаторе, поэтому её перенаправления
// временные - дескрипторы потом возвращаются.
static int run_builtin_here(const command *c, shell_state *sh)
{
    char **argv = build_argv(c);
    int code = EXIT_REDIRECT_FAILED;

    if (strcmp(argv[0], "exec") == 0) {
        if (redirect_apply(c->redirs, c->redir_count))
            code = builtin_run(argv, sh);
    } else {
        saved_fds saved;
        if (redirect_save(&saved)) {
            if (redirect_apply(c->redirs, c->redir_count))
                code = builtin_run(argv, sh);
            redirect_restore(&saved);
        }
    }
    free(argv);
    return code;
}

// обход дерева

static int run_pipeline(const pipeline *pl, shell_state *sh)
{
    if (pl->count == 1 && is_builtin_command(&pl->commands[0]))
        return run_builtin_here(&pl->commands[0], sh);
    return launch_job(pl, ast_pipeline_text(pl), false, sh);
}

static int run_and_or(const and_or *ao, shell_state *sh)
{
    int code = run_pipeline(&ao->pipelines[0], sh);
    sh->last_status = code;

    for (size_t i = 1; i < ao->count && !sh->exit_requested; i++) {
        bool need_success = ao->ops[i - 1] == OP_AND;

        if ((code == 0) == need_success) {
            code = run_pipeline(&ao->pipelines[i], sh);
            sh->last_status = code;
        }
    }
    return code;
}

static int run_background(const and_or *ao, shell_state *sh)
{
    if (ao->count == 1)
        return launch_job(&ao->pipelines[0], ast_pipeline_text(&ao->pipelines[0]), true, sh);

    // a && b & выполняется как (a && b) &
    list_item item = {.body = *ao};
    ast_list body = {.items = &item, .count = 1};
    command subshell = {.kind = CMD_SUBSHELL, .body = &body};
    pipeline pl = {.commands = &subshell, .count = 1};
    return launch_job(&pl, ast_and_or_text(ao), true, sh);
}

int exec_list(const ast_list *list, shell_state *sh)
{
    int code = 0;

    for (size_t i = 0; i < list->count && !sh->exit_requested; i++) {
        const list_item *item = &list->items[i];

        code = item->background ? run_background(&item->body, sh) : run_and_or(&item->body, sh);
        sh->last_status = code;
    }
    return code;
}