/* uio.c -- readv / writev (分散・集合入出力)
 *
 * POSIX の readv / writev を、read / write の
 * 繰り返しとして自前実装する。OS 側に 1 回で
 * まとめる口は無いので、原子性 (途中で他の
 * 書き込みが割り込まないこと) は約束しない。
 * 割り切りは man/readv.md に書く。
 *
 * 進み方の約束 (POSIX の読み方に寄せる):
 * - バッファは並びの順に埋める / 出す。
 *   長さ 0 のバッファは飛ばす
 * - 途中で短く読めた / 書けた (EOF や部分書き)
 *   ら、そこで止めて合計を返す
 * - 途中で失敗したら、既に進んだ分があれば
 *   その合計を返し、無ければ -1 と errno
 * - iovcnt が負、または IOV_MAX を超える、
 *   合計が SSIZE_MAX を超える場合は EINVAL
 */
#include <sys/uio.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>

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
    long total;
    long done;
    int i;
    total = uio_total(iov, iovcnt);
    if (total < 0)
        return -1;
    done = 0;
    for (i = 0; i < iovcnt; i++) {
        long n;
        if (iov[i].iov_len == 0)
            continue;
        n = read(fd, iov[i].iov_base, iov[i].iov_len);
        if (n < 0) {
            if (done > 0)
                return done;
            return -1;  /* errno は read が付けた */
        }
        done = done + n;
        if ((size_t)n < iov[i].iov_len)
            break;  /* EOF。次のバッファへ進まない */
    }
    return done;
}

long writev(int fd, struct iovec *iov, int iovcnt) {
    long total;
    long done;
    int i;
    total = uio_total(iov, iovcnt);
    if (total < 0)
        return -1;
    done = 0;
    for (i = 0; i < iovcnt; i++) {
        long n;
        long off;
        if (iov[i].iov_len == 0)
            continue;
        /* 1 つのバッファの中でも、短く書けたら
         * 残りを書き直す。進まなくなったら止める */
        off = 0;
        while ((size_t)off < iov[i].iov_len) {
            n = write(fd, (char *)iov[i].iov_base + off,
                      iov[i].iov_len - (size_t)off);
            if (n < 0) {
                if (done > 0)
                    return done;
                return -1;
            }
            if (n == 0)
                return done;
            off = off + n;
            done = done + n;
        }
    }
    return done;
}
