# open(2)

## 名前

open - ファイルを開く

## 書式

```c
#include <fcntl.h>

int open(char *path, int flags, ...);
```

実体は libc/kosaba_io.c。

## 説明

flags のアクセスモードは O_RDONLY / O_WRONLY /
O_RDWR で、O_ACCMODE で取り出せる (POSIX)。
O_CREAT のとき第3引数に mode を渡す。
新規作成のときだけ mode を umask で落として
付ける。

O_CREAT | O_EXCL は、ファイルが既にあれば
失敗して errno = EEXIST になる (POSIX)。
ただし存在確認と作成の間に原子性は無い。
OS に「無ければ作る」を1回でやる口が無い
ためで、競合する相手がいる場合は保証に
ならない。

O_SHLOCK / O_EXLOCK (BSD 拡張、開くときの
ファイルロック) は、KosabaOS に flock 相当が
無いので、指定すると errno = ENOSYS で
失敗する。黙って無視するとロックの約束が
消えるためである。Berkeley DB 1.85 の
dbopen はこの名前を flags の検証に使う。

## 準拠

POSIX の形。未準拠・割り切り:

- O_EXCL の原子性が無い (上記)
- O_SHLOCK / O_EXLOCK は ENOSYS
- 失敗の errno は大まかな割り当て
  (開けない場合は ENOENT 等)
