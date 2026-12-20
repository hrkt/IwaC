# echo -- OpenBSD echo の移植

OpenBSD の echo を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/echo \
  userland/ports/echo/echo.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > echo.elf
```

## 版選択の記録

対象は echo.c v1.12 (2026-02-25)。選んだ理由の明示的な記録は無い (推測: 小物束として当時取得した版)
。方針と棚卸しは doc/ports.md。
