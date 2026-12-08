/*
    builtins.c - встроенные команды

    Каждая команда - функция bi_<имя>(argc, argv, sh), возвращающая код возврата. 
    Таблица BUILTINS связывает имя с функцией и строкой справки.
*/
#include "builtins.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "jobs.h"

#define EXIT_USAGE 2   // неверные аргументы
#define EXIT_CANNOT_EXECUTE 126
#define EXIT_NOT_FOUND 127 // exec: нет программы; wait: нет задания
#define EXIT_CODE_RANGE 256 // код выхода приводится к 0..255
#define CWD_INITIAL_SIZE 256
#define UMASK_MAX 0777
#define MAX_SIGNAL 64

typedef int (*builtin_fn)(int argc, char **argv, shell_state *sh);

typedef struct {
    const char *name;
    builtin_fn fn;
    const char *usage;
    const char *help;
} builtin;

static int bi_cd(int argc, char **argv, shell_state *sh);
static int bi_pwd(int argc, char **argv, shell_state *sh);
static int bi_echo(int argc, char **argv, shell_state *sh);
static int bi_help(int argc, char **argv, shell_state *sh);
static int bi_exit(int argc, char **argv, shell_state *sh);
static int bi_exec(int argc, char **argv, shell_state *sh);
static int bi_umask(int argc, char **argv, shell_state *sh);
static int bi_jobs(int argc, char **argv, shell_state *sh);
static int bi_fg(int argc, char **argv, shell_state *sh);
static int bi_bg(int argc, char **argv, shell_state *sh);
static int bi_kill(int argc, char **argv, shell_state *sh);
static int bi_wait(int argc, char **argv, shell_state *sh);
static int bi_disown(int argc, char **argv, shell_state *sh);

static const builtin BUILTINS[] = {
    { "cd", bi_cd, "cd [каталог]", "сменить текущий каталог (без аргумента - $HOME)" },
    { "pwd", bi_pwd, "pwd", "вывести текущий каталог" },
    { "echo", bi_echo, "echo [-n] [аргументы]", "вывести аргументы (-n: без перевода строки)" },
    { "help", bi_help, "help", "эта справка" },
    { "exit", bi_exit, "exit [код]", "завершить интерпретатор" },
    { "jobs", bi_jobs, "jobs", "список заданий" },
    { "fg", bi_fg, "fg [%n]", "перевести задание на передний план" },
    { "bg", bi_bg, "bg [%n]", "продолжить остановленное задание в фоне" },
    { "kill", bi_kill, "kill [-s СИГНАЛ | -СИГНАЛ] цель ...", "послать сигнал процессу или заданию" },
    { "wait", bi_wait, "wait [pid|%n]", "дождаться завершения заданий" },
    { "exec", bi_exec, "exec [команда [аргументы...]]", "заменить интерпретатор программой" },
    { "umask", bi_umask, "umask [маска]", "вывести или установить маску прав" },
    { "disown", bi_disown, "disown [%n]", "удалить задание из списка заданий" }
};
#define BUILTINS_COUNT (sizeof BUILTINS / sizeof BUILTINS[0])

static const builtin *find_builtin(const char *name)
{
    for (size_t i = 0; i < BUILTINS_COUNT; i++)
        if (strcmp(BUILTINS[i].name, name) == 0)
            return &BUILTINS[i];
    return NULL;
}

bool builtin_exists(const char *name)
{
    return find_builtin(name) != NULL;
}

int builtin_run(char **argv, shell_state *sh)
{
    const builtin *b = find_builtin(argv[0]);
    int argc = 0;

    while (argv[argc] != NULL)
        argc++;
    int code = b->fn(argc, argv, sh);

    if (fflush(stdout) != 0) {
        fprintf(stderr, "mysh: %s: write error: %s\n", argv[0], strerror(errno));
        clearerr(stdout);
        if (code == 0)
            code = EXIT_FAILURE;
    }
    return code;
}

// cd, pwd

static char *current_dir(void)
{
    for (size_t size = CWD_INITIAL_SIZE;; size *= 2) {
        char *buf = malloc(size);

        if (buf == NULL)
            return NULL;
        if (getcwd(buf, size) != NULL)
            return buf;
        free(buf);
        if (errno != ERANGE)
            return NULL;
    }
}

static void set_env(const char *name, const char *value)
{
    if (value != NULL && setenv(name, value, 1) < 0)
        fprintf(stderr, "mysh: cd: setenv: %s\n", strerror(errno));
}

static int bi_cd(int argc, char **argv, shell_state *sh)
{
    (void)sh;
    if (argc > 2) {
        fprintf(stderr, "mysh: cd: too many arguments\n");
        return EXIT_FAILURE;
    }
    
    const char *dir = argc == 2 ? argv[1] : getenv("HOME");
    if (dir == NULL) {
        fprintf(stderr, "mysh: cd: HOME not set\n");
        return EXIT_FAILURE;
    }

    char *old = current_dir();
    if (chdir(dir) < 0) {
        fprintf(stderr, "mysh: cd: %s: %s\n", dir, strerror(errno));
        free(old);
        return EXIT_FAILURE;
    }
    char *now = current_dir();
    set_env("OLDPWD", old);
    set_env("PWD", now);
    free(old);
    free(now);
    return 0;
}

static int bi_pwd(int argc, char **argv, shell_state *sh)
{
    (void)sh;
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0') {
        fprintf(stderr, "mysh: pwd: %s: invalid option\n", argv[1]);
        return EXIT_USAGE;
    }
    char *dir = current_dir();
    if (dir == NULL) {
        fprintf(stderr, "mysh: pwd: %s\n", strerror(errno));
        return EXIT_FAILURE;
    }
    puts(dir);
    free(dir);
    return 0;
}

// echo, help
static bool is_n_option(const char *arg)
{
    if (arg[0] != '-' || arg[1] != 'n')
        return false;
    for (const char *p = arg + 1; *p != '\0'; p++)
        if (*p != 'n')
            return false;
    return true;
}

static int bi_echo(int argc, char **argv, shell_state *sh)
{
    bool newline = true;
    int i = 1;

    (void)sh;
    while (i < argc && is_n_option(argv[i])) {
        newline = false;
        i++;
    }
    for (int first = i; i < argc; i++) {
        if (i > first)
            putchar(' ');
        fputs(argv[i], stdout);
    }
    if (newline)
        putchar('\n');
    return 0;
}

static int bi_help(int argc, char **argv, shell_state *sh)
{
    (void)argc;
    (void)argv;
    (void)sh;
    puts("mysh: встроенные команды");
    for (size_t i = 0; i < BUILTINS_COUNT; i++)
        printf(" %-38s %s\n",BUILTINS[i].usage ,BUILTINS[i].help);
    return 0;
}

// exit, exec, umask

static void request_exit(shell_state *sh, int code)
{
    sh->exit_requested = true;
    sh->exit_code = code;
}

static int bi_exit(int argc, char **argv, shell_state *sh)
{
    long long code = sh->last_status;

    if (argc > 1) {
        char *end;

        errno = 0;
        code = strtoll(argv[1], &end, 10);
        if (argv[1][0] == '\0' || *end != '\0' || errno == ERANGE) {
            fprintf(stderr, "mysh: exit: %s: numeric argument required\n", argv[1]);
            code = EXIT_USAGE;
        } else if (argc > 2) {
            fprintf(stderr, "mysh: exit: too many arguments\n");
            if (!sh->interactive)
                request_exit(sh, EXIT_FAILURE);
            return EXIT_FAILURE;
        }
    }
    // Первая попытка выйти при остановленных заданиях - только предупреждение.
    if (sh->job_control && jobs_have_stopped() && !sh->exit_warned) {
        fprintf(stderr, "mysh: There are stopped jobs.\n");
        sh->exit_warned = true;
        return EXIT_FAILURE;
    }
    if (sh->interactive)
        fprintf(stderr, "exit\n");

    sh->exit_requested = true;
    request_exit(sh, (int)(((code % EXIT_CODE_RANGE) + EXIT_CODE_RANGE) % EXIT_CODE_RANGE));
    return sh->exit_code;
}
static int bi_exec(int argc, char **argv, shell_state *sh)
{
    if (argc == 1)
        return 0;

    fflush(NULL);
    jobs_reset_signals();
    execvp(argv[1], argv + 1);

    int err = errno;
    int code = err == ENOENT ? EXIT_NOT_FOUND : EXIT_CANNOT_EXECUTE;
    struct stat st;
    if (err == ENOENT && strchr(argv[1], '/') == NULL)
        fprintf(stderr, "mysh: exec: %s: not found\n", argv[1]);
    else if (err == EACCES && stat(argv[1], &st) == 0 && S_ISDIR(st.st_mode))
        fprintf(stderr, "mysh: exec: %s: cannot execute: Is a directory\n", argv[1]);
    else
        fprintf(stderr, "mysh: exec: %s: %s\n", argv[1], strerror(err));

    if (sh->interactive)
        jobs_init(true);
    else
        request_exit(sh, code);
    return code;
}

static int bi_umask(int argc, char **argv, shell_state *sh)
{
    (void)sh;
    if (argc == 1) {
        mode_t mask = umask(0);
        umask(mask);
        printf("%04o\n", (unsigned)mask);
        return 0;
    }

    char *end;
    long mask = strtol(argv[1], &end, 8);
    bool octal = argv[1][0] != '\0' && strspn(argv[1], "01234567") == strlen(argv[1]);
    if (!octal || *end != '\0' || mask > UMASK_MAX) {
        fprintf(stderr, "mysh: umask: %s: octal number out of range\n", argv[1]);
        return EXIT_FAILURE;
    }
    umask((mode_t)mask);
    return 0;
}

// задания: jobs, fg, bg, disown

static void no_such_job(const char *who, const char *spec)
{
    fprintf(stderr, "mysh: %s: %s: no such job\n", who, spec == NULL ? "current" : spec);
}

static int bi_jobs(int argc, char **argv, shell_state *sh)
{
    (void)sh;
    if (argc > 1) {
        fprintf(stderr, "mysh: jobs: %s: invalid option\n", argv[1]);
        return EXIT_USAGE;
    }
    jobs_print();
    return 0;
}

static job *job_for_fg_bg(const char *who, int argc, char **argv, shell_state *sh)
{
    if (!sh->job_control) {
        fprintf(stderr, "mysh: %s: no job control\n", who);
        return NULL;
    }
    if (argc > 2) {
        fprintf(stderr, "mysh: %s: too many arguments\n", who);
        return NULL;
    }
    
    const char *spec = argc == 2 ? argv[1] : NULL;
    job *j = jobs_find(spec);
    if (j == NULL)
        no_such_job(who, spec);
    return j;
}

static int bi_fg(int argc, char **argv, shell_state *sh)
{
    job *j = job_for_fg_bg("fg", argc, argv, sh);

    if (j == NULL)
        return EXIT_FAILURE;
    puts(job_text(j));
    fflush(stdout);
    return job_continue(j, true);
}

static int bi_bg(int argc, char **argv, shell_state *sh)
{
    job *j = job_for_fg_bg("bg", argc, argv, sh);

    if (j == NULL)
        return EXIT_FAILURE;
    if (job_get_state(j) == JOB_RUNNING) {
        fprintf(stderr, "mysh: bg: job %d already in background\n", job_number(j));
        return 0;
    }
    return job_continue(j, false);
}

static int bi_disown(int argc, char **argv, shell_state *sh)
{
    int code = 0;

    (void)sh;
    if (argc == 1) {
        job *j = jobs_find(NULL);
        if (j == NULL) {
            no_such_job("disown", NULL);
            return EXIT_FAILURE;
        }
        job_disown(j);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        job *j = jobs_find(argv[i]);
        if (j == NULL) {
            no_such_job("disown", argv[i]);
            code = EXIT_FAILURE;
        } else {
            job_disown(j);
        }
    }
    return code;
}

// kill

static const struct {
    const char *name;
    int number;
} SIGNAL_NAMES[] = {
    { "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "ILL", SIGILL },
    { "TRAP", SIGTRAP }, { "ABRT", SIGABRT }, { "BUS", SIGBUS }, { "FPE", SIGFPE },
    { "KILL", SIGKILL }, { "USR1", SIGUSR1 }, { "SEGV", SIGSEGV }, { "USR2", SIGUSR2 },
    { "PIPE", SIGPIPE }, { "ALRM", SIGALRM }, { "TERM", SIGTERM }, { "CHLD", SIGCHLD },
    { "CONT", SIGCONT }, { "STOP", SIGSTOP }, { "TSTP", SIGTSTP }, { "TTIN", SIGTTIN },
    { "TTOU", SIGTTOU },
};
#define SIGNAL_NAMES_COUNT (sizeof SIGNAL_NAMES / sizeof SIGNAL_NAMES[0])

static int parse_signal(const char *spec)
{
    if (isdigit((unsigned char)spec[0])) {
        char *end;
        long n = strtol(spec, &end, 10);

        return *end == '\0' && n <= MAX_SIGNAL ? (int)n : -1;
    }
    if (strncasecmp(spec, "SIG", 3) == 0)
        spec += 3;
    for (size_t i = 0; i < SIGNAL_NAMES_COUNT; i++)
        if (strcasecmp(spec, SIGNAL_NAMES[i].name) == 0)
            return SIGNAL_NAMES[i].number;
    return -1;
}

static bool parse_pid(const char *s, pid_t *pid)
{
    char *end;

    if (!isdigit((unsigned char)s[0]))
        return false;
    errno = 0;
    long n = strtol(s, &end, 10);
    if (*end != '\0' || errno == ERANGE || n != (pid_t)n)
        return false;
    *pid = (pid_t)n;
    return true;
}

static int kill_job(const char *spec, int sig)
{
    job *j = jobs_find(spec);

    if (j == NULL) {
        no_such_job("kill", spec);
        return EXIT_FAILURE;
    }
    bool stopped = job_get_state(j) == JOB_STOPPED;
    if (job_signal(j, sig) < 0) {
        fprintf(stderr, "mysh: kill: %s: %s\n", spec, strerror(errno));
        return EXIT_FAILURE;
    }
    if (stopped && sig != SIGKILL && sig != SIGCONT)
        job_signal(j, SIGCONT);
    return 0;
}

static int bi_kill(int argc, char **argv, shell_state *sh)
{
    int sig = SIGTERM;
    int i = 1;

    (void)sh;
    if (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        const char *spec = argv[i] + 1;

        if (strcmp(argv[i], "-s") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "mysh: kill: -s: option requires an argument\n");
                return EXIT_FAILURE;
            }
            spec = argv[++i];
        }
        sig = parse_signal(spec);
        if (sig < 0) {
            fprintf(stderr, "mysh: kill: %s: invalid signal specification\n", spec);
            return EXIT_FAILURE;
        }
        i++;
    }
    if (i >= argc) {
        fprintf(stderr, "mysh: kill: usage: kill [-s sigspec | -sigspec] pid | jobspec ...\n");
        return EXIT_USAGE;
    }

    int code = 0;
    for (; i < argc; i++) {
        pid_t pid;

        if (argv[i][0] == '%') {
            if (kill_job(argv[i], sig) != 0)
                code = EXIT_FAILURE;
        } else if (!parse_pid(argv[i], &pid)) {
            fprintf(stderr, "mysh: kill: %s: arguments must be process or job IDs\n", argv[i]);
            code = EXIT_FAILURE;
        } else if (kill(pid, sig) < 0) {
            fprintf(stderr, "mysh: kill: (%d) - %s\n", (int)pid, strerror(errno));
            code = EXIT_FAILURE;
        }
    }
    return code;
}

// wait

static int bi_wait(int argc, char **argv, shell_state *sh)
{
    int code = 0;

    (void)sh;
    if (argc == 1) {
        jobs_wait_all();
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        pid_t pid;
        job *j;

        if (arg[0] == '%') {
            j = jobs_find(arg);
            if (j == NULL) {
                no_such_job("wait", arg);
                code = EXIT_NOT_FOUND;
                continue;
            }
        } else if (!parse_pid(arg, &pid)) {
            fprintf(stderr, "mysh: wait: `%s': not a pid or valid job spec\n", arg);
            code = EXIT_FAILURE;
            continue;
        } else if ((j = jobs_find_pid(pid)) == NULL) {
            fprintf(stderr, "mysh: wait: pid %s is not a child of this shell\n", arg);
            code = EXIT_NOT_FOUND;
            continue;
        }
        code = job_wait(j);
    }
    return code;
}