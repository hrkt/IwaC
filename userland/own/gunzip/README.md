# gzip / gunzip / zcat -- gzip 形式の圧縮・伸長

主成果物は libc の核 (`libc/deflate.h` /
`libc/deflate.c`、man deflate) で、この
コマンドは核の最初の利用者であり副産物。
薄く保ち、本家 gzip の厚い機能は自作で
追いかけない。厚い機能が欲しくなったら
BSD 系の移植で試す。

## ビルド

```
./iwac --caps big -I libc userland/own/gunzip/gunzip.c \
  libc/deflate.c libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/errno.c libc/err.c libc/getopt.c \
  libc/locale.c libc/stat.c libc/malloc.c \
  libc/file.c libc/kosaba_io.c > gunzip.elf
```

核とコマンドを合わせた翻訳単位が既定の
ノード数上限を超えるため、--caps big で
組む (実測)。

gzip / zcat は同じ ELF の複製配置で、argv[0] で
切り替える。圧縮は固定 Huffman ブロックと
無圧縮ブロックの逃げ道だけ (段1) で、圧縮率は
追い込んでいない。調整点は核側 (man deflate)。

## 使い方

```
gzip file             # file.gz を作り、file を消す
gunzip file.gz        # file を作り、file.gz を消す
gunzip -k file.gz     # 元を残す
zcat file.gz | wc     # 標準出力へ
cat file.gz | gunzip  # 標準入力から
gunzip -t file.gz     # 検査のみ
```

オプションは `-c -d -f -k -t` のみ。
割り切りは man gunzip を参照。
