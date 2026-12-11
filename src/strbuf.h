/*
    strbuf.h - растущая строка (буфер символов).

    Используется везде, где строка собирается по символу: лексер копит слово, редактор строки -
   ввод, AST - текст команды для таблицы заданий. data всегда завершается '\0', поэтому буфер можно
   сразу печатать.
 */
#ifndef STRBUF_H
#define STRBUF_H

#include <stddef.h>

typedef struct {
    char *data;
    size_t len; // длина без завершающего '\0'
    size_t cap; // сколько байт выделено
} strbuf;

void strbuf_init(strbuf *b);
void strbuf_free(strbuf *b);
void strbuf_clear(strbuf *b);

void strbuf_push(strbuf *b, char c);
void strbuf_append(strbuf *b, const char *s);
void strbuf_insert(strbuf *b, size_t pos, char c);
void strbuf_erase(strbuf *b, size_t pos);

// Отдаёт накопленную строку вызывающему (тот освобождает её через free) и оставляет буфер пустым.
char *strbuf_take(strbuf *b);

#endif
