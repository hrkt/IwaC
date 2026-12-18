# clock_gettime(3)

## 名前

clock_gettime - 経過時間を測る時計を読む

## 書式

```
#include <time.h>

int clock_gettime(int clk_id, struct timespec *tp);
```

## 説明

`CLOCK_MONOTONIC` のとき、起動以来の
経過時間を `tp` へ入れて 0 を返す。
実体は OS の uptime (syscall 31、起動
以来のミリ秒) で、分解能は 1ms。
`tv_nsec` はミリ秒の端数 x 1000000。

## 戻り値

成功で 0、失敗で -1 と errno。

## 準拠

POSIX の clock_gettime の部分集合。
壁時計が無いので `CLOCK_REALTIME` は
EINVAL で失敗する。clock_settime、
clock_getres は無い。
