# fgrep -- 固定文字列検索

grep -F 相当。正規表現は扱わず、パターンは
文字列そのものとして探す。自前実装で、
POSIX の fgrep の範囲を目安にした。

## ビルド

```
./iwac -I libc userland/own/fgrep/fgrep.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/getline.c \
  libc/kosaba_io.c > fgrep.elf
```

## 使い方

```
ls | fgrep txt
fgrep -i -n pattern file ...
fgrep -e foo -e bar file
fgrep -f patterns.txt file
```

オプションは -c -e -f -i -l -n -q -s -v -x。
終了ステータスは当たれば 0、当たらなければ 1、
エラーは 2。

正規表現版 grep は、libc に regex が入った
ときに別途考える。
