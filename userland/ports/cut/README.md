# cut -- OpenBSD cut の移植

OpenBSD の cut を元の形のまま持ってきたもの。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま (true / false は public domain)。

## ビルド

```
./iwac -I libc -I userland/ports/cut \
  userland/ports/cut/cut.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/wchar.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > cut.elf
```

## 元ソースとの差分

- 関数ポインタの直接呼び出し 3 か所
  (`(*fcn)(...)` の形)
- 配列の大きさの定数式 1 か所
  (`positions[2049]`)
- 複合代入の三項演算子 1 か所 (かっこ追加)

## 版選択の記録

対象は cut.c v1.28 (2023-03-08)。選んだ理由の明示的な記録は無い (推測: 小物束として当時取得した版)
。ロケール実体化後の新しい版の確認候補。方針と棚卸しは doc/ports.md。
