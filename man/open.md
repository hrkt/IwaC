# open(2)

## 名前

open - ファイルを開く

## 書式

```c
#include <fcntl.h>

int open(char *path, int flags, ...);
```

実体は libc/kosaba_io.c で、カーネルの
open_ex (syscall 86) への写しである
(2026-12-26)。正本は KosabaOS の
doc/syscalls.md「ファイル管理の続き 2」。

## 説明

flags のアクセスモードは O_RDONLY / O_WRONLY /
O_RDWR で、O_ACCMODE で取り出せる (POSIX)。
O_CREAT のとき第3引数に mode を渡す。
新規作成のときだけ、mode の下位9ビットを
umask で落として付ける。既存ファイルの
mode は変えない。

O_CREAT | O_EXCL は、ファイルが既にあれば
失敗して errno = EEXIST になる (POSIX)。
存在確認と作成は open_ex の1回の中で
完結するので、競合する相手がいても
原子性がある。

O_SHLOCK / O_EXLOCK (BSD 拡張、開くときの
ファイルロック) は、開くのと同時に共有 /
排他ロックを取る。O_NONBLOCK と一緒の
とき、ロックが競合すれば待たずに
errno = EWOULDBLOCK で失敗する。待つ形では、
待ち中のシグナルで EINTR、死活検出で
EDEADLK になることがある。ロックの
約束は flock(2) と同じ (man/flock.md)。
Berkeley DB 1.85 の dbopen が使う。

O_TRUNC は開くときに中身を空にし、
O_APPEND は書き込みを末尾へ寄せる。

失敗の errno はカーネルが分けて返す:
ENOENT (無い)、ENOTDIR、EEXIST、EISDIR、
EROFS (読み専用マウント)、EINVAL (旗が
不正)、EMFILE、ENOMEM、EFAULT、
ENAMETOOLONG、EIO、EWOULDBLOCK、EINTR、
EDEADLK など。デバイスはアクセス方式だけを
受け、他の旗は EINVAL になる (O_NONBLOCK
単独は無効として受け付ける)。

## 準拠

POSIX の形。O_SHLOCK / O_EXLOCK は
BSD 拡張。未準拠・割り切り:

- 写し先の無い旗 (O_NOFOLLOW 等) は
  黙って落とさず EINVAL で失敗する
- mode の特殊ビット (setuid 等) は
  渡らない (下位9ビットだけ)
- 旧カーネル (86 が無い) への
  フォールバックは無い。ロックと
  O_EXCL の原子性の約束を黙って
  落とさないため
