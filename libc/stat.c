/* stat.c -- fstat の代用実装 (設計は doc/libc.md)
 *
 * lseek で現在位置を控え、末尾へ飛んで大きさを
 * 測り、元の位置へ戻す。末尾へ飛べない相手
 * (コンソール等) は S_IFCHR として返し、
 * 呼び出し側が読んで数える形に落ちるようにする。
 */
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>

int S_ISREG(int m) {
    return (m & S_IFMT) == S_IFREG;
}

int S_ISDIR(int m) {
    return (m & S_IFMT) == S_IFDIR;
}

int S_ISCHR(int m) {
    return (m & S_IFMT) == S_IFCHR;
}

int fstat(int fd, struct stat *sb) {
    long cur;
    long end;

    sb->st_dev = 0;
    sb->st_ino = 0;
    sb->st_mode = S_IFCHR;
    sb->st_nlink = 1;
    sb->st_uid = 0;
    sb->st_gid = 0;
    sb->st_rdev = 0;
    sb->st_size = 0;
    sb->st_atime = 0;
    sb->st_mtime = 0;
    sb->st_ctime = 0;
    sb->st_blksize = 8192;
    sb->st_blocks = 0;

    cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
        return 0;  /* 飛べない相手は文字デバイス扱い */
    end = lseek(fd, 0, SEEK_END);
    if (end < 0)
        return 0;
    if (lseek(fd, cur, SEEK_SET) < 0) {
        errno = EIO;
        return -1;
    }
    sb->st_mode = S_IFREG;
    sb->st_size = end;
    sb->st_blocks = (end + 511) / 512;
    return 0;
}
