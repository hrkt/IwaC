# tar -- tar アーカイブの作成・一覧・展開

主成果物は libc の核 (`libc/tarcore.h` /
`libc/tarcore.c`、man tarcore) で、この
コマンドは核の利用者であり副産物。
薄く保ち、厚い機能は自作で追いかけない。
厚い機能が欲しくなったら BSD 系の移植で
試す。

gzip 連携は外部プロセスではなく、tar 核と
gzip 核 (`libc/deflate.c`) をライブラリの
中で直接つなぐ BSD 系の形。

## ビルド

```
./iwac --caps big -I libc \
  userland/own/tar/tar.c \
  libc/tarcore.c libc/deflate.c \
  libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/malloc.c libc/file.c libc/kosaba_io.c \
  libc/dirent.c > tar.elf
```

リンクする libc の並びは、構造体メンバの
合計上限 (iwac) に当たらないよう、必要な
ものだけに絞ってある。err / getopt / locale /
stat 等を足すと上限を超える。

## 使い方

```
tar czf backup.tgz -C dir .
tar tzf backup.tgz
tar xzf backup.tgz -C out
tar cf - file | tar xf - -C out
```

オプションは `c t x v z f C`。モード文字
形式とハイフン形式の両方を受ける。
割り切りと展開の安全規則は man tar を参照。
