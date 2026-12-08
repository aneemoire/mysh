/*
    redirect.c - перенаправления потоков ввода-вывода.

    Каждое перенаправление: открыть файл, поставить дескриптор на место
    стандартного потока (dup2), закрыть лишний дескриптор.
*/
#include "redirect.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define NEW_FILE_MODE 0666 
#define SAVED_FD_MIN 10
#define STD_FD_COUNT 3  

static int open_flags(redir_kind kind)
{
    switch (kind) {
    case REDIR_IN:
        return O_RDONLY;
    case REDIR_OUT:
    case REDIR_ALL:
        return O_WRONLY | O_CREAT | O_TRUNC;
    case REDIR_APPEND:
    case REDIR_ALL_APPEND:
        return O_WRONLY | O_CREAT | O_APPEND;
    case REDIR_READWRITE:
        return O_RDWR | O_CREAT;
    }
    return O_RDONLY;
}

static int dup2_retry(int from, int to)
{
    int r;
    do
        r = dup2(from, to);
    while (r < 0 && errno == EINTR);
    return r;
}

static int apply_one(const redirection *r)
{
    const char *path = r->file.text;
    bool to_both = r->kind == REDIR_ALL || r->kind == REDIR_ALL_APPEND;
    int target = r->kind == REDIR_IN || r->kind == REDIR_READWRITE ? STDIN_FILENO : STDOUT_FILENO;
    int fd;

    do
        fd = open(path, open_flags(r->kind), NEW_FILE_MODE);
    while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        fprintf(stderr, "mysh: %s: %s\n", path, strerror(errno));
        return false;
    }

    bool ok = (fd == target || dup2_retry(fd, target) >= 0) &&
              (!to_both || dup2_retry(target, STDERR_FILENO) >= 0);
    if (!ok)
        fprintf(stderr, "mysh: dup2: %s\n", strerror(errno));
    if (fd != target && close(fd) < 0) {
        fprintf(stderr, "mysh: close: %s\n", strerror(errno));
        ok = false;
    }
    return ok;
}

bool redirect_apply(const redirection *redirs, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (!apply_one(&redirs[i]))
            return false;
    return true;
}

bool redirect_save(saved_fds *saved)
{
    for (int fd = 0; fd < STD_FD_COUNT; fd++) {
        saved->fds[fd] = fcntl(fd, F_DUPFD_CLOEXEC, SAVED_FD_MIN);
        if (saved->fds[fd] < 0 && errno != EBADF) {
            fprintf(stderr, "mysh: dup: %s\n", strerror(errno));
            for (int i = 0; i < fd; i++)
                if (saved->fds[i] >= 0)
                    close(saved->fds[i]);
            return false;
        }
    }
    return true;
}

void redirect_restore(saved_fds *saved)
{
    for (int fd = 0; fd < STD_FD_COUNT; fd++) {
        int copy = saved->fds[fd];

        if (copy < 0) {
            if (close(fd) < 0 && errno != EBADF)
                fprintf(stderr, "mysh: close: %s\n", strerror(errno));
            continue;
        }
        if (dup2_retry(copy, fd) < 0)
            fprintf(stderr, "mysh: dup2: %s\n", strerror(errno));
        if (close(copy) < 0)
            fprintf(stderr, "mysh: close: %s\n", strerror(errno));
        saved->fds[fd] = -1;
    }
}