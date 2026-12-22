# readv / writev

分散・集合入出力。複数のバッファを 1 回の
呼び出しで読み書きする。

```c
#include <sys/uio.h>

struct iovec {
    void *iov_base;
    size_t iov_len;
};

long readv(int fd, struct iovec *iov, int iovcnt);
long writev(int fd, struct iovec *iov, int iovcnt);
```

使うプログラムはリンクに `libc/uio.c` を足す。

## 振る舞い

- バッファは `iov` の並びの順に埋める / 出す。
  長さ 0 のバッファは飛ばす
- 戻り値は読み書きしたバイト数の合計。
  `readv` が EOF に当たったら、そこで止めて
  合計を返す (次のバッファは触らない)
- 途中で失敗したら、既に進んだ分があれば
  その合計を返し、無ければ -1 を返して
  `errno` を付ける
- `iovcnt` が負、または `IOV_MAX` (1024、
  `limits.h`) を超える、合計が `SSIZE_MAX` を
  超える場合は -1 で `errno = EINVAL`

## POSIX 準拠と割り切り

POSIX の `readv` / `writev` に準拠する形で
書いた。割り切りは次のとおり。

- 実体は `read` / `write` の繰り返しで、
  OS 側に 1 回でまとめる口は無い。そのため
  原子性 (途中で他の書き込みが割り込まない
  こと) は約束しない。パイプや端末への
  `writev` でも、バッファごとに分かれて
  出ることがある
- 引数の `iov` は POSIX では `const` 付きだが、
  ここでは付けていない
- 戻り値の型は `ssize_t` と同じ `long` と
  書いている (`unistd.h` の `read` / `write`
  と同じ書き方)
