# cat -- OpenBSD cat の移植

OpenBSD 4.6 の bin/cat/cat.c を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

sys/param.h は libc の互換ヘッダで受ける
(MAX は関数マクロの代わりに同名の関数)。

## ビルド

```
./iwac -I libc userland/ports/cat/cat.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c \
  libc/kosaba_io.c > cat.elf
```
