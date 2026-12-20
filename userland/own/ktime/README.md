# ktime -- コマンドの実時間を測る (自作)

本物の time は fork + exec + wait4 +
getrusage 前提で KosabaOS に無いので、
job_run / job_wait と uptime で組んだ
自作版。命名は k = 自作別実装。

## ビルド

```
./iwac -I libc userland/own/ktime/ktime.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/env.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/time.c \
  libc/kosaba_io.c > ktime.elf
```

## 使い方

```
ktime ls /usr/bin
ktime -p wc file
```

実時間だけを測る。ユーザー時間と
システム時間は OS に計測が無いので
0.00 と出す。終了ステータスは子の
ものをそのまま返す (起動できなければ
127、保護違反など負のステータスは
表示して 1)。

コマンド解決は Nish を真似る: 名前に /
があればそのまま、無ければ cwd、/bin、
/usr/bin、/mnt/sd の順に名前そのまま
と名前.elf を試す。実行ビットの確認は
OS 側に任せる点が Nish と違う。

引数は空白でつないで渡すので、空白を
含む引数は渡せない (OS の入口の約束)。
上限は 511 バイト・16 要素。
