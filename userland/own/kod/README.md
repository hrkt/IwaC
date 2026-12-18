# kod -- 自前実装のバイト列ダンプ

POSIX の od の範囲を目安に書いた自前実装。
od 本体は OpenBSD 版 (userland/ports/od/) に
差し替えたので、こちらは kod として残す。

## ビルド

```
./iwac -I libc userland/own/kod/kod.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/kosaba_io.c > kod.elf
```

## BSD 版 od との違い

- 形式は -t の a / c / d / o / u / x と
  大きさ 1/2/4/8、-A / -j / -N / -v / -w と
  旧形式 -b -c -d -o -s -x だけ。
  BSD 版にある -a -B -D -e -F -f -H -h -I -i
  -L -l -O -X や、末尾の offset 引数、
  hexdump 書式は無い
- アドレスの桁数や空白の置き方が BSD 版と
  少し違う (自前版は -A x で 6 桁、BSD 版は
  7 桁)
- 浮動小数点形式 (-t f) はどちらも表示
  できない (libc printf の %f 未対応)
