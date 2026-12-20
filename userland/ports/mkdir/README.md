# mkdir -- OpenBSD mkdir の移植

OpenBSD の bin/mkdir (175行) を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。本体差分は無い。

-p で途中も作る。-m のモードは 8進と
[ugoa][+-=][rwxXst] の形を受ける
(libc の setmode / getmode)。

## ビルド

```
./iwac -I libc -I userland/ports/mkdir \
  userland/ports/mkdir/mkdir.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/file.c \
  libc/kosaba_io.c > mkdir.elf
```

不足分は libc 側へ足した (mkdir / chmod /
umask / setmode / getmode。file.c)。
libc 0.7.0。

## 版選択の記録

対象は bin/mkdir の mkdir.c v1.31 (2019-06-28)
。選んだ理由の明示的な記録は無い (推測: cp 束として当時取得した版)。
方針と棚卸しは doc/ports.md。
