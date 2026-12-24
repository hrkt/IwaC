/* unistd.h -- POSIX の小物 (設計は doc/libc.md)
 *
 * fd の読み書きと getopt。fd 0/1/2 は
 * コンソール入力 / 出力 / エラー出力として
 * OS が予約している (KosabaOS の stderr
 * 設計段1)。
 */
#ifndef UNISTD_H
#define UNISTD_H

#include <stddef.h>
#include <sys/types.h>

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

typedef long ssize_t;

long read(int fd, void *buf, size_t count);
long write(int fd, void *buf, size_t count);
int close(int fd);
long lseek(int fd, long offset, int whence);
void _exit(int status);

/* 仮定義で宣言する (errno.h の注記参照) */
char *optarg;
int optind;
int opterr;
int optopt;

int getopt(int argc, char **argv, char *optstring);
unsigned int sleep(unsigned int seconds);

/* ls 移植 (2026-12-17) で追加。
 * isatty は fd_kind (syscall 19) 経由。
 * getuid は通常ユーザ 1000 を返す (0 だと
 * ls が root 扱いで自動 -A になるため)。
 * readlink と pledge は実体が無い間の仮実装 */
int isatty(int fd);
uid_t getuid(void);

/* PID は単調増加で再利用しない (getty=1、
 * clock=2、vtcon=3、Nish=4)。実体は
 * kosaba_io.c の syscall 83 への写し。
 * man/getpid.md 参照 */
pid_t getpid(void);
pid_t getppid(void);
long readlink(char *path, char *buf, size_t bufsize);
int pledge(char *promises, char *execpromises);

/* cp/mv/rm/mkdir/rmdir 移植 (2026-12-19) で追加。
 * 実体は libc/file.c。rename は OS に口が無いので
 * 通常ファイルはコピー+unlink、ディレクトリは
 * EXDEV を返す (mv が cp+rm 経路へ落ちる)。
 * symlink は実体が無く ENOSYS (man/fileops.md) */
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
int unlink(char *path);
int rmdir(char *path);
int access(char *path, int mode);
int chdir(char *path);
char *getcwd(char *buf, size_t size);
int fsync(int fd);
int ftruncate(int fd, off_t length);
int symlink(char *target, char *path);
int chown(char *path, uid_t owner, gid_t group);
int fchown(int fd, uid_t owner, gid_t group);
int lchown(char *path, uid_t owner, gid_t group);
/* chmod 束移植 (2026-12-24) で追加。
 * 所有者の実体が無いので EPERM (file.c) */
int fchownat(int fd, char *path, uid_t owner,
             gid_t group, int flags);

#endif
