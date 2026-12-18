# tee -- OpenBSD tee の移植

OpenBSD の tee を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/tee \
  userland/ports/tee/tee.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/getline.c libc/signal.c \
  libc/kosaba_io.c > tee.elf
```

## 元ソースとの差分

- SLIST マクロの使用 5 か所を素の
  `next` ポインタへ置き換え
  (匿名構造体メンバの連鎖が言語に無いため)
