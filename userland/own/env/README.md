# env / printenv -- 環境の表示と変更つき起動 (自作)

主成果物は libc の environ 一族
(`libc/env.c`、man getenv) で、このコマンドは
その利用者であり副産物。薄く保ち、本家 env の
厚い機能は自作で追いかけない。

名前は素の env / printenv で、「素の名前 =
本物の移植」の約束の例外である。dc / bc /
gzip / diff / patch / tar と同じく、
インターフェース互換の薄い自作だからである。
printenv は同じ ELF の複製配置で、argv[0] で
切り替える。

## ビルド

```
./iwac -I libc userland/own/env/env.c \
  libc/env.c libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/errno.c libc/err.c libc/getopt.c \
  libc/locale.c libc/stat.c libc/malloc.c \
  libc/kosaba_io.c > env.elf
```

## 使い方

```
env                       # 環境を全部表示
env FOO=bar env           # 変えて起動
env -i FOO=bar env        # 空から始める
env -u LANG env           # 1つ消して起動
printenv                  # 環境を全部表示
printenv HOME             # 値だけ表示
```

コマンド解決は Nish と同じ固定順序
(cwd、/bin、/usr/bin、/mnt/sd)。PATH による
検索は段2。割り切りは man env を参照。
