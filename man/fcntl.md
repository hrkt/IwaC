# fcntl(2)

## 名前

fcntl - ファイル記述子の制御

## 書式

```c
#include <fcntl.h>

int fcntl(int fd, int cmd, ...);
```

実体は libc/kosaba_io.c。

## 説明

F_GETFD は FD_CLOEXEC の状態を返し、
F_SETFD は第3引数の FD_CLOEXEC を設定する
(POSIX)。状態は libc の表で持ち、open が
返した fd は 0 から始まり、close で消える。

子起動 (exec 系) で実際に fd を閉じるかは
OS 側の対応待ちで、現時点では表の往復だけが
成り立つ。Berkeley DB 1.85 は開いた fd に
F_SETFD で FD_CLOEXEC を付ける。

F_GETFL / F_SETFL 等の他のコマンドは実体が
無く、errno = ENOSYS で -1 を返す。
fd が範囲外 (0 未満、256 以上) なら
errno = EBADF。

## 準拠

POSIX の形。未準拠・割り切り:

- FD_CLOEXEC の実効 (子起動で閉じる) は
  OS 対応待ち
- F_GETFL / F_SETFL と fcntl 経由の
  ロック (F_SETLK 等) は ENOSYS。
  ファイルロック自体は flock と open の
  O_SHLOCK / O_EXLOCK にある
  (man/flock.md、man/open.md)
