# head -- OpenBSD head の移植

OpenBSD の usr.bin/head/head.c を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。

足りなかった limits.h / strtol / freopen は
libc 側に足した。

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

対象は head.c v1.10 (2003-06-03、RCS 行)。進捗記録の rev 1.11 と食い違うため、
上げ直しの前に正すこと。選んだ理由の明示的な記録は無く、初期の移植で時代の版と読める (推測)
。不足だった limits.h / strtol / freopen は libc へ追加済みで、
最新版へ上げ直せる候補。方針と棚卸しは doc/ports.md。
