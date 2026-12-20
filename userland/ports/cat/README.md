# cat -- OpenBSD cat の移植

OpenBSD 4.6 の bin/cat/cat.c を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

sys/param.h は libc の互換ヘッダで受ける
(MAX は関数マクロの代わりに同名の関数)。

## ビルド

```
./iwac -I libc userland/ports/cat/cat.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c \
  libc/kosaba_io.c > cat.elf
```

## 版選択の記録

対象は OpenBSD 4.6 の bin/cat/cat.c v1.19 (2007-07-17)
。選んだ理由の明示的な記録は無く、初期の移植で依存の少ない時代の版と読める (推測)
。不足だったロケール・getline・fdopen 等は解消済みで、最新版へ上げ直せる候補。
方針と棚卸しは doc/ports.md。
