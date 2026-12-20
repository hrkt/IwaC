# cp -- OpenBSD cp の移植

OpenBSD の bin/cp (cp.c + utils.c + extern.h、
871行) を元の形のまま持ってきたもの。
ライセンスはファイル冒頭の BSD ライセンスの
まま。

-R / -r の再帰コピーは libc の fts で辿る。
-p はモードを写す (時刻と所有者は OS に
口が無く写らない。man/cp.md 参照)。
リンク・FIFO・デバイスは OS に無いので、
-R で当たるとエラーになる。

## ビルド

```
./iwac -I libc -I userland/ports/cp \
  userland/ports/cp/cp.c \
  userland/ports/cp/utils.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/file.c \
  libc/dirent.c libc/fts.c \
  libc/kosaba_io.c > cp.elf
```

## 元ソースとの差分

言語制限の回避のみ:

- `PATH_T to = { to.p_path, "" }` の構造体
  初期化子を外した (main で設定される)
- `*to.p_end++ = '.'` 等を、代入と増分に
  分け、構造体メンバの間接参照は
  `(*to.p_end) = ...` の形にした
- `&curr->fts_path[base]` を
  `curr->fts_path + base` にした
- extern.h に include guard を付けた
  (typedef の二重定義回避)

不足分は libc 側へ足した (unlink / mkdir /
chmod / umask / symlink 等の file.c、
warnc / errc、sys/time.h)。
libc 0.7.0。

## 版選択の記録

対象は bin/cp の cp.c v1.53 (2019)、utils.c v1.50 (2021)
、extern.h v1.15 (2015)。選んだ理由の明示的な記録は無く、
cp 束として当時取得した版と読める (推測)。-p の時刻・所有者は OS に口が無く未解消。
方針と棚卸しは doc/ports.md。
