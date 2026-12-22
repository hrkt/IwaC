/* sys/uio.h -- 分散・集合入出力 (readv / writev)
 *
 * POSIX の readv / writev。複数のバッファを
 * 1 回の呼び出しで読み書きする口で、Berkeley DB
 * 1.85 の rec_close.c が include するのが入口
 * (doc/bdb-probe.md)。実体は libc/uio.c の検証と
 * KosabaOS システムコール readv = 68 /
 * writev = 69 (libc/kosaba_io.c) で、カーネルが
 * 1 回でまとめて処理する。割り切りは
 * man/readv.md 参照。
 */
#ifndef SYS_UIO_H
#define SYS_UIO_H

#include <stddef.h>
#include <sys/types.h>

/* 1 つのバッファの指定。iov_len はバイト数 */
struct iovec {
    void *iov_base;
    size_t iov_len;
};

/* iovcnt の上限 (limits.h の IOV_MAX と同じ値。
 * POSIX は limits.h 側に置く) */
#define IOV_MAX 1024

/* ssize_t は unistd.h と同じ long。sys/types.h
 * 経由では来ないのでここで宣言する形は取らず、
 * 戻り値は long と書く (unistd.h の read / write
 * と同じ書き方) */
long readv(int fd, struct iovec *iov, int iovcnt);
long writev(int fd, struct iovec *iov, int iovcnt);

#endif
