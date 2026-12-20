# wc -- OpenBSD wc の移植

OpenBSD の usr.bin/wc/wc.c 最新版
($OpenBSD: wc.c,v 1.32 2024/09/11 03:57:14 guenther Exp $)
を元の形のまま持ってきたもの。取得元は OpenBSD
公式 cvsweb
(https://cvsweb.openbsd.org/checkout/src/usr.bin/wc/wc.c?rev=1.32)、
取得日 2026-12-21。ライセンスはファイル冒頭の
BSD ライセンスのまま。

以前は OpenBSD 4.6 (v1.12) の移植で、-c と -m が
同じバイト数だった。libc のロケールが実体化した
(doc/locale-design.md) ため最新版へ差し替えた。
-m は文字数を数え、単語の区切りも iswspace で
判定する。

本体への適応は無し。不足していた fdopen は
libc (stdio.c) へ足し、sys/types.h が int64_t を
見せるようにした。pledge は libc の受け口
(実体なし) で受ける。fstat は KosabaOS の
syscall 64 の写し。sys/stat.h / util.h は libc の
互換ヘッダで受ける。

## ビルド

```
./iwac -I libc userland/ports/wc/wc.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c libc/wchar.c \
  libc/getline.c libc/stat.c libc/fmt_scaled.c \
  libc/malloc.c libc/kosaba_io.c > wc.elf
```

## 版選択の記録

版選択の実例として doc/ports.md に記録した。以前は 4.6 の v1.12 で、
ロケール不足のため -m がバイト数だった。ロケール実体化を受けて最新版 v1.32 へ無改変で差し替えた。
