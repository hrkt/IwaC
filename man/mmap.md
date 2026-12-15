# mmap, munmap - メモリの確保とファイルの写し

## Synopsis

```c
#include <sys/mman.h>

void *mmap(void *addr, size_t length, int prot,
           int flags, int fd, off_t offset);
int munmap(void *addr, size_t length);
```

## Description

匿名 mmap (`MAP_ANONYMOUS`、fd は -1) は
KosabaOS の mmap システムコールで、ゼロで
埋まった領域を返す。malloc の土台。

ファイルの mmap (fd が開いたファイル、
addr は NULL、offset は 0、`MAP_SHARED` で
ないもの) は、ファイルの中身を malloc した
領域へ読み込んで返す。ファイルの位置は
元に戻す。書き戻しはしないので、写しを
書き換えてもファイルは変わらない。

munmap は、ファイルの写しなら free し、
匿名 mmap ならシステムコールで返す。

失敗したら MAP_FAILED を返し、errno を置く。

## Standards

POSIX の mmap のうち、上記の形だけを
受け付ける。addr の指定、offset が 0 でない
もの、`MAP_SHARED` のファイル写しは
受け付けない (EINVAL)。
