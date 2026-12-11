/*
    lineedit.c - редактор строки

    Ввод читается по байту. Строка хранится в strbuf, позиция курсора - в cursor.
    После правки в середине строки она перерисовывается целиком: возврат каретки, приглашение,
   текст, стирание хвоста экрана и перевод курсора на место. Вывод идёт в stderr, как и приглашение.
*/
#include "lineedit.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "strbuf.h"

#define IN_FD  STDIN_FILENO
#define OUT_FD STDERR_FILENO

// Коды клавиш в raw mode.
#define KEY_CTRL_C         0x03
#define KEY_CTRL_D         0x04
#define KEY_CTRL_H         0x08
#define KEY_ENTER_CR       '\r'
#define KEY_ENTER_LF       '\n'
#define KEY_ESCAPE         0x1b
#define KEY_CTRL_BACKSLASH 0x1c
#define KEY_BACKSPACE      0x7f
#define FIRST_PRINTABLE    ' '
#define LAST_PRINTABLE     '~'

// Управляющие последовательности терминала (xterm, VT100).
#define ESC_SEQ_INTRO '['
#define ESC_SS3_INTRO 'O'
#define ARROW_RIGHT   'C'
#define ARROW_LEFT    'D'
#define CSI_FINAL_MIN 0x40
#define CSI_FINAL_MAX 0x7e
#define CLEAR_TO_END  "\x1b[K"
#define REDRAW_SIZE   32

typedef struct {
    const char *prompt;
    strbuf text;
    size_t cursor;
} editor;

// ввод-вывод

static void write_all(const char *s, size_t n)
{
    while (n > 0) {
        ssize_t w = write(OUT_FD, s, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w < 0)
            return;
        s += w;
        n -= (size_t)w;
    }
}

static void write_str(const char *s)
{
    write_all(s, strlen(s));
}

// Один байт ввода; false - конец ввода или ошибка.
static bool read_byte(unsigned char *c)
{
    for (;;) {
        ssize_t r = read(IN_FD, c, 1);
        if (r == 1)
            return true;
        if (r < 0 && errno == EINTR)
            continue;
        return false;
    }
}

// режим терминала

static bool enable_raw_mode(struct termios *saved)
{
    if (tcgetattr(IN_FD, saved) < 0) {
        fprintf(stderr, "mysh: tcgetattr: %s\n", strerror(errno));
        return false;
    }

    struct termios raw = *saved;

    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(IN_FD, TCSADRAIN, &raw) < 0) {
        fprintf(stderr, "mysh: tcsetattr: %s\n", strerror(errno));
        return false;
    }
    return true;
}

static void restore_mode(const struct termios *saved)
{
    if (tcsetattr(IN_FD, TCSADRAIN, saved) < 0)
        fprintf(stderr, "mysh: tcsetattr: %s\n", strerror(errno));
}

// редактирование

static void redraw(const editor *ed)
{
    char back[REDRAW_SIZE] = "";
    size_t tail = ed->text.len - ed->cursor;

    if (tail > 0)
        snprintf(back, sizeof back, "\x1b[%zuD", tail);
    write_str("\r");
    write_str(ed->prompt);
    write_all(ed->text.data, ed->text.len);
    write_str(CLEAR_TO_END);
    write_str(back);
}

static void insert_char(editor *ed, char c)
{
    strbuf_insert(&ed->text, ed->cursor++, c);
    if (ed->cursor == ed->text.len)
        write_all(&c, 1);
    else
        redraw(ed);
}

static void delete_before_cursor(editor *ed)
{
    if (ed->cursor == 0)
        return;
    strbuf_erase(&ed->text, --ed->cursor);
    redraw(ed);
}

static void move_cursor(editor *ed, char arrow)
{
    if (arrow == ARROW_LEFT && ed->cursor > 0) {
        ed->cursor--;
        write_str("\x1b[D");
    } else if (arrow == ARROW_RIGHT && ed->cursor < ed->text.len) {
        ed->cursor++;
        write_str("\x1b[C");
    }
}

static void handle_escape(editor *ed)
{
    unsigned char kind = 0, c = 0;

    if (!read_byte(&kind))
        return;
    if (kind == ESC_SS3_INTRO) {
        if (read_byte(&c))
            move_cursor(ed, (char)c);
        return;
    }
    if (kind != ESC_SEQ_INTRO)
        return;
    while (read_byte(&c) && (c < CSI_FINAL_MIN || c > CSI_FINAL_MAX))
        ;
    move_cursor(ed, (char)c);
}

// Цикл чтения клавиш до Enter, Ctrl-C или Ctrl-D.
static line_status edit_loop(editor *ed)
{
    unsigned char c;

    while (read_byte(&c)) {
        switch (c) {
        case KEY_ENTER_CR:
        case KEY_ENTER_LF:
            write_str("\n");
            return LINE_OK;
        case KEY_CTRL_C:
            write_str("^C\n");
            return LINE_CANCELLED;
        case KEY_CTRL_D:
            if (ed->text.len == 0) {
                write_str("\n");
                return LINE_EOF;
            }
            break;
        case KEY_BACKSPACE:
        case KEY_CTRL_H:
            delete_before_cursor(ed);
            break;
        case KEY_ESCAPE:
            handle_escape(ed);
            break;
        case KEY_CTRL_BACKSLASH:
            break;
        default:
            if (c >= FIRST_PRINTABLE && c <= LAST_PRINTABLE)
                insert_char(ed, (char)c);
            break;
        }
    }
    return LINE_EOF;
}

line_status lineedit_read(const char *prompt, char **line)
{
    struct termios saved;
    editor ed = {.prompt = prompt, .cursor = 0};

    *line = NULL;
    write_str(prompt);
    if (!enable_raw_mode(&saved))
        return LINE_EOF;

    strbuf_init(&ed.text);
    line_status st = edit_loop(&ed);
    restore_mode(&saved);

    if (st == LINE_OK)
        *line = strbuf_take(&ed.text);
    strbuf_free(&ed.text);
    return st;
}
