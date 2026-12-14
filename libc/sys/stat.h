/* sys/stat.h -- ファイルの情報 (設計は doc/libc.md)
 *
 * KosabaOS に stat 系のシステムコールは無いので、
 * fstat は lseek で末尾位置を測る代用実装。
 * 取れるのは st_size と、通常ファイルかどうか
 * (st_mode の S_IFREG) だけ。コンソールや
 * パイプでは lseek が失敗するので、fstat は
 * 成功しても S_ISREG が立たない形にする
 * (呼び出し側は読んで数える側に落ちる)。
 * 時刻や所有者は 0 のまま。
 */
#ifndef SYS_STAT_H
#define SYS_STAT_H

#define S_IFMT  0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
/* 本来は関数マクロだが、iwac はまだ関数マクロを
 * 読めないので、同じ名前の関数として用意する */
int S_ISREG(int m);
int S_ISDIR(int m);
int S_ISCHR(int m);

struct stat {
    long st_dev;
    long st_ino;
    int st_mode;
    int st_nlink;
    int st_uid;
    int st_gid;
    long st_rdev;
    long st_size;
    long st_atime;
    long st_mtime;
    long st_ctime;
    long st_blksize;
    long st_blocks;
};

int fstat(int fd, struct stat *sb);

#endif
