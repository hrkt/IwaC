# mkstemp(3)

## 名前

mkstemp - 一時ファイルを作って開く

## 書式

```c
#include <stdlib.h>

int mkstemp(char *template);
```

実体は libc/file.c。

## 説明

template の末尾の `XXXXXX` を、他と重ならない
名前に置き換えてファイルを作り、読み書き用に
開いた fd を返す。置き換えた名前は template
に残る。モードは 0600。

名前は乱数から作り、`O_CREAT | O_EXCL` で
開く。既にあれば名前を変えて繰り返す
(最大100回)。

成功で fd、失敗で -1 を返し、errno が入る。
template が NULL、または末尾が `XXXXXX` で
ないときは EINVAL。失敗したときの template
の中身は不定。

Berkeley DB 1.85 が、シグナルを止めた状態で
一時ファイルを作ってすぐ unlink する形で
使う (man/sigprocmask.md)。

## 準拠

POSIX の mkstemp の形に合わせた独自実装。
準拠していない部分:

- `O_EXCL` の原子性が無い (man/open.md)。
  存在確認と作成の間に割り込まれると、
  既存ファイルを空にして開く可能性がある。
  競合相手がいない通常の使い方では問題に
  ならない
- 名前の乱数は arc4random_buf の簡易なもの
  で、暗号用途の強さは無い
- mkostemp、mkdtemp、mktemp は無い
