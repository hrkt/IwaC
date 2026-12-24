# dirname -- OpenBSD dirname の移植

OpenBSD の usr.bin/dirname (61行) を元の形の
まま持ってきたもの。ライセンスはファイル
冒頭の ISC ライセンスのまま。本体差分は無い。

## ビルド

```
./iwac -I libc -I userland/ports/dirname \
  userland/ports/dirname/dirname.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/stat.c \
  libc/malloc.c libc/libgen.c libc/kosaba_io.c \
  > dirname.elf
```

不足分は libc 側へ足した (libgen.h と
basename / dirname の自作実装 libc/libgen.c)。
libc 0.19.0。

## 版選択の記録

対象は usr.bin/dirname の dirname.c v1.17
(2019-01-25、最新版)。chmod 束の小物として
最新版を選んだ。方針と棚卸しは doc/ports.md。
