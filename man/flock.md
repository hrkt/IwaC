# flock(2)

## 名前

flock - 開いたファイルに助言ロックを掛ける

## 書式

```c
#include <sys/file.h>

int flock(int fd, int operation);
```

実体は libc/file.c で、カーネルの flock
(syscall 87) への写しである (2026-12-26)。
リンクには libc/file.c と libc/kosaba_io.c が
要る。正本は KosabaOS の doc/syscalls.md
「ファイル管理の続き 2」。

## 説明

operation は LOCK_SH (共有ロック)、
LOCK_EX (排他ロック)、LOCK_UN (解除) の
どれかで、LOCK_NB を足すと競合時に
待たない。共有ロック同士は両立し、
排他ロックは他のロックと両立しない。

成功で 0、失敗で -1 を返し、errno が入る。
競合して待たない形では EWOULDBLOCK
(EAGAIN と同じ値)、待ち中のシグナルでは
EINTR、死活検出では EDEADLK になる。

open の O_SHLOCK / O_EXLOCK は、開くのと
同時に同じロックを取る形である
(man/open.md)。Berkeley DB 1.85 の
dbopen が使う。

## 準拠

BSD の flock(2) の形。POSIX には無い。
未準拠・割り切り:

- 旧カーネル (87 が無い) への
  フォールバックは無い。ロックの約束を
  黙って落とさないため
