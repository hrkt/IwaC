# kill -- OpenBSD kill の移植

OpenBSD の bin/kill を元の形のまま持ってきた
もの。ライセンスはファイル冒頭の BSD
ライセンスのまま。

対象は PID (KosabaOS の PID は単調増加で
再利用しない。getty=1、clock=2、vtcon=3、
Nish=4)。Nish 内蔵の方は nikill で、素の
数字は PID、%N はジョブ番号。素の kill は
この外部版が解決される。

## ビルド

```
./iwac -I libc -I userland/ports/kill \
  userland/ports/kill/kill.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/signal.c \
  libc/kosaba_io.c > kill.elf
```

## 元ソースとの差分

言語制限の回避と、シグナルが3種
(SIGINT / SIGKILL / SIGTERM) しか無いことへの
追随のみ:

- strcasecmp の宣言のため strings.h を追加
- コンマ演算子 `argc--, argv++` を文に分けた
  (条件付きの所は波括弧で囲んだ)
- `**argv` を `(*argv)[0]` に、`++*argv` を
  `*argv = *argv + 1` に
- (void) キャスト文を外した
- sys_signame は実在する3種だけ名前を持ち
  他は NULL (libc/signal.c) ので、名前引きと
  一覧表示に NULL の確認を足した。
  `kill -l` は `INT KILL TERM` と出る

不足分は libc 側へ足した (signal / kill /
raise、sig_take_pending、sys_signame、
EINTR / ESRCH)。
libc 0.5.0。

## 版選択の記録

対象は bin/kill の kill.c v1.15 (2025-04-24)
。選んだ理由の明示的な記録は無い (推測: シグナル実装に合わせて当時取得した版)
。シグナル 3 種のみは OS 側の制約。方針と棚卸しは doc/ports.md。
