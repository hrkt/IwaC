/* kosaba_io.c -- libc の KosabaOS への受け口
 * (設計は doc/libc.md)
 *
 * fd の世界をシステムコールへつなぐ:
 *   read   -> 5
 *   write  -> 10 (fd 1/2 は OS がコンソールへ
 *             振り分ける。stderr 設計段1)
 *   open   -> 4 (O_CREAT のときは create の 9)
 *   close  -> 6
 *   lseek  -> 17
 *   _exit  -> 3
 *   mmap   -> 24 (匿名・private のみ)
 *   munmap -> 25
 *
 * OS は失敗を -1 で返すだけで理由を分けない
 * ので、errno は呼び出しの種類から大まかに
 * 割り当てる (open 失敗は ENOENT 等)。
 *
 * kosaba_rt.c の write (fd=1 がファイルになる
 * iwac 本体専用の約束) とは別物。libc を使う
 * プログラムは rt ではなくこちらをリンクする。
 */
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

long write(int fd, void *buf, size_t count) {
    long n;
    n = syscall3(10, fd, buf, count);
    if (n < 0)
        errno = EIO;
    return n;
}

long read(int fd, void *buf, size_t count) {
    long n;
    n = syscall3(5, fd, buf, count);
    if (n < 0)
        errno = EIO;
    return n;
}

int open(char *path, int flags) {
    int fd;
    if (flags & O_CREAT) {
        /* create は同名があれば空にする。
         * O_APPEND のときは開いて末尾へ寄せる
         * (既存の中身は消えてしまう。OS に
         * 追記専用の口が無いための割り切り) */
        fd = syscall3(9, path, 0, 0);
        if (fd >= 0 && (flags & O_APPEND))
            syscall3(17, fd, 0, 2);
    } else {
        fd = syscall3(4, path, 0, 0);
    }
    if (fd < 0)
        errno = ENOENT;
    return fd;
}

int close(int fd) {
    int r;
    r = syscall3(6, fd, 0, 0);
    if (r < 0)
        errno = EBADF;
    return r;
}

long lseek(int fd, long offset, int whence) {
    long r;
    r = syscall3(17, fd, offset, whence);
    if (r < 0)
        errno = EINVAL;
    return r;
}

void _exit(int status) {
    syscall3(3, status, 0, 0);
    /* 戻らないはず。戻ってきたら止まる */
    while (1) {
    }
}

/* sys/mman.h は入れない (#define の上限 64 に
 * 当たるため)。32 = MAP_ANONYMOUS、
 * 1 = MAP_SHARED、失敗は (void *)-1 */
void *mmap(void *addr, unsigned long length, int prot,
           int flags, int fd, long offset) {
    long r;
    if (addr != NULL || fd != -1 || offset != 0 ||
        !(flags & 32) || (flags & 1)) {
        errno = EINVAL;
        return (void *)-1;
    }
    r = syscall3(24, length, 0, 0);
    if (r == -1) {
        errno = ENOMEM;
        return (void *)-1;
    }
    return (void *)r;
}

int munmap(void *addr, unsigned long length) {
    int r;
    r = syscall3(25, addr, length, 0);
    if (r < 0)
        errno = EINVAL;
    return r;
}
