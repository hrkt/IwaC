# strdup - 文字列を複製する

## Synopsis

```c
#include <string.h>
char *strdup(char *s);
char *strndup(char *s, size_t n);
char *strrchr(char *s, int c);

#include <stdio.h>
int asprintf(char **strp, char *fmt, ...);
int vasprintf(char **strp, char *fmt, va_list ap);
```

## Description

strdup は s の複製を malloc で確保して返す。
strndup は最大で n バイトまでを複製し、
終端に '\0' を置く。どちらも呼び出し側が
free する。確保に失敗したら NULL。

strrchr は s の中で c が最後に現れる位置への
ポインタを返す。無ければ NULL。c が '\0' の
ときは終端を指す。

asprintf は printf と同じ書式で整形した文字列を
malloc で確保して *strp に入れ、長さ
(終端の '\0' を除く) を返す。失敗したら -1。
vasprintf は va_list 版。

## Standards

strdup / strndup は POSIX、asprintf /
vasprintf は BSD の拡張。malloc を使うので、
リンクには libc/strdup.c と libc/malloc.c が
要る (strrchr は libc/string.c)。
