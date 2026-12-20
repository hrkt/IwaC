# tail (OpenBSD 移植)

OpenBSD の usr.bin/tail の移植。wc / cat / head と
同じ流儀で、本体は元の形のままにし、足りない
言語機能と libc の小物をこちら側に足した。

取り込んだ版:

- tail.c rev 1.16 (2008)
- forward.c rev 1.12 (2001)
- reverse.c rev 1.10 (2001)
- read.c rev 1.8 (2006)
- misc.c rev 1.5 (2003)
- extern.h rev 1.7 (2002)

新しい版 (rev 1.24、2022) は kqueue で複数
ファイルを追う形になっていて重いため、時代の
版を選んだ。ライセンスは各ファイルの冒頭に
残してある (BSD 3 条項)。

元ソースとの差分は、K&R 形式の関数定義 7 つと
misc.c の 2 つを ANSI 形式のプロトタイプに
書き換えたことだけ。iwac が K&R 形式の定義を
受け付けないため。本体の中身は元のまま。

足したもの:

- 言語: 関数マクロ (doc/function-macros.md)、
  `#if` の単純な形、空文 `;`、register の読み飛ばし、
  `typedef struct bf { ... } BF;`、名前のない
  struct 型、メンバへの複合代入 (`tl->len += x`)、
  `*p++ = ch;`、空の switch case 文、
  空のループ本体 `while (...);`、隣り合う文字列
  リテラルの連結、同名の変数が関数名を隠す形、
  ファイル範囲の static がファイルごとに分かれる形、
  for の更新が複数あるとき continue が先頭の
  更新へ飛ぶ修正
- libc: sys/cdefs.h (`__P`)、sys/types.h、
  sys/event.h (kqueue の受け口。実体は無く、
  ENOSYS を返して sleep 経路へ落ちる)、
  sys/limits.h、strlcpy / strlcat、sleep、
  rewind、ファイルの mmap (読み込んで写す形)、
  S_ISREG 等と MAX / MIN の関数マクロ化

ビルド例:

```
iwac -I libc userland/ports/tail/tail.c \
  userland/ports/tail/forward.c userland/ports/tail/reverse.c \
  userland/ports/tail/read.c userland/ports/tail/misc.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/kosaba_io.c > tail.elf
```

## 版選択の記録

対象は usr.bin/tail 一式、tail.c v1.16 (2008)
 ほか。新しい版 (rev 1.24、2022) は kqueue で複数ファイルを追う形で重いため時代の版を選んだ (記録あり)
。kqueue の実体は無く、最新版への上げ直しはまだ重い。方針と棚卸しは doc/ports.md。
