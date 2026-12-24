/* sys/stat.h -- ファイルの情報 (設計は doc/libc.md)
 *
 * KosabaOS の stat 系システムコール
 * (64 = fstat、65 = stat) を受けて埋める。
 * 種類・モード・大きさ・更新時刻・inode 相当が
 * 取れる。所有者は 0 のまま。
 */
#ifndef SYS_STAT_H
#define SYS_STAT_H

#include <sys/types.h>

#define DEFFILEMODE 0644
#define S_IFMT  0170000
#define S_IFIFO 0010000
#define S_IFCHR 0020000
#define S_IFDIR 0040000
#define S_IFBLK 0060000
#define S_IFREG 0100000
#define S_IFLNK 0120000
#define S_IFSOCK 0140000
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#define S_ISTXT 01000
#define S_IRWXU 0700
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXG 0070
#define S_IRGRP 0040
#define S_IWGRP 0020
#define S_IXGRP 0010
#define S_IRWXO 0007
#define S_IROTH 0004
#define S_IWOTH 0002
#define S_IXOTH 0001

struct timespec {
    long tv_sec;
    long tv_nsec;
};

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
    /* ここから後ろは ls 移植 (2026-12-17) で追加。
     * st_flags は常に 0、時刻の組は秒の写しで
     * ナノ秒は 0 (OS が秒までしか持たない) */
    unsigned long st_flags;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
};

int fstat(int fd, struct stat *sb);
int stat(char *path, struct stat *sb);
int lstat(char *path, struct stat *sb);

/* cp/mv/rm/mkdir/rmdir 移植 (2026-12-19) で追加。
 * 実体は libc/file.c。mkdir の mode は umask で
 * 落として chmod (syscall 60) で付ける。
 * fchmod は fd からパスが引けないので何もしない
 * 割り切り。時刻・所有者・フラグも実体が無い
 * (man/fileops.md 参照) */
int mkdir(char *path, mode_t mode);
int chmod(char *path, mode_t mode);
int fchmod(int fd, mode_t mode);
int fchmodat(int fd, char *path, mode_t mode, int flags);
mode_t umask(mode_t mask);
int mkfifo(char *path, mode_t mode);
int mknod(char *path, mode_t mode, dev_t dev);
int futimens(int fd, struct timespec *ts);
int utimensat(int fd, char *path, struct timespec *ts,
              int flags);
int fchflags(int fd, unsigned long flags);
int chflagsat(int fd, char *path, unsigned long flags,
              int flags2);
/* chmod 移植 (2026-12-24) で追加。BSD では
 * util.h の宣言だが、chmod が include しない
 * のでここにも置く。実体は libc/pwcache.c */
int strtofflags(char **stringp, unsigned long *setp,
                unsigned long *clrp);

#endif
