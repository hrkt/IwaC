# getline - 行を動的に確保して読む

## Synopsis

```c
#include <stdio.h>
long getline(char **lineptr, size_t *n, FILE *fp);
char *fgetln(FILE *fp, size_t *lenp);
```

## Description

fp から 1 行読み、`*lineptr` のバッファへ
入れる。足りなければ realloc で広げる。
`*lineptr` が NULL なら確保する。
戻りは読んだバイト数 (改行を含む)、
EOF で -1。バッファは呼び出し側が free する。

fgetln は次の行へのポインタを返し、*lenp に
改行を含む長さが入る。バッファは静的で、
次の呼び出しで上書きされる。EOF で NULL。

## Standards

POSIX の getline に準拠する。fgetln は BSD の拡張。realloc を使う
ので、リンクには libc/getline.c と
libc/malloc.c が要る。
