/* kosaba_io.c -- libc の KosabaOS への受け口
 * (設計は doc/libc.md)
 *
 * fd の世界をシステムコールへつなぐ:
 *   write(fd=1/2) -> コンソールへ putc (番号 1)
 *   write(他)     -> システムコール 10
 *   read          -> システムコール 5
 *   open          -> システムコール 4 (読み専用。
 *                    フラグは見ない)
 *   close         -> システムコール 6
 *
 * kosaba_rt.c の write (fd=1 がファイルになる
 * iwac 本体専用の約束) とは別物。libc を使う
 * プログラムは rt ではなくこちらをリンクする。
 * 標準出力はコンソール、が普通のプログラムの
 * 約束になる。
 */

long write(int fd, char *buf, long len) {
    long i;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < len; i++)
            syscall3(1, buf[i], 0, 0);
        return len;
    }
    /* OS の write は「入る分だけ書いて書けた数を
     * 返す」約束なので、書き切るまで繰り返す */
    i = 0;
    while (i < len) {
        long n;
        n = syscall3(10, fd, buf + i, len - i);
        if (n <= 0)
            break;
        i = i + n;
    }
    if (i == 0 && len > 0)
        return -1;
    return i;
}

long read(int fd, char *buf, long len) {
    return syscall3(5, fd, buf, len);
}

int open(char *path, int flags) {
    return syscall3(4, path, 0, 0);
}

int close(int fd) {
    return syscall3(6, fd, 0, 0);
}

void exit(int status) {
    syscall3(3, status, 0, 0);
    /* 戻らないはず。戻ってきたら止まる */
    while (1) {
    }
}
