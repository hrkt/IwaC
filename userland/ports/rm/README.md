# rm -- OpenBSD rm の移植

OpenBSD の bin/rm (445行) を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。本体差分は無い。

-r / -R は libc の fts で辿る。-P (上書き
してから消す) は statfs の口が無く、
エラーになる割り切り (man/rm.md 参照)。

## ビルド

```
./iwac -I libc -I userland/ports/rm \
  userland/ports/rm/rm.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/file.c \
  libc/dirent.c libc/fts.c libc/util.c \
  libc/kosaba_io.c > rm.elf
```

不足分は libc 側へ足した (unlink / rmdir /
access / arc4random_buf 等の file.c、
warnc / errc、sys/mount.h)。
libc 0.7.0。

## 版選択の記録

対象は bin/rm の rm.c v1.45 (2025-04-20)。選んだ理由の明示的な記録は無い (推測: cp 束として当時取得した版)
。-P の statfs の口は未解消。方針と棚卸しは doc/ports.md。
