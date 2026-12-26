/* kosaba_io.c -- libc の KosabaOS への受け口
 * (設計は doc/libc.md)
 *
 * fd の世界をシステムコールへつなぐ:
 *   read   -> 5
 *   write  -> 10 (fd 1/2 は OS がコンソールへ
 *             振り分ける。stderr 設計段1)
 *   readv  -> 68 / writev -> 69 (libc/uio.c の相手。
 *             カーネルが 1 回でまとめて処理する)
 *   open   -> 86 open_ex (旗と mode を写す。
 *             存在確認と作成・ロック取得まで
 *             1 回で完結する)
 *   flock  -> 87 / fsync -> 88 /
 *   ftruncate -> 89 (libc/file.c の相手)
 *   close  -> 6
 *   lseek  -> 17
 *   _exit  -> 3
 *   mmap   -> 24 (匿名・private のみ)
 *   munmap -> 25
 *   fstat  -> 64
 *   stat   -> 65 (lstat も同じ口)
 *   opendir/readdir -> 7 (番号指定で 1 件ずつ)
 *   sig_disposition -> 28 (libc/signal.c の相手)
 *   kill            -> 84 (同上。a0 は PID、
 *                      a1 は 0=存在確認 / 2/9/15)
 *   sig_mask        -> 85 (libc/signal.c の
 *                      sigprocmask の相手。a0 は
 *                      how、a1 はマスクの
 *                      ビット列)
 *   getpid          -> 83 (a0=0 で自分、1 で親)
 *   exec            -> 8  (子を起動して待つ)
 *   exec_argv       -> 26 (argv 配列形式)
 *   job_run         -> 20 (ktime の相手)
 *   job_run_argv    -> 27 (argv 配列形式)
 *   job_wait        -> 22 (同上)
 *   子起動はどれも現在の environ を a2 で
 *   明示的に渡す (環境変数段0、libc/kosaba.h)
 *   clock_gettime   -> 31 uptime (ミリ秒)
 *   unlink -> 12  mkdir -> 13  rmdir -> 14
 *   chdir  -> 15  getcwd -> 16  chmod -> 60
 *   (libc/file.c の相手。umask はここで持つ)
 *
 * シグナルで中断された待ちは OS が -4 を返す。
 * read / write / sleep は errno=EINTR に写して
 * -1 (sleep は要求秒数) を返す。
 *
 * 旧来の口は失敗を -1 で返すだけで理由を
 * 分けないので、errno は呼び出しの種類から
 * 大まかに割り当てる。86〜89 は失敗が負の
 * errno で返るので、そのまま写す
 * (KosabaOS doc/syscalls.md「ファイル管理の
 * 続き 2」、2026-12-26)。
 *
 * kosaba_rt.c の write (fd=1 がファイルになる
 * iwac 本体専用の約束) とは別物。libc を使う
 * プログラムは rt ではなくこちらをリンクする。
 */
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/event.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <time.h>
#include <kosaba.h>

/* environ の仮定義。実体は libc/env.c で、
 * リンクされていないプログラムでは NULL の
 * ままになる。その場合の子起動は a2 = NULL
 * となり、カーネルが起動時環境を引き継ぐ */
char **environ;

long write(int fd, void *buf, size_t count) {
    long n;
    n = syscall3(10, fd, buf, count);
    if (n == -4) {
        errno = EINTR;
        return -1;
    }
    if (n < 0)
        errno = EIO;
    return n;
}

/* readv / writev の実体 (syscall 68 / 69)。
 * 検証は libc/uio.c 側。ここは -4 を EINTR、
 * それ以外の負を EIO に写すだけ (read / write
 * と同じ写し方)。旧カーネルでは 68 / 69 が
 * 未定義で -1 になる。フォールバックは無い
 * (判断は libc/uio.c と man readv) */
long kosaba_readv(int fd, void *iov, int iovcnt) {
    long n;
    n = syscall3(68, fd, iov, iovcnt);
    if (n == -4) {
        errno = EINTR;
        return -1;
    }
    if (n < 0) {
        errno = EIO;
        return -1;
    }
    return n;
}

long kosaba_writev(int fd, void *iov, int iovcnt) {
    long n;
    n = syscall3(69, fd, iov, iovcnt);
    if (n == -4) {
        errno = EINTR;
        return -1;
    }
    if (n < 0) {
        errno = EIO;
        return -1;
    }
    return n;
}

long read(int fd, void *buf, size_t count) {
    long n;
    n = syscall3(5, fd, buf, count);
    if (n == -4) {
        /* シグナルによる中断。getc / fread は
         * EOF を返し、errno に EINTR が残る */
        errno = EINTR;
        return -1;
    }
    if (n < 0)
        errno = EIO;
    return n;
}

/* umask はプロセスごとの値としてここで持つ。
 * OS 側には無く、open / mkdir が mode を
 * 落とすときに使う (libc/file.c) */
static mode_t kosaba_umask = 022;

mode_t umask(mode_t mask) {
    mode_t old;
    old = kosaba_umask;
    kosaba_umask = mask & 0777;
    return old;
}

/* fcntl の FD_CLOEXEC を控える表 (下の
 * fcntl 参照)。open / close でも触るので
 * ここに置く */
static int kosaba_cloexec[256];

/* open: open_ex (86) への写し。libc の旗
 * (Linux / BSD の並び) をカーネルの旗へ写す:
 * 下位2ビット = アクセス方式 (0 読み専用 /
 * 1 書き専用 / 2 両用、3 は -EINVAL)、
 * CREAT=4、EXCL=8、TRUNC=16、APPEND=32、
 * SHLOCK=64、EXLOCK=128、NONBLOCK=256。
 * 写し先の無い旗 (O_NOFOLLOW 等) は黙って
 * 落とさず EINVAL で失敗させる。mode は
 * O_CREAT のときだけ読み、新規作成時の
 * 下位9ビットとして umask で落として渡す
 * (既存ファイルの mode はカーネルが変えない)。
 * 失敗は負の errno で返るので errno へ写す
 * (-4 は EINTR)。旧カーネルでは 86 が未定義で
 * -1 になり errno = EPERM になる。旧い口への
 * フォールバックは無い (ロックと O_EXCL の
 * 原子性の約束を黙って落とさないため。
 * readv / writev と同じ判断、man/open.md) */
int open(char *path, int flags, ...) {
    int fd;
    int mode;
    int kflags;
    va_list ap;
    mode = 0;
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    if (flags & ~(O_ACCMODE | O_CREAT | O_EXCL |
                  O_TRUNC | O_APPEND | O_NONBLOCK |
                  O_SHLOCK | O_EXLOCK)) {
        errno = EINVAL;
        return -1;
    }
    kflags = flags & O_ACCMODE;
    if (flags & O_CREAT)
        kflags |= 4;
    if (flags & O_EXCL)
        kflags |= 8;
    if (flags & O_TRUNC)
        kflags |= 16;
    if (flags & O_APPEND)
        kflags |= 32;
    if (flags & O_SHLOCK)
        kflags |= 64;
    if (flags & O_EXLOCK)
        kflags |= 128;
    if (flags & O_NONBLOCK)
        kflags |= 256;
    fd = syscall3(86, path, kflags,
                  (mode & 0777) & ~kosaba_umask);
    if (fd < 0) {
        errno = -fd;
        return -1;
    }
    if (fd < 256)
        kosaba_cloexec[fd] = 0;
    return fd;
}

/* fcntl: F_GETFD / F_SETFD の FD_CLOEXEC
 * だけを libc の表 (kosaba_cloexec) で持つ。
 * 子起動で実際に閉じるのは OS 側の対応待ち
 * (man/fcntl.md) */
int fcntl(int fd, int cmd, ...) {
    va_list ap;
    int arg;
    if (fd < 0 || fd >= 256) {
        errno = EBADF;
        return -1;
    }
    if (cmd == F_GETFD)
        return kosaba_cloexec[fd] ? FD_CLOEXEC : 0;
    if (cmd == F_SETFD) {
        va_start(ap, cmd);
        arg = va_arg(ap, int);
        va_end(ap);
        kosaba_cloexec[fd] = (arg & FD_CLOEXEC) != 0;
        return 0;
    }
    /* F_GETFL / F_SETFL 等はまだ実体が無い */
    errno = ENOSYS;
    return -1;
}

int close(int fd) {
    int r;
    r = syscall3(6, fd, 0, 0);
    if (r < 0)
        errno = EBADF;
    else if (fd >= 0 && fd < 256)
        kosaba_cloexec[fd] = 0;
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

/* ファイル mmap の受け皿: malloc して読み込む形。
 * munmap で見分けるため表に控える */
static void *file_maps[8];

void *mmap(void *addr, size_t length, int prot,
           int flags, int fd, long offset) {
    long r;
    if (fd >= 0 && addr == NULL && offset == 0 &&
        !(flags & MAP_SHARED)) {
        /* ファイル全体を読み込む (tail の rlines 用)。
         * 読み位置は元へ戻す */
        char *buf = malloc(length);
        if (!buf) {
            errno = ENOMEM;
            return MAP_FAILED;
        }
        long pos = lseek(fd, 0, 1);
        lseek(fd, 0, 0);
        long got = 0;
        while (got < (long)length) {
            long n = read(fd, buf + got, length - got);
            if (n <= 0)
                break;
            got += n;
        }
        if (pos >= 0)
            lseek(fd, pos, 0);
        for (int i = 0; i < 8; i++) {
            if (!file_maps[i]) {
                file_maps[i] = buf;
                break;
            }
        }
        return buf;
    }
    if (addr != NULL || fd != -1 || offset != 0 ||
        !(flags & MAP_ANONYMOUS) || (flags & MAP_SHARED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    r = syscall3(24, length, 0, 0);
    if (r == -1) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return (void *)r;
}

int munmap(void *addr, size_t length) {
    for (int i = 0; i < 8; i++) {
        if (file_maps[i] == addr) {
            file_maps[i] = NULL;
            free(addr);
            return 0;
        }
    }
    int r;
    r = syscall3(25, addr, length, 0);
    if (r < 0)
        errno = EINVAL;
    return r;
}

/* カーネル固定レイアウト64バイトを struct stat へ
 * 写す (doc/stat-design.md 段2) */
static void stat_copy(struct stat *sb, char *k) {
    /* カーネル固定レイアウトは 4 バイト単位の
     * 欄と 8 バイト単位の欄が混ざるので、
     * uint32_t * と unsigned long * で読む。
     * LP64 化前は unsigned int が 8 バイトで、
     * unsigned int * で w[10] と書くと 80 バイト目を
     * 読んで st_blksize が化けた (2026-12-17、
     * cat が malloc に失敗して発覚) */
    uint32_t *w;
    unsigned long *q;
    w = (uint32_t *)k;
    q = (unsigned long *)k;
    sb->st_dev = w[8];
    sb->st_ino = q[3];
    sb->st_mode = w[1];
    sb->st_nlink = w[9];
    sb->st_uid = 0;
    sb->st_gid = 0;
    sb->st_rdev = 0;
    sb->st_size = q[1];
    sb->st_atime = q[2];
    sb->st_mtime = q[2];
    sb->st_ctime = q[2];
    sb->st_blksize = w[10];
    sb->st_blocks = (sb->st_size + 511) / 512;
    sb->st_flags = 0;
    sb->st_atim.tv_sec = sb->st_atime;
    sb->st_atim.tv_nsec = 0;
    sb->st_mtim.tv_sec = sb->st_mtime;
    sb->st_mtim.tv_nsec = 0;
    sb->st_ctim.tv_sec = sb->st_ctime;
    sb->st_ctim.tv_nsec = 0;
}

int fstat(int fd, struct stat *sb) {
    char k[64];
    int r;
    r = syscall3(64, fd, k, 64);
    if (r < 0) {
        errno = EBADF;
        return -1;
    }
    stat_copy(sb, k);
    return 0;
}

int stat(char *path, struct stat *sb) {
    char k[64];
    int r;
    r = syscall3(65, path, k, 0);
    if (r < 0) {
        errno = ENOENT;
        return -1;
    }
    stat_copy(sb, k);
    return 0;
}

int lstat(char *path, struct stat *sb) {
    /* リンク導入までは stat と同義 */
    return stat(path, sb);
}

/* sleep: syscall 34 (sleep_ms) へ。
 * シグナルで中断されたら errno=EINTR で、
 * 眠り残しは分からないので要求秒数を返す
 * (man/sleep.md) */
unsigned int sleep(unsigned int seconds) {
    long r;
    r = syscall3(34, seconds * 1000, 0, 0);
    if (r == -4) {
        errno = EINTR;
        return seconds;
    }
    return 0;
}

/* シグナルの OS 側の口 (libc/signal.c が使う)。
 * sig_disposition: mode は 0 既定 / 1 無視 /
 * 2 捕捉 / -1 問い合わせ / 3 保留の確認と消去。
 * 設定時は前の動作、問い合わせ時は現在の動作、
 * 保留確認時は保留の有無を返す */
int kosaba_sig_disposition(int sig, int mode) {
    return syscall3(28, sig, mode, 0);
}

/* kill: pid は対象の PID、sig は 0 (存在確認)
 * / 2 / 9 / 15 */
int kosaba_kill(int pid, int sig) {
    return syscall3(84, pid, sig, 0);
}

/* sig_mask: a0 は how (0 追加 / 1 解除 /
 * 2 置き換え / -1 問い合わせのみ)、a1 は
 * マスクのビット列 (ビット位置 = シグナル
 * 番号)。戻り値は変更前のマスク、不正な
 * how は -1。SIGKILL と存在しないシグナル
 * のビットは黙って無視される。マスクは
 * 実行単位ごとで exec の子とジョブは
 * 引き継ぎ、マスク中のシグナルは保留として
 * 覚えられ解除時点で届く
 * (KosabaOS main 8c82219、doc/syscalls.md) */
long kosaba_sig_mask(int how,
                     unsigned long long mask) {
    return syscall3(85, how, mask, 0);
}

/* getpid / getppid: syscall 83 の写し。
 * a0=0 で自分、1 で親 PID */
pid_t getpid(void) {
    return syscall3(83, 0, 0, 0);
}

pid_t getppid(void) {
    return syscall3(83, 1, 0, 0);
}

/* 子の起動と回収 (ktime / env が使う)。
 * どの口も現在の environ を明示的に渡す。
 * setenv で変えた分も子に見える形であり、
 * カーネルの a2 = NULL (起動時環境の引き継ぎ)
 * は libc 経由では使わない。
 * kosaba_exec: 前面で起動して終了ステータスを
 * 返す。args は空白区切りの引数文字列1本
 * (先頭が argv[0]、511 バイト・16 要素まで)。
 * kosaba_job_run: ジョブとして起こしジョブ
 * 番号を返す。失敗は -1 (ファイルが無い、
 * ELF でない、ジョブ満杯、不正な環境など、
 * 理由は分かれない)。
 * _argv 形式は argv 配列 (argv[0] を含む
 * NULL 終端) で渡し、空白を含む引数も
 * 1要素のまま届く (要素32・合計4096バイト・
 * 1要素1024バイトまで)。
 * job_wait: 終了を待って終了ステータスを返す。
 * -2 は保護違反、-1 はそのジョブが無い */
int kosaba_exec(char *path, char *args) {
    return syscall3(8, path, args, environ);
}

int kosaba_exec_argv(char *path, char **argv) {
    return syscall3(26, path, argv, environ);
}

int kosaba_job_run(char *path, char *args) {
    return syscall3(20, path, args, environ);
}

int kosaba_job_run_argv(char *path, char **argv) {
    return syscall3(27, path, argv, environ);
}

int kosaba_job_wait(int job) {
    return syscall3(22, job, 0, 0);
}

/* clock_gettime: CLOCK_MONOTONIC だけ。
 * uptime (syscall 31、起動以来のミリ秒) を
 * 写す。分解能は 1ms。壁時計が無いので
 * CLOCK_REALTIME は EINVAL (man 参照) */
int clock_gettime(int clk_id, struct timespec *tp) {
    long ms;
    if (clk_id != CLOCK_MONOTONIC || tp == NULL) {
        errno = EINVAL;
        return -1;
    }
    ms = syscall3(31, 0, 0, 0);
    tp->tv_sec = ms / 1000;
    tp->tv_nsec = (ms % 1000) * 1000000;
    return 0;
}

/* kqueue は無い。失敗を返して利用側を
 * sleep で回す経路へ落とす (sys/event.h) */
int kqueue(void) {
    errno = ENOSYS;
    return -1;
}

int kevent(int kq, struct kevent *changelist, int nchanges,
           struct kevent *eventlist, int nevents, void *timeout) {
    errno = ENOSYS;
    return -1;
}


/* ディレクトリ列挙の OS 側の口 (libc/dirent.c が使う)。
 * 戻り値は OS のまま: 1 = ファイル、2 = ディレクトリ、
 * 0 = 終わり、-1 = そのディレクトリは無い */
int kosaba_readdir(int index, char *name, char *path) {
    return syscall3(7, index, name, path);
}

/* isatty -- fd_kind (syscall 19) で行き先を見る。
 * 0 = コンソール、3 = ファイル等。コンソールと
 * それ以外 (パイプ等) の混在は割り切りで、
 * コンソールのときだけ 1 */
int isatty(int fd) {
    int r;
    r = syscall3(19, fd, 0, 0);
    if (r == 0)
        return 1;
    return 0;
}

/* ユーザの実体が無い間は通常ユーザ 1000。
 * 0 を返すと ls が root 扱いで自動 -A になる */
uid_t getuid(void) {
    return 1000;
}

/* リンクはまだ無い */
long readlink(char *path, char *buf, size_t bufsize) {
    errno = ENOSYS;
    return -1;
}

/* pledge は OpenBSD の約束。受け付けるだけ */
int pledge(char *promises, char *execpromises) {
    return 0;
}

/* ioctl はまだ無い。端末幅は既定値になる */
int ioctl(int fd, unsigned long request, ...) {
    errno = ENOSYS;
    return -1;
}

/* ファイル操作の OS 側の口 (libc/file.c が使う)。
 * 戻り値は OS のまま: 0 = 成功、-1 = 失敗
 * (getcwd は書いたバイト数 NUL 込み) */
int kosaba_unlink(char *path) {
    return syscall3(12, path, 0, 0);
}

int kosaba_mkdir(char *path) {
    return syscall3(13, path, 0, 0);
}

int kosaba_rmdir(char *path) {
    return syscall3(14, path, 0, 0);
}

int kosaba_chdir(char *path) {
    return syscall3(15, path, 0, 0);
}

int kosaba_getcwd(char *buf, int size) {
    return syscall3(16, buf, size, 0);
}

int kosaba_chmod(char *path, int mode) {
    return syscall3(60, path, mode, 0);
}

/* flock / fsync / ftruncate の OS 側の口
 * (libc/file.c が使う)。87〜89 は失敗が負の
 * errno で返るので、戻り値は OS のまま渡し、
 * file.c が errno へ写す。flock の op は
 * BSD 値 (LOCK_SH=1 / LOCK_EX=2 /
 * LOCK_NB=4 / LOCK_UN=8) のまま渡る。
 * ftruncate の長さは符号付き64ビット */
int kosaba_flock(int fd, int operation) {
    return syscall3(87, fd, operation, 0);
}

int kosaba_fsync(int fd) {
    return syscall3(88, fd, 0, 0);
}

int kosaba_ftruncate(int fd, long length) {
    return syscall3(89, fd, length, 0);
}
