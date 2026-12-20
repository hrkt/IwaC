# patch -- パッチ適用

主成果物は libc の核 (`libc/patchcore.h` /
`libc/patchcore.c`、man patchcore) で、この
コマンドは核の利用者であり副産物。
薄く保ち、厚い機能は自作で追いかけない。
厚い機能が欲しくなったら BSD 系の移植で
試す。

## ビルド

```
./iwac --caps big -I libc \
  userland/own/patch/patch.c \
  libc/patchcore.c libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/errno.c libc/err.c libc/getopt.c \
  libc/locale.c libc/stat.c libc/malloc.c \
  libc/file.c libc/kosaba_io.c > patch.elf
```

## 使い方

```
diff -u old new | patch file
patch -p1 < change.patch
patch -p1 -R < change.patch   # 逆適用
patch -p1 --dry-run < change.patch
```

オプションは `-b -C -d -f -i -N -n -o -p -r
-R -s -u` と `--dry-run`。context / ed 形式は
段1以降・移植側の範囲。割り切りは man patch
を参照。
