# ls -- OpenBSD ls の移植 (段0)

OpenBSD の `bin/ls` (ls.c rev 1.57 ほか) を
元の形のまま持ってきたもの。ライセンスは各
ファイル冒頭の BSD ライセンスのまま。

## ビルド

```
./iwac --caps big -I libc -I userland/ports/ls \
  userland/ports/ls/ls.c userland/ports/ls/print.c \
  userland/ports/ls/cmp.c userland/ports/ls/util.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c libc/env.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/fmt_scaled.c libc/dirent.c libc/fts.c \
  libc/util.c libc/time.c libc/malloc.c \
  libc/kosaba_io.c > ls.elf
```

## 元ソースとの差分

本体は元の形のまま。差分は IwaC の言語が
まだ受け付けない書き方の置き換えだけ:

- ポインタ配列の初期化子 1 か所
  (`dotav` を代入で組む)
- 静的関数ポインタの直接呼び出し 2 か所
  (`(*printfcn)(&d)` の形)
- 複合代入の部分式 1 か所、コンマ演算子
  3 か所 (文を分ける)
- `ls.h` / `extern.h` にインクルードガードと
  `SMALL` 定義 (mbsprint のバイト版を使う)
- `f_nonprint` の初期化と自己代入
  (未代入検査への手当て)

足りない分は libc 側へ足した: 薄いヘッダ
(pwd.h / grp.h / time.h / sys/ioctl.h)、
isprint、isatty、getuid (1000)、getbsize
(512 固定)、strmode、名前の引きの固定表
(0 は root、1000 は user)、reallocarray、
モードビットと型定義、struct stat の
st_flags と時刻の組、pledge / getenv /
ioctl / readlink の仮実装、time 系の最小実体。

## 割り切り (段0)

- 所有者名は合成 (固定表)、日付は粗い
  (壁時計と暦変換は段1)
- 端末幅は既定値 (ioctl は仮実装)
- シンボリックリンクは無い
- fts は fts_open で木を全部作る。
  `ls /` の重さは実測して、必要なら
  遅延構築を入れる

## 版選択の記録

対象は bin/ls の ls.c v1.57 (2026-01-28) ほか。
選んだ理由の明示的な記録は無い (推測: 段 0 として当時取得した版)。SMALL 定義で mbsprint のバイト版を使っており、
ロケール実体化で本物化が試せる。壁時計・端末幅・symlink は未解消。方針と棚卸しは doc/ports.md。
