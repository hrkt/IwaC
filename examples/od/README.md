# od -- バイト列をダンプする

POSIX の od の範囲を目安にした自前実装。

## ビルド

```
./iwac -I libc examples/od/od.c \
  libc/stdio.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/kosaba_io.c > od.elf
```

## 使い方

```
od file
od -A x -t x1 -t c file
od -j 16 -N 64 file
```

形式は `-t` で複数指定できる (a, c, d, o, u, x
と大きさ 1/2/4/8)。既定は `-A o -t o2`。
数値はリトルエンディアン。同じ行が続くときは
`*` で省く (`-v` で省かない)。
