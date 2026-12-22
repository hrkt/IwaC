/* uio.c -- readv / writev (分散・集合入出力)
 *
 * POSIX の readv / writev。実体は KosabaOS の
 * システムコール readv = 68 / writev = 69 で、
 * カーネルが 1 回でまとめて処理する
 * (OS 0.4.0、KosabaOS main 790e022)。
 * syscall3 を直接書くのは libc/kosaba_io.c の
 * kosaba_readv / kosaba_writev だけにして、
 * ここは検証と 1 回の呼び出しに徹する
 * (fd の世界は kosaba_io.c、という既存の
 * 分け方。テストでは相手を差し替えられる)。
 *
 * ここで残す検証 (uio_total):
 * - iovcnt が負、または IOV_MAX を超える
 * - iovcnt > 0 で iov が NULL
 * - 長さ > 0 で iov_base が NULL
 * - 合計が SSIZE_MAX を超える
 * いずれも EINVAL。カーネル側も不正バッファは
 * 転送前に全部検証するが、EINVAL と他の失敗を
 * 区別できるよう libc 側でも見る。
 *
 * 旧カーネル (68 / 69 未定義) への
 * フォールバックは入れない。旧カーネルでは
 * -1 / EIO になる。read / write の繰り返しへ
 * 戻す互換より、原子性の約束が黙って消えない
 * 単純さを取る判断 (2026-12-23)。
 *
 * 振る舞いの詳細と割り切りは man/readv.md。
 */
#include <sys/uio.h>
#include <errno.h>
#include <limits.h>
#include <kosaba.h>

/* 合計の検査。問題なければ合計、駄目なら -1 */
static long uio_total(struct iovec *iov, int iovcnt) {
    long total;
    int i;
    if (iovcnt < 0 || iovcnt > IOV_MAX) {
        errno = EINVAL;
        return -1;
    }
    if (iovcnt > 0 && iov == 0) {
        errno = EINVAL;
        return -1;
    }
    total = 0;
    for (i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len > 0 && iov[i].iov_base == 0) {
            errno = EINVAL;
            return -1;
        }
        if ((long)iov[i].iov_len > SSIZE_MAX - total) {
            errno = EINVAL;
            return -1;
        }
        total = total + (long)iov[i].iov_len;
    }
    return total;
}

long readv(int fd, struct iovec *iov, int iovcnt) {
    if (uio_total(iov, iovcnt) < 0)
        return -1;
    return kosaba_readv(fd, iov, iovcnt);
}

long writev(int fd, struct iovec *iov, int iovcnt) {
    if (uio_total(iov, iovcnt) < 0)
        return -1;
    return kosaba_writev(fd, iov, iovcnt);
}
