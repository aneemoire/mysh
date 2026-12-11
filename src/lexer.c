/*
    lexer.c — лексический анализ

    Один проход по строке слева направо. Главный цикл пропускает пробелы,
    комментарии и продолжения строки, затем читает либо оператор (по правилу самого длинного
   совпадения), либо слово. Слово читается функцией read_word вместе со всеми кавычками внутри него.
 */

#include "lexer.h"
#include "strbuf.h"
#include "xalloc.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define TOKENS_INITIAL_CAP 16 // начальная ёмкость массива токенов, штук
#define METACHARS          " \t\n|&;()<>" // Символы, которые вне кавычек заканчивают слово.

static const struct {
    const char *text;
    token_type type;
} OPERATORS[] = {
    {"&>>", TOK_AMP_DGREAT}, {"&&", TOK_AND_IF}, {"&>", TOK_AMP_GREAT}, {"||", TOK_OR_IF},
    {"|&", TOK_PIPE_ERR},    {">>", TOK_DGREAT}, {"<>", TOK_LESSGREAT}, {"|", TOK_PIPE},
    {"&", TOK_AMP},          {";", TOK_SEMI},    {"(", TOK_LPAREN},     {")", TOK_RPAREN},
    {"<", TOK_LESS},         {">", TOK_GREAT},   {"\n", TOK_NEWLINE},
};

#define OPERATORS_COUNT (sizeof OPERATORS / sizeof OPERATORS[0])

// Состояние лексера: строка, позиция в ней и копилка текущего слова.
typedef struct {
    const char *s;
    size_t pos;
    strbuf text;    // символы слова без кавычек
    strbuf quoting; // для каждого символа - quote_kind
} lexer;

static void push_token(token_list *list, token t)
{
    if (list->count == list->cap) {
        list->cap = list->cap == 0 ? TOKENS_INITIAL_CAP : list->cap * 2;
        list->items = xrealloc(list->items, list->cap * sizeof *list->items);
    }
    list->items[list->count++] = t;
}

static void add_char(lexer *lx, char c, quote_kind how)
{
    strbuf_push(&lx->text, c);
    strbuf_push(&lx->quoting, (char)how);
}

static bool is_continuation(const lexer *lx)
{
    return lx->s[lx->pos] == '\\' && lx->s[lx->pos + 1] == '\n';
}

static lex_status read_single_quoted(lexer *lx)
{
    lx->pos++; // открывающая '
    while (lx->s[lx->pos] != '\'') {
        if (lx->s[lx->pos] == '\0')
            return LEX_INCOMPLETE;
        add_char(lx, lx->s[lx->pos++], QUOTE_SINGLE);
    }
    lx->pos++; // закрывающая '
    return LEX_OK;
}

static lex_status read_double_quoted(lexer *lx)
{
    lx->pos++; // открывающая "
    for (;;) {
        char c = lx->s[lx->pos];

        if (c == '\0')
            return LEX_INCOMPLETE;
        if (c == '"')
            break;

        char next = lx->s[lx->pos + 1];
        if (c == '\\' && next == '\n') {
            lx->pos += 2; // продолжение строки внутри кавычек
        } else if (c == '\\' && (next == '"' || next == '\\')) {
            add_char(lx, next, QUOTE_DOUBLE);
            lx->pos += 2;
        } else {
            add_char(lx, c, QUOTE_DOUBLE);
            lx->pos++;
        }
    }
    lx->pos++; // закрывающая "
    return LEX_OK;
}

// Читает одно слово до первого метасимвола вне кавычек.
static lex_status read_word(lexer *lx, token_list *out)
{
    for (;;) {
        char c = lx->s[lx->pos];
        lex_status st = LEX_OK;

        if (c == '\0' || strchr(METACHARS, c) != NULL)
            break;
        if (c == '\'') {
            st = read_single_quoted(lx);
        } else if (c == '"') {
            st = read_double_quoted(lx);
        } else if (is_continuation(lx)) {
            lx->pos += 2;
            if (lx->s[lx->pos] == '\0')
                return LEX_INCOMPLETE;
        } else if (c == '\\' && lx->s[lx->pos + 1] != '\0') {
            add_char(lx, lx->s[lx->pos + 1], QUOTE_ESCAPED);
            lx->pos += 2;
        } else {
            add_char(lx, c, QUOTE_NONE);
            lx->pos++;
        }
        if (st != LEX_OK)
            return st;
    }
    word w = {.text = strbuf_take(&lx->text), .quoting = strbuf_take(&lx->quoting)};
    push_token(out, (token){.type = TOK_WORD, .word = w});
    return LEX_OK;
}

// Если с текущей позиции начинается оператор, записывает его тип и длину и возвращает true.
static bool match_operator(const lexer *lx, token_type *type, size_t *len)
{
    for (size_t i = 0; i < OPERATORS_COUNT; i++) {
        size_t n = strlen(OPERATORS[i].text);

        if (strncmp(lx->s + lx->pos, OPERATORS[i].text, n) == 0) {
            *type = OPERATORS[i].type;
            *len = n;
            return true;
        }
    }
    return false;
}

static lex_status lex_all(lexer *lx, token_list *out)
{
    for (;;) {
        char c = lx->s[lx->pos];
        token_type type;
        size_t len;

        if (c == ' ' || c == '\t') {
            lx->pos++;
        } else if (c == '\0') {
            return LEX_OK;
        } else if (is_continuation(lx)) {
            lx->pos += 2;
            if (lx->s[lx->pos] == '\0')
                return LEX_INCOMPLETE;
        } else if (c == '#') {
            while (lx->s[lx->pos] != '\0' && lx->s[lx->pos] != '\n')
                lx->pos++;
        } else if (match_operator(lx, &type, &len)) {
            push_token(out, (token){.type = type});
            lx->pos += len;
        } else {
            lex_status st = read_word(lx, out);
            if (st != LEX_OK)
                return st;
        }
    }
}

lex_status lex(const char *input, token_list *out)
{
    lexer lx = {.s = input};
    lex_status st;

    *out = (token_list){0};
    strbuf_init(&lx.text);
    strbuf_init(&lx.quoting);

    st = lex_all(&lx, out);
    if (st == LEX_OK)
        push_token(out, (token){.type = TOK_EOF});
    else
        token_list_free(out);

    strbuf_free(&lx.text);
    strbuf_free(&lx.quoting);
    return st;
}

void token_list_free(token_list *list)
{
    for (size_t i = 0; i < list->count; i++)
        if (list->items[i].type == TOK_WORD)
            word_free(&list->items[i].word);
    free(list->items);
    *list = (token_list){0};
}

// Имя лексемы для --dump-tokens и её запись в тексте.
static const struct {
    const char *name;
    const char *spelling;
} TOKEN_INFO[] = {
    [TOK_WORD] = {"WORD", "word"},
    [TOK_NEWLINE] = {"NEWLINE", "newline"},
    [TOK_PIPE] = {"PIPE", "|"},
    [TOK_PIPE_ERR] = {"PIPE_ERR", "|&"},
    [TOK_AMP] = {"AMP", "&"},
    [TOK_SEMI] = {"SEMI", ";"},
    [TOK_AND_IF] = {"AND_IF", "&&"},
    [TOK_OR_IF] = {"OR_IF", "||"},
    [TOK_LPAREN] = {"LPAREN", "("},
    [TOK_RPAREN] = {"RPAREN", ")"},
    [TOK_LESS] = {"LESS", "<"},
    [TOK_GREAT] = {"GREAT", ">"},
    [TOK_DGREAT] = {"DGREAT", ">>"},
    [TOK_LESSGREAT] = {"LESSGREAT", "<>"},
    [TOK_AMP_GREAT] = {"AMP_GREAT", "&>"},
    [TOK_AMP_DGREAT] = {"AMP_DGREAT", "&>>"},
    [TOK_EOF] = {"EOF", "end of file"},
};

const char *token_spelling(token_type type)
{
    return TOKEN_INFO[type].spelling;
}

void token_list_dump(const token_list *list, FILE *out)
{
    for (size_t i = 0; i < list->count; i++) {
        const token *t = &list->items[i];
        const char *name = TOKEN_INFO[t->type].name;

        if (t->type == TOK_WORD)
            fprintf(out, "%-7s [%s]\n", name, t->word.text);
        else if (t->type == TOK_NEWLINE)
            fprintf(out, "%-7s \\n\n", name);
        else if (t->type == TOK_EOF)
            fprintf(out, "%s\n", name);
        else
            fprintf(out, "%-7s %s\n", name, TOKEN_INFO[t->type].spelling);
    }
}
