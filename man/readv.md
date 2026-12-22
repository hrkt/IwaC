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
実体は KosabaOS のシステムコール
readv = 68 / writev = 69 で、カーネルが
1 回でまとめて処理する (OS 0.4.0 以降)。
`libc/uio.c` は検証だけをして 1 回呼ぶ。

## 振る舞い

- バッファは `iov` の並びの順に埋める / 出す。
  長さ 0 のバッファは飛ばす
- 戻り値は読み書きしたバイト数の合計。
  失敗は -1 で `errno` を付ける。シグナルで
  打ち切られたら `EINTR`、それ以外の失敗は
  `EIO` (read / write と同じ写し方)
- `iovcnt` が負、または `IOV_MAX` (1024、
  `limits.h`) を超える、合計が `SSIZE_MAX` を
  超える、長さ > 0 で `iov_base` が NULL の
  場合は -1 で `errno = EINVAL`。この検証は
  libc 側で先に行う。不正なバッファは
  カーネル側でも転送前に全部検証される
- `iovcnt` が 0、または合計長が 0 のときは
  待たずに 0 を返す。ただし fd が不正、または
  向きが合わない (読み専用 fd への writev 等)
  ときは -1 になる

## 原子性と相手ごとの割り切り

- パイプへの `writev` は合計 4096 バイト以下
  なら原子性が保証され、全部入るまで待つ。
  4096 バイトを超えると部分書き込みで
  割り込まれることがある
- コンソール出力への `writev` も原子性が
  保証される
- パイプからの `readv` は、ある分だけを
  返して待たない
- コンソールからの `readv` は 1 回で最大
  256 バイトまで
- `/dev/null` への `writev` は合計を返し、
  `/dev/null` からの `readv` は 0 (EOF)。
  `/dev/zero` からの `readv` は 0 で埋めて
  合計を返す

## POSIX 準拠と割り切り

POSIX の `readv` / `writev` に準拠する形で
書いた。割り切りは次のとおり。

- 原子性の保証は上記の範囲 (パイプ合計
  4096 バイト以下とコンソール出力) だけ。
  それ以外は部分書き込みがあり得る
- 旧カーネル (システムコール 68 / 69 が
  未定義) へのフォールバックは無い。
  旧カーネルでは -1 で `errno = EIO` になる。
  read / write の繰り返しへ戻す互換より、
  原子性の約束が黙って消えない単純さを
  取った
- 引数の `iov` は POSIX では `const` 付きだが、
  ここでは付けていない
- 戻り値の型は `ssize_t` と同じ `long` と
  書いている (`unistd.h` の `read` / `write`
  と同じ書き方)
