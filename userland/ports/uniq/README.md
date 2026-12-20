# uniq -- OpenBSD uniq の移植

OpenBSD の uniq を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/uniq \
  userland/ports/uniq/uniq.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/wchar.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > uniq.elf
```

## 元ソースとの差分

- 関数ポインタの三項演算子呼び出し 1 か所を
  条件式の中へ
