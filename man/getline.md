# getline - 行を動的に確保して読む

## Synopsis

```c
#include <stdio.h>
long getline(char **lineptr, size_t *n, FILE *fp);
```

## Description

fp から 1 行読み、`*lineptr` のバッファへ
入れる。足りなければ realloc で広げる。
`*lineptr` が NULL なら確保する。
戻りは読んだバイト数 (改行を含む)、
EOF で -1。バッファは呼び出し側が free する。

## Standards

POSIX の getline に準拠する。realloc を使う
ので、リンクには libc/getline.c と
libc/malloc.c が要る。
