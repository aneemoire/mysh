/*
    word.h - слово командной строки вместе со сведениями о кавычках.

    Лексер уже снял кавычки, но для каждого байта text запомнил, как он был записан: без кавычек, в '...', в "..." или после \. 
    Эти сведения нужны исполнителю для раскрытия слов (переменные, шаблоны имён), где символы в кавычках ведут себя иначе, чем без них.
*/
#ifndef WORD_H
#define WORD_H

typedef enum {
    QUOTE_NONE,   // символ без кавычек */
    QUOTE_SINGLE, // внутри '...' */
    QUOTE_DOUBLE, // внутри "..." */
    QUOTE_ESCAPED // после обратной косой черты */
} quote_kind;

typedef struct {
    char *text;    // текст слова без кавычек
    char *quoting;
} word;

word word_copy(const word *w);
void word_free(word *w);

#endif
