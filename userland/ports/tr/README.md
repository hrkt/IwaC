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

## 版選択の記録

対象は tr.c v1.22 (2022-12-04)、str.c v1.15 (2023-05-04)
。選んだ理由の明示的な記録は無い (推測: 小物束として当時取得した版)。ロケール実体化後の新しい版の確認候補。
方針と棚卸しは doc/ports.md。
