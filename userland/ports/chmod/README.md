# chmod -- OpenBSD chmod の移植

OpenBSD の bin/chmod (355行) を元の形のまま
持ってきたもの。ライセンスはファイル冒頭の
BSD ライセンスのまま。本体差分は無い。

同じ本体が argv[0] で chown / chgrp / chflags
にもなる形だが、所有者とフラグの実体が
KosabaOS に無いので、それらはエラーになる
割り切り (man/chmod.md 参照)。chmod 本体は
8進と [ugoa][+-=][rwxXst] の形、-R の再帰を
受ける。実行ビットを立てる手段として入れた。

## ビルド

```
./iwac -I libc -I userland/ports/chmod \
  userland/ports/chmod/chmod.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/stat.c \
  libc/malloc.c libc/file.c libc/dirent.c \
  libc/fts.c libc/util.c libc/pwcache.c \
  libc/kosaba_io.c \
  > chmod.elf
```

locale.c を入れると関数の署名表 (128) を
超えるので、この束では入れない。

不足分は libc 側へ足した (strtoul、
fchownat、uid_from_user / gid_from_group、
strtofflags、UINT_MAX の書き方)。
libc 0.19.0。

## 版選択の記録

対象は bin/chmod の chmod.c v1.45
(2026-09-26、最新版)。最新版を選んだ理由は、
setmode / getmode と chmod syscall が既に
揃っていて、追加が小物で済むため。
方針と棚卸しは doc/ports.md。
