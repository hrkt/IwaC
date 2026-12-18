# tr -- OpenBSD tr の移植

OpenBSD の tr を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/tr \
  userland/ports/tr/tr.c userland/ports/tr/str.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > tr.elf
```

## 元ソースとの差分

- `extern.h` の enum メンバを int と
  #define へ、インクルードガード追加
- 構造体の初期化子 2 か所を代入へ
- 文字クラスの表を並行配列と線形探索へ
  (構造体配列の初期化子と bsearch の代わり)
- `(u_char)` キャスト 1 か所を外した
