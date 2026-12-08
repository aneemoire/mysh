# mysh

Учебный проект: командный интерпретатор (shell) на C23 по ТЗ v1.0.
Эталон поведения — bash.

Реализована база ТЗ: лексер, парсер (рекурсивный спуск) в дерево команд,
исполнитель; перенаправления `<` `>` `>>` `<>` `&>` `&>>`; конвейеры `|` и
`|&`; списки `;` `&` `&&` `||`; подоболочки; встроенные команды `cd`, `pwd`,
`echo`, `help`, `exit`, `exec`, `umask`, `jobs`, `fg`, `bg`, `kill`, `wait`,
`disown`; управление заданиями; редактор строки в raw mode; режимы
`-c`, `< файл`, `--dump-tokens`, `--dump-ast`.
Подробности, отличия от bash и ограничения — в [report.md](report.md).

## Сборка

Нужны `gcc` или `clang` с поддержкой C23 (или C2x), `make`, Linux.

```bash
make                 # обычная сборка -> ./mysh
make CC=clang        # то же через clang
make debug           # -g -fsanitize=address,undefined -> ./mysh-debug
make clean           # удалить собранное
make test            # тесты (сверка с bash, интерактивный режим через pty)
make format-check    # проверка оформления (clang-format --dry-run --Werror)
make tidy            # статический анализ (clang-tidy)
```

На Windows собирать в контейнере, например
`docker run --rm -v "$PWD:/w" -w /w gcc:latest make`.

## Запуск

```bash
./mysh                                       # интерактивный режим
./mysh -c 'echo a | wc -l; (cd /; pwd)'      # одна строка
./mysh < script.txt                          # команды из файла
./mysh --dump-tokens -c 'echo "a  b" |& wc'  # поток лексем
./mysh --dump-ast    -c '(echo a; echo b) | wc'  # дерево команд
```

Пример сеанса:

```
/home/user$ sleep 100
^Z
[1]+  Stopped                 sleep 100
/home/user$ bg
[1]+ sleep 100 &
/home/user$ kill %1
/home/user$
[1]+  Terminated              sleep 100
/home/user$ echo a |
> cat
a
```

## Тесты

```bash
make test                               # обычная сборка
bash tests/run_tests.sh ./mysh-debug    # сборка с санитайзерами
```

`tests/syntax.txt` — принято / отвергнуто (сверяется с `bash -n`),
`tests/golden.txt` — точный вывод `--dump-tokens` и `--dump-ast`,
`tests/run_tests.sh` — всё остальное: выполнение сверяется с `bash -c` и
`bash < файл`, интерактивный режим проверяется через `script`.

## Структура

```
src/
├── main.c                  точка входа, разбор аргументов
├── shell.h/.c              главный цикл: чтение строк, склейка незаконченных команд
├── lexer.h/.c              лексер: текст -> поток лексем
├── word.h/.c               слово с пометками, какие символы были в кавычках
├── parser.h/.c             парсер: лексемы -> дерево (рекурсивный спуск)
├── ast.h/.c                дерево команд: типы, освобождение, печать, текст
├── executor.h/.c           исполнитель: fork, exec, pipe, списки, подоболочки
├── redirect.h/.c           перенаправления
├── builtins.h/.c           встроенные команды
├── jobs.h/.c               задания, группы процессов, терминал, сигналы
├── lineedit.h/.c           редактор строки (termios, raw mode)
├── strbuf.h/.c             растущая строка
└── xalloc.h/.c             malloc, который завершает процесс при нехватке памяти
```
