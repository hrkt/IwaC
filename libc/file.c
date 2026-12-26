/* file.c -- ファイル操作 (設計は doc/libc.md、
 * 使い方は man/fileops.md)
 *
 * cp / mv / rm / mkdir / rmdir 移植
 * (2026-12-19) で足した口。OS への受け口は
 * kosaba_io.c の kosaba_* で、ここはその上に
 * POSIX / BSD の形を組む:
 *
 *   unlink   -> 12    mkdir -> 13 (mode は
 *   rmdir    -> 14    chmod 60 で後付け)
 *   chdir    -> 15    getcwd -> 16
 *   chmod    -> 60
 *   flock    -> 87    fsync  -> 88
 *   ftruncate -> 89
 *   (87〜89 は失敗が負の errno で返る。
 *   2026-12-26、man/flock.md)
 *
 * OS に口が無いものは割り切る:
 * - rename: 通常ファイルはコピー+unlink。
 *   ディレクトリは EXDEV を返し、mv が
 *   cp+rm 経路へ落ちる
 * - symlink / mkfifo / mknod: ENOSYS
 * - 所有者 (chown 一族): EPERM
 * - 時刻 (futimens / utimensat): 何もせず成功
 *   (時刻は保存されない)
 * - フラグ (fchflags / chflagsat): EOPNOTSUPP
 * - fchmod: fd からパスが引けないので何も
 *   せず成功 (モードは open / mkdir / chmod
 *   の時点で付ける)
 */
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/file.h>

int kosaba_unlink(char *path);
int kosaba_mkdir(char *path);
int kosaba_rmdir(char *path);
int kosaba_chdir(char *path);
int kosaba_getcwd(char *buf, int size);
int kosaba_chmod(char *path, int mode);
int kosaba_flock(int fd, int operation);
int kosaba_fsync(int fd);
int kosaba_ftruncate(int fd, long length);

int unlink(char *path) {
    int r;
    r = kosaba_unlink(path);
    if (r < 0)
        errno = ENOENT;
    return r;
}

int rmdir(char *path) {
    int r;
    r = kosaba_rmdir(path);
    if (r < 0)
        errno = ENOTEMPTY;
    return r;
}

int chdir(char *path) {
    int r;
    r = kosaba_chdir(path);
    if (r < 0)
        errno = ENOENT;
    return r;
}

char *getcwd(char *buf, size_t size) {
    int r;
    /* buf が NULL のときは malloc して返す
     * (BSD / POSIX の拡張形。pwd 移植
     * 2026-12-24 で追加)。size が 0 なら
     * PATH_MAX 分を確保する。呼び出し側が
     * free する約束 */
    if (buf == NULL) {
        if (size == 0)
            size = PATH_MAX;
        buf = malloc(size);
        if (buf == NULL) {
            errno = ENOMEM;
            return NULL;
        }
        r = kosaba_getcwd(buf, (int)size);
        if (r < 0) {
            free(buf);
            errno = ERANGE;
            return NULL;
        }
        return buf;
    }
    r = kosaba_getcwd(buf, (int)size);
    if (r < 0) {
        errno = ERANGE;
        return NULL;
    }
    return buf;
}

int chmod(char *path, mode_t mode) {
    int r;
    r = kosaba_chmod(path, mode & 07777);
    if (r < 0)
        errno = ENOENT;
    return r;
}

int fchmod(int fd, mode_t mode) {
    /* fd からパスが引けない。モードは open の
     * 時点で付けてあるので、ここでは成功扱い */
    return 0;
}

int fchmodat(int fd, char *path, mode_t mode,
             int flags) {
    if (fd != AT_FDCWD) {
        errno = ENOSYS;
        return -1;
    }
    return chmod(path, mode);
}

/* umask の現在値を読む (設定して戻す) */
static mode_t current_umask(void) {
    mode_t old;
    old = umask(0);
    umask(old);
    return old;
}

int mkdir(char *path, mode_t mode) {
    int r;
    r = kosaba_mkdir(path);
    if (r < 0) {
        errno = EEXIST;
        return r;
    }
    /* mode は umask で落としてから付ける */
    chmod(path, mode & ~current_umask());
    return 0;
}

int access(char *path, int mode) {
    struct stat sb;
    if (stat(path, &sb) != 0)
        return -1;
    if (mode == F_OK)
        return 0;
    /* 読み書きはモードのビットで見る。OS の
     * 検査は実行ビットだけだが、rm / mv の
     * 「書けないファイルか」の判定には
     * この形が合う */
    if ((mode & R_OK) && !(sb.st_mode & 0444)) {
        errno = EACCES;
        return -1;
    }
    if ((mode & W_OK) && !(sb.st_mode & 0222)) {
        errno = EACCES;
        return -1;
    }
    if ((mode & X_OK) && !(sb.st_mode & 0111)) {
        errno = EACCES;
        return -1;
    }
    return 0;
}

/* rename: OS に口が無い。通常ファイルは
 * コピー+unlink で移し、モードも写す。
 * ディレクトリは EXDEV を返して、mv の
 * cp+rm 経路に任せる。宛先があれば置き換える
 * (POSIX の形)。同一ファイルへの rename は
 * 何もせず成功 */
int rename(char *oldpath, char *newpath) {
    struct stat sb;
    struct stat dsb;
    /* スタックが小さい環境 (ベアメタルは 4KB)
     * でも mv の PATH_MAX 配列と同居できるよう
     * 静的に置く。再入はしない約束 */
    static char buf[1024];
    int in;
    int out;
    long n;
    if (strcmp(oldpath, newpath) == 0)
        return 0;
    if (stat(oldpath, &sb) != 0)
        return -1;
    if (!S_ISREG(sb.st_mode)) {
        errno = EXDEV;
        return -1;
    }
    if (stat(newpath, &dsb) == 0) {
        if (S_ISDIR(dsb.st_mode)) {
            errno = EISDIR;
            return -1;
        }
        if (dsb.st_ino == sb.st_ino &&
            dsb.st_dev == sb.st_dev)
            return 0;
    }
    in = open(oldpath, O_RDONLY);
    if (in < 0)
        return -1;
    out = open(newpath, O_WRONLY | O_CREAT | O_TRUNC,
               sb.st_mode & 07777);
    if (out < 0) {
        close(in);
        return -1;
    }
    for (;;) {
        n = read(in, buf, sizeof buf);
        if (n < 0) {
            close(in);
            close(out);
            unlink(newpath);
            return -1;
        }
        if (n == 0)
            break;
        if (write(out, buf, n) != n) {
            close(in);
            close(out);
            unlink(newpath);
            errno = ENOSPC;
            return -1;
        }
    }
    close(in);
    if (close(out) != 0) {
        unlink(newpath);
        return -1;
    }
    chmod(newpath, sb.st_mode & 07777);
    if (unlink(oldpath) != 0)
        return -1;
    return 0;
}

int remove(char *path) {
    struct stat sb;
    if (stat(path, &sb) == 0 && S_ISDIR(sb.st_mode))
        return rmdir(path);
    return unlink(path);
}

int symlink(char *target, char *path) {
    errno = ENOSYS;
    return -1;
}

int mkfifo(char *path, mode_t mode) {
    errno = ENOSYS;
    return -1;
}

int mknod(char *path, mode_t mode, dev_t dev) {
    errno = ENOSYS;
    return -1;
}

int chown(char *path, uid_t owner, gid_t group) {
    errno = EPERM;
    return -1;
}

int fchown(int fd, uid_t owner, gid_t group) {
    errno = EPERM;
    return -1;
}

int lchown(char *path, uid_t owner, gid_t group) {
    errno = EPERM;
    return -1;
}

/* chmod 束移植 (2026-12-24) で追加。
 * chown 一族と同じく所有者の実体が無いので
 * EPERM。fd 相対も同じ */
int fchownat(int fd, char *path, uid_t owner,
             gid_t group, int flags) {
    errno = EPERM;
    return -1;
}

/* flock: カーネルの flock (87) への写し。
 * operation は BSD 値 (LOCK_SH / LOCK_EX /
 * LOCK_NB / LOCK_UN) のまま渡る。失敗は
 * 負の errno で返るので errno へ写す
 * (競合 + LOCK_NB は EWOULDBLOCK、待ち中の
 * シグナルは EINTR、死活検出は EDEADLK。
 * man/flock.md) */
int flock(int fd, int operation) {
    int r;
    r = kosaba_flock(fd, operation);
    if (r < 0) {
        errno = -r;
        return -1;
    }
    return 0;
}

/* fsync: カーネルの fsync (88) への写し。
 * 通常ファイルのみ。以前の no-op は外した
 * (man/fileops.md) */
int fsync(int fd) {
    int r;
    r = kosaba_fsync(fd);
    if (r < 0) {
        errno = -r;
        return -1;
    }
    return 0;
}

/* ftruncate: カーネルの ftruncate (89) への
 * 写し。縮小・延長とも可で、読み書き位置の
 * 保存・復元は要らない (以前の伸ばす方向だけ
 * の受け口は外した。man/fileops.md) */
int ftruncate(int fd, off_t length) {
    int r;
    r = kosaba_ftruncate(fd, length);
    if (r < 0) {
        errno = -r;
        return -1;
    }
    return 0;
}

int futimens(int fd, struct timespec *ts) {
    /* 時刻を設定する口が無い。cp -p / mv が
     * 警告だらけにならないよう成功扱いにし、
     * 保存されないことは man に書く */
    return 0;
}

int utimensat(int fd, char *path,
              struct timespec *ts, int flags) {
    return 0;
}

int fchflags(int fd, unsigned long flags) {
    errno = EOPNOTSUPP;
    return -1;
}

int chflagsat(int fd, char *path,
              unsigned long flags, int flags2) {
    errno = EOPNOTSUPP;
    return -1;
}

int statfs(char *path, struct statfs *buf) {
    errno = ENOSYS;
    return -1;
}

int fstatfs(int fd, struct statfs *buf) {
    errno = ENOSYS;
    return -1;
}

/* realpath: リンクが無いので、字句的な
 * 正規化だけ。相対パスは getcwd とつなぐ。
 * "." と空要素は落とし、".." は1つ戻る。
 * 存在確認は stat で行う */
char *realpath(char *path, char *resolved) {
    /* rename と同じ理由で静的に置く */
    static char joined[PATH_MAX];
    static char *parts[64];
    int nparts;
    int i;
    char *p;
    char *out;
    struct stat sb;
    if (path == NULL || resolved == NULL) {
        errno = EINVAL;
        return NULL;
    }
    if (path[0] == '/') {
        if (strlcpy(joined, path, sizeof joined) >=
            sizeof joined) {
            errno = ENAMETOOLONG;
            return NULL;
        }
    } else {
        if (getcwd(joined, sizeof joined) == NULL)
            return NULL;
        if (strlcat(joined, "/", sizeof joined) >=
            sizeof joined ||
            strlcat(joined, path, sizeof joined) >=
            sizeof joined) {
            errno = ENAMETOOLONG;
            return NULL;
        }
    }
    nparts = 0;
    p = joined;
    while (*p != 0) {
        while (*p == '/')
            p++;
        if (*p == 0)
            break;
        parts[nparts] = p;
        while (*p != 0 && *p != '/')
            p++;
        if (*p == '/') {
            *p = 0;
            p++;
        }
        if (strcmp(parts[nparts], ".") == 0)
            continue;
        if (strcmp(parts[nparts], "..") == 0) {
            if (nparts > 0)
                nparts--;
            continue;
        }
        nparts++;
        if (nparts >= 64) {
            errno = ENAMETOOLONG;
            return NULL;
        }
    }
    out = resolved;
    if (nparts == 0) {
        strcpy(out, "/");
    } else {
        *out = 0;
        for (i = 0; i < nparts; i++) {
            strcat(out, "/");
            strcat(out, parts[i]);
        }
    }
    if (stat(resolved, &sb) != 0)
        return NULL;
    return resolved;
}

/* setmode / getmode: BSD のモード文字列解析。
 * 8進数か、[ugoa][+-=][rwxXst] をカンマで
 * つないだ形を受ける。set は malloc した
 * 小さい表で、free できる */
struct mode_op {
    int who;    /* 0=u 1=g 2=o のビット */
    int op;     /* '+' '-' '=' */
    int bits;   /* 07777 の範囲 */
    int xonly;  /* X: 実行ビットがあるときだけ */
};

#define MODE_OP_MAX 16

void *setmode(char *mode_str) {
    struct mode_op *ops;
    char *p;
    int n;
    int i;
    if (mode_str == NULL)
        return NULL;
    ops = malloc(sizeof(struct mode_op) *
                 (MODE_OP_MAX + 1));
    if (ops == NULL)
        return NULL;
    p = mode_str;
    /* 8進数だけの形 */
    if (*p >= '0' && *p <= '7') {
        long v;
        v = 0;
        while (*p >= '0' && *p <= '7') {
            v = v * 8 + (*p - '0');
            p++;
        }
        if (*p != 0 || v > 07777) {
            free(ops);
            return NULL;
        }
        ops[0].who = 7;
        ops[0].op = '=';
        ops[0].bits = (int)v;
        ops[0].xonly = 0;
        ops[1].op = 0;
        return ops;
    }
    n = 0;
    while (*p != 0) {
        int who;
        int op;
        int bits;
        int xonly;
        who = 0;
        while (*p == 'u' || *p == 'g' ||
               *p == 'o' || *p == 'a') {
            if (*p == 'u')
                who |= 1;
            if (*p == 'g')
                who |= 2;
            if (*p == 'o')
                who |= 4;
            if (*p == 'a')
                who |= 7;
            p++;
        }
        if (who == 0)
            who = 7;
        op = *p;
        if (op != '+' && op != '-' && op != '=') {
            free(ops);
            return NULL;
        }
        p++;
        bits = 0;
        xonly = 0;
        while (*p == 'r' || *p == 'w' ||
               *p == 'x' || *p == 'X' ||
               *p == 's' || *p == 't') {
            if (*p == 'r')
                bits |= 0444;
            if (*p == 'w')
                bits |= 0222;
            if (*p == 'x')
                bits |= 0111;
            if (*p == 'X') {
                bits |= 0111;
                xonly = 1;
            }
            if (*p == 's')
                bits |= 06000;
            if (*p == 't')
                bits |= 01000;
            p++;
        }
        if (n >= MODE_OP_MAX) {
            free(ops);
            return NULL;
        }
        ops[n].who = who;
        ops[n].op = op;
        ops[n].bits = bits;
        ops[n].xonly = xonly;
        n++;
        if (*p == ',')
            p++;
        else if (*p != 0) {
            free(ops);
            return NULL;
        }
    }
    if (n == 0) {
        free(ops);
        return NULL;
    }
    ops[n].op = 0;
    i = n;
    return ops;
}

mode_t getmode(void *set, mode_t mode) {
    struct mode_op *ops;
    int i;
    int mask;
    int bits;
    ops = set;
    if (ops == NULL)
        return mode;
    for (i = 0; ops[i].op != 0; i++) {
        mask = 0;
        if (ops[i].who & 1)
            mask |= 04700;
        if (ops[i].who & 2)
            mask |= 02070;
        if (ops[i].who & 4)
            mask |= 01007;
        bits = ops[i].bits & mask;
        if (ops[i].xonly && !(mode & 0111))
            bits &= ~0111;
        if (ops[i].op == '+')
            mode |= bits;
        else if (ops[i].op == '-')
            mode &= ~bits;
        else
            mode = (mode & ~mask) | bits;
    }
    return mode & 07777;
}

/* arc4random_buf: rm -P の上書き用。
 * xorshift で、種は PID と呼び出し回数。
 * 暗号用途には使えない */
void arc4random_buf(void *buf, size_t nbytes) {
    static unsigned long state;
    unsigned char *p;
    size_t i;
    if (state == 0)
        state = (unsigned long)getpid() * 1103515245
                + 12345;
    p = buf;
    for (i = 0; i < nbytes; i++) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        p[i] = (unsigned char)(state >> 32);
    }
}

/* mkstemp: template の末尾 6 文字の X を
 * 置き換えて一時ファイルを作る (POSIX)。
 * 名前は arc4random_buf の乱数から作り、
 * O_CREAT | O_EXCL で開く。既にあれば
 * 名前を変えて繰り返す。存在確認と作成は
 * open_ex (86) の中で完結するので、競合
 * 相手がいても既存ファイルは開かない。
 * モードは
 * 0600 (POSIX の推奨) を open へ渡す。
 * 失敗したら template は不定 (POSIX)。
 * Berkeley DB 1.85 の一時ファイル用
 * (2026-12-25) */
int mkstemp(char *template) {
    /* 配列初期化子は大きな TU で .iwac.arrays
     * が膨らむ既知制限に触れるので、文字列
     * リテラルへのポインタにする */
    char *chars =
        "abcdefghijklmnopqrstuvwxyz"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "0123456789";
    size_t len;
    int i;
    int tries;
    unsigned char rnd[6];
    if (template == NULL) {
        errno = EINVAL;
        return -1;
    }
    len = strlen(template);
    if (len < 6 ||
        strcmp(template + len - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return -1;
    }
    for (tries = 0; tries < 100; tries++) {
        int fd;
        arc4random_buf(rnd, 6);
        for (i = 0; i < 6; i++)
            template[len - 6 + i] =
                chars[rnd[i] % 62];
        fd = open(template,
                  O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    errno = EEXIST;
    return -1;
}
