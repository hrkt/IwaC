# head -- OpenBSD head の移植

OpenBSD の usr.bin/head/head.c を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

足りなかった limits.h / strtol / freopen は
libc 側に足した。

## ビルド

```
./iwac -I libc userland/ports/head/head.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c \
  libc/kosaba_io.c > head.elf
```
