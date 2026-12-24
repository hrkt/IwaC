# pwd -- OpenBSD pwd の移植

OpenBSD の bin/pwd (120行) を持ってきたもの。
ライセンスはファイル冒頭の BSD ライセンスの
まま。

本体差分は1か所: `const char *p;` に
初期化を足した (iwac の代入済み判定が
分岐の両側の代入を追えないため)。

-L は $PWD を stat で確かめて使う形。
-P (既定) は getcwd の実体を出す。

## ビルド

```
./iwac -I libc -I userland/ports/pwd \
  userland/ports/pwd/pwd.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/stat.c \
  libc/malloc.c libc/file.c libc/env.c \
  libc/kosaba_io.c > pwd.elf
```

不足分は libc 側へ足した (getcwd(NULL, 0) の
malloc 形、EXIT_SUCCESS / EXIT_FAILURE)。
libc 0.19.0。

## 版選択の記録

対象は bin/pwd の pwd.c v1.14 (2015-10-09、
最新版)。chmod 束の小物として最新版を
選んだ。方針と棚卸しは doc/ports.md。
