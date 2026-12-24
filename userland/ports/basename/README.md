# basename -- OpenBSD basename の移植

OpenBSD の usr.bin/basename (100行) を
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

本体差分は1か所: `**argv` が iwac で
扱えないので `argv[0][0]` に書き換えた。

## ビルド

```
./iwac -I libc -I userland/ports/basename \
  userland/ports/basename/basename.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/stat.c \
  libc/malloc.c libc/libgen.c libc/kosaba_io.c \
  > basename.elf
```

不足分は libc 側へ足した (libgen.h と
basename / dirname の自作実装 libc/libgen.c)。
libc 0.19.0。

## 版選択の記録

対象は usr.bin/basename の basename.c v1.14
(2016-10-28、最新版)。chmod 束の小物として
最新版を選んだ。方針と棚卸しは doc/ports.md。
