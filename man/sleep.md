# sleep - 秒単位で眠る

## Synopsis

```c
#include <unistd.h>

unsigned int sleep(unsigned int seconds);
```

## Description

sleep は seconds 秒だけ実行を止める。
KosabaOS の sleep_ms システムコールで実装
してある。

通常は 0 を返す。捕捉したシグナルで中断
されたときは要求秒数を返し、errno に EINTR
が入る (man/signal.md)。

## Standards

POSIX の sleep に準拠する。ただし中断時の
「眠り残しの秒数」は分からないので、要求
秒数をそのまま返す。
