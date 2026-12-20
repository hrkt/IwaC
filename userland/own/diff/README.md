# diff -- 2ファイルの差分表示

主成果物は libc の核 (`libc/diffseq.h` /
`libc/diffseq.c`、man diffseq) で、この
コマンドは核の利用者であり副産物。
薄く保ち、厚い機能は自作で追いかけない。
厚い機能が欲しくなったら BSD 系の移植で
試す。

## ビルド

```
./iwac -I libc userland/own/diff/diff.c \
  libc/diffseq.c libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/errno.c libc/err.c libc/getopt.c \
  libc/locale.c libc/stat.c libc/malloc.c \
  libc/file.c libc/kosaba_io.c > diff.elf
```

## 使い方

```
diff file1 file2      # normal 形式
diff -u file1 file2   # unified 形式
diff -q file1 file2   # 違うかどうかだけ
cat file1 | diff - file2
diff dir file         # dir/file と比べる
```

オプションは `-a -q -u -U n -L label` のみ。
再帰 (`-r`) や context 形式は段1以降。
割り切りは man diff を参照。
