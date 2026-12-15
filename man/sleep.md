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

戻り値は常に 0。シグナルが無いため、途中で
起こされることはない。

## Standards

POSIX の sleep に準拠する。ただし POSIX の
「眠り残しの秒数を返す」形は、シグナルが
無いため常に 0 になる。
