# head -- OpenBSD head の移植

OpenBSD の usr.bin/head/head.c 最新版
($OpenBSD: head.c,v 1.25 2026/11/20 21:46:07 jca Exp $)
を元の形のまま持ってきたもの。取得元は OpenBSD
公式 cvsweb
(https://cvsweb.openbsd.org/checkout/src/usr.bin/head/head.c?rev=1.25)、
取得日 2026-12-21。ライセンスはファイル冒頭の
BSD ライセンスのまま。

以前は head.c v1.10 (2003-06-03) の移植だった。
進捗記録等に rev 1.11 とあったのは誤りで、
RCS 行の v1.10 が正しい。libc のロケール・
getline・fdopen 等が揃ったため最新版へ差し替えた。

本体への適応は無し。pledge は libc の受け口
(実体なし) で受ける。limits.h / strtonum 等は
libc 側で受ける。

## ビルド

```
./iwac -I libc userland/ports/head/head.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c \
  libc/kosaba_io.c > head.elf
```

## 版選択の記録

以前の対象は head.c v1.10 (2003-06-03、RCS 行)。
進捗記録の rev 1.11 は誤りだった。選んだ理由の
明示的な記録は無く、初期の移植で時代の版と
読める (推測)。不足だった limits.h / strtol /
freopen は libc へ追加済みで、ロケール・getline・
fdopen 等も揃ったため、2026-12-21 に最新版
v1.25 へ本体無改変で差し替えた。
方針と棚卸しは doc/ports.md。
