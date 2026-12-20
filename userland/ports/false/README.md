# false -- OpenBSD false の移植

OpenBSD の false を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/false \
  userland/ports/false/false.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > false.elf
```

## 版選択の記録

対象は false.c v1.1 (2015-11-11)。選んだ理由の明示的な記録は無い。
方針と棚卸しは doc/ports.md。
