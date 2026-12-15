/* sys/stat.h -- ファイルの情報 (設計は doc/libc.md)
 *
 * KosabaOS の stat 系システムコール
 * (64 = fstat、65 = stat) を受けて埋める。
 * 種類・モード・大きさ・更新時刻・inode 相当が
 * 取れる。所有者は 0 のまま。
 */
#ifndef SYS_STAT_H
#define SYS_STAT_H

#define S_IFMT  0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)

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
int stat(char *path, struct stat *sb);
int lstat(char *path, struct stat *sb);

#endif
