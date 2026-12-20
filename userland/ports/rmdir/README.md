# rmdir -- OpenBSD rmdir の移植

OpenBSD の bin/rmdir (111行) を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。本体差分は無い。

-p で親も順に消す。

## ビルド

```
./iwac -I libc -I userland/ports/rmdir \
  userland/ports/rmdir/rmdir.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/file.c \
  libc/kosaba_io.c > rmdir.elf
```

不足分は libc 側へ足した (rmdir。file.c)。
libc 0.7.0。

## 版選択の記録

対象は bin/rmdir の rmdir.c v1.15 (2025-05-14)
。選んだ理由の明示的な記録は無い (推測: cp 束として当時取得した版)。
方針と棚卸しは doc/ports.md。
