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

## 版選択の記録

対象は uniq.c v1.33 (2022-01-01)。選んだ理由の明示的な記録は無い (推測: 小物束として当時取得した版)
。ロケール実体化後の新しい版の確認候補。方針と棚卸しは doc/ports.md。
