# mv -- OpenBSD mv の移植

OpenBSD の bin/mv (mv.c + cp.c + rm.c、
1,177行) を元の形のまま持ってきたもの。
ライセンスはファイル冒頭の BSD ライセンスの
まま。cp.c / rm.c は mv が内蔵する単体版で、
通常ファイルは rename、ディレクトリは
内蔵 cp + rm で移す形が元の作り。

OS に rename の口が無いので、libc の rename
が通常ファイルをコピー+unlink し、
ディレクトリには EXDEV を返す。そのため
本体は元の経路のまま動く (man/mv.md 参照)。

## ビルド

```
./iwac -I libc -I userland/ports/mv \
  userland/ports/mv/mv.c \
  userland/ports/mv/cp.c \
  userland/ports/mv/rm.c \
  libc/stdio.c libc/fmt_float.c libc/string.c \
  libc/stdlib.c libc/ctype.c libc/errno.c \
  libc/err.c libc/getopt.c libc/locale.c \
  libc/stat.c libc/malloc.c libc/file.c \
  libc/dirent.c libc/fts.c libc/util.c \
  libc/kosaba_io.c > mv.elf
```

## 元ソースとの差分

言語制限の回避のみ:

- mv.c: `*endp++ = '/'` を代入と増分に分けた
- mv.c: PATH_MAX 配列2つを static にした
  (スタックが 4KB しかなく、入れ子で
  溢れるため)
- cp.c: cp 移植と同じ形 (構造体初期化子を
  外す、`(*to.p_end) = ...`、
  `curr->fts_path + base`、波括弧の追加)
- cp.c: static な usage が mv.c の usage と
  衝突するので cp_usage に改名した
- rm.c: 差分なし

不足分は libc 側へ足した (rename / access /
realpath / unlink / rmdir 等の file.c、
warnc / errc、sys/mount.h、sys/wait.h)。
libc 0.7.0。

## 版選択の記録

対象は bin/mv の mv.c v1.47 (2021)、内蔵 cp.c v1.11 (2024)
、rm.c v1.11 (2016)。選んだ理由の明示的な記録は無い (推測: cp 束として当時取得した版)
。rename の口が無く libc のコピー+unlink で受けており、
rename syscall 化の判断と連動する。方針と棚卸しは doc/ports.md。
