# yes -- OpenBSD yes の移植

OpenBSD の usr.bin/yes (49行) を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。本体差分は無い。

## ビルド

```
./iwac -I libc -I userland/ports/yes \
  userland/ports/yes/yes.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/stat.c \
  libc/malloc.c libc/kosaba_io.c > yes.elf
```

## 版選択の記録

対象は usr.bin/yes の yes.c v1.9
(2015-10-13)。chmod 束の小物として当時の
最新版を選んだ。方針と棚卸しは doc/ports.md。
