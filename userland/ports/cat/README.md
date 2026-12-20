# cat -- OpenBSD cat の移植

OpenBSD の bin/cat/cat.c 最新版
($OpenBSD: cat.c,v 1.34 2022/02/09 01:58:57 cheloha Exp $)
を元の形のまま持ってきたもの。取得元は OpenBSD
公式 cvsweb
(https://cvsweb.openbsd.org/checkout/src/bin/cat/cat.c?rev=1.34)、
取得日 2026-12-21。ライセンスはファイル冒頭の
BSD ライセンスのまま。

以前は OpenBSD 4.6 (v1.19) の移植だった。libc の
ロケール・getline・fdopen 等が揃ったため最新版へ
差し替えた。

本体への適応は無し。pledge は libc の受け口
(実体なし) で受ける。fstat は KosabaOS の
syscall 64 の写し。sys/stat.h は libc の
互換ヘッダで受ける。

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

以前の対象は OpenBSD 4.6 の bin/cat/cat.c v1.19
(2007-07-17)。選んだ理由の明示的な記録は無く、
初期の移植で依存の少ない時代の版と読める (推測)。
不足だったロケール・getline・fdopen 等が解消した
ため、2026-12-21 に最新版 v1.34 へ本体無改変で
差し替えた。方針と棚卸しは doc/ports.md。
