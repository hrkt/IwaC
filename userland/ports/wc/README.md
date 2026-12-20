# wc -- OpenBSD wc の移植

OpenBSD 4.6 の usr.bin/wc/wc.c を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

-m は今の OpenBSD 版に合わせて文字数を数える
(libc のロケール、doc/locale-design.md)。
元の版は -c と -m が同じバイト数だった。

fstat は KosabaOS の syscall 64 の写し。
sys/param.h / sys/file.h / util.h は libc の
互換ヘッダで受ける。

## ビルド

```
./iwac -I libc userland/ports/wc/wc.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c libc/wchar.c \
  libc/stat.c libc/fmt_scaled.c libc/malloc.c \
  libc/kosaba_io.c > wc.elf
```
