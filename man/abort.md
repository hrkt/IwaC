# abort(3)

## 名前

abort - 異常終了する

## 書式

```c
#include <stdlib.h>

void abort(void);
```

実体は libc/abort.c。リンクに abort.c と
signal.c、kosaba_io.c が要る。

## 説明

SIGABRT (6) を上げ、戻ってきても終了する
(C17 7.22.4.1)。KosabaOS のシグナルは
SIGINT / SIGKILL / SIGTERM の3種だけで
SIGABRT が無いので、raise は失敗し、最後は
_exit(128 + SIGABRT) で終わる。終了
ステータスの 128 + 番号はシェルの慣習。
ストリームの掃き出しはしない (C17 でも
実装定義)。OS に SIGABRT が入れば raise が
効く形にしてある。

Berkeley DB 1.85 が内部の矛盾で呼ぶ。

## 準拠

C17 の形。未準拠・割り切り:

- SIGABRT の実体が OS に無く、捕捉は
  できない (man/signal.md)
