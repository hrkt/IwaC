# getpid(2) / getppid(2)

## 名前

getpid - 自分のプロセス ID を得る
getppid - 親のプロセス ID を得る

## 書式

```c
#include <unistd.h>

pid_t getpid(void);
pid_t getppid(void);
```

実体は libc/kosaba_io.c (syscall 83 への
写し)。

## 説明

getpid は自分の PID、getppid は親の PID を
返す。失敗しない。

KosabaOS の PID は単調増加で、再利用しない。
起動時の割り当ては getty=1、clock=2、
vtcon=3、Nish=4。

kill の対象指定にはこの PID を使う
(signal.md 参照)。

## 準拠

POSIX の getpid / getppid に準拠する形の
独自実装。割り切り:

- プロセスグループやセッションの実体は
  無いので、getpgrp / getsid 等は無い
