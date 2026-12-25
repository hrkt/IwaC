/* signal.c -- シグナル (設計は doc/libc.md、
 * 仕様は man/signal.md)
 *
 * OS の口への写し:
 *   signal / sig_take_pending /
 *   sig_get_disposition
 *     -> syscall 28 (sig_disposition)
 *        a1: 0 既定 / 1 無視 / 2 捕捉 /
 *            -1 問い合わせ / 3 保留の確認と消去
 *   kill -> syscall 84 (kill)
 *        a0 は対象の PID、a1 はシグナル番号
 *        (0 は存在確認)
 *   raise -> getpid (syscall 83) + kill
 *   sigprocmask -> syscall 85 (sig_mask)
 *        a0 は how (0 追加 / 1 解除 /
 *        2 置き換え / -1 問い合わせのみ)、
 *        a1 はマスクのビット列 (ビット位置 =
 *        シグナル番号)。戻り値は変更前の
 *        マスク、不正な how は -1。SIGKILL と
 *        存在しないシグナルのビットは黙って
 *        無視される (KosabaOS main 8c82219)
 *
 * syscall そのものは kosaba_io.c の
 * kosaba_sig_disposition / kosaba_kill が
 * 担い、ここは引数の検査と写しだけを持つ
 * (test.sh の memio が代わりを務められる形)。
 *
 * 捕捉は保留フラグ + EINTR 型で、登録した
 * ハンドラは呼ばれない。ハンドラのポインタは
 * 前の動作として返すために控えるだけ。
 */
#include <signal.h>
#include <errno.h>
#include <stddef.h>
#include <unistd.h>

int kosaba_sig_disposition(int sig, int mode);
int kosaba_kill(int pid, int sig);
long kosaba_sig_mask(int how, sigset_t mask);

/* 捕捉として登録されたハンドラの控え。
 * 呼ばれることはない */
static sighandler_t handlers[NSIG];

static int sig_real(int sig) {
    return sig == SIGINT || sig == SIGTERM;
}

sighandler_t signal(int sig, sighandler_t handler) {
    int mode;
    int prev;
    sighandler_t old;
    if (sig == SIGPIPE) {
        /* SIGPIPE の実体は無い。無視の登録が
         * よくある形なので、受け付けて何も
         * しない (man/signal.md) */
        old = handlers[sig];
        handlers[sig] = handler;
        if (old == NULL)
            return SIG_DFL;
        return old;
    }
    if (!sig_real(sig)) {
        /* SIGKILL の設定変更もここで弾く */
        errno = EINVAL;
        return SIG_ERR;
    }
    if (handler == SIG_DFL)
        mode = 0;
    else if (handler == SIG_IGN)
        mode = 1;
    else
        mode = 2;
    prev = kosaba_sig_disposition(sig, mode);
    if (prev < 0) {
        errno = EINVAL;
        return SIG_ERR;
    }
    old = handlers[sig];
    if (mode == 2)
        handlers[sig] = handler;
    else
        handlers[sig] = NULL;
    if (prev == 0)
        return SIG_DFL;
    if (prev == 1)
        return SIG_IGN;
    if (old != NULL)
        return old;
    return SIG_DFL;
}

int sig_take_pending(int sig) {
    int r;
    if (!sig_real(sig)) {
        errno = EINVAL;
        return -1;
    }
    r = kosaba_sig_disposition(sig, 3);
    if (r < 0) {
        errno = EINVAL;
        return -1;
    }
    return r != 0;
}

int sig_get_disposition(int sig) {
    int r;
    if (!sig_real(sig) && sig != SIGKILL) {
        errno = EINVAL;
        return -1;
    }
    r = kosaba_sig_disposition(sig, -1);
    if (r < 0) {
        errno = EINVAL;
        return -1;
    }
    return r;
}

int kill(pid_t pid, int sig) {
    int r;
    if (pid < 1) {
        /* 負数はプロセスグループ、0 は
         * 自グループの意味だが実体が無い */
        errno = ESRCH;
        return -1;
    }
    if (sig != 0 && sig != SIGINT &&
        sig != SIGKILL && sig != SIGTERM) {
        errno = EINVAL;
        return -1;
    }
    /* sig=0 は存在確認としてそのまま OS へ */
    r = kosaba_kill(pid, sig);
    if (r < 0) {
        errno = ESRCH;
        return -1;
    }
    return 0;
}

int raise(int sig) {
    return kill(getpid(), sig);
}

/* sigset_t 一式。内部表現はビット列そのもの
 * (ビット位置 = シグナル番号)。集合の操作は
 * ここで完結し、OS へは sigprocmask だけが
 * 行く。番号の範囲は 1 以上 NSIG 未満で、
 * 実在しない番号も集合には入れられる
 * (sigfillset が全ビットを立てるため)。
 * 実際に止まるのは実在する SIGINT / SIGTERM
 * だけで、SIGKILL はカーネルが無視する */
int sigemptyset(sigset_t *set) {
    if (set == NULL) {
        errno = EINVAL;
        return -1;
    }
    *set = 0;
    return 0;
}

int sigfillset(sigset_t *set) {
    if (set == NULL) {
        errno = EINVAL;
        return -1;
    }
    /* NSIG 未満の全ビット。SIGKILL のビットも
     * 立つが、カーネル側で無視される */
    *set = (sigset_t)((1ULL << NSIG) - 1);
    return 0;
}

static int sigset_check(sigset_t *set, int sig) {
    if (set == NULL || sig < 1 || sig >= NSIG) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int sigaddset(sigset_t *set, int sig) {
    if (sigset_check(set, sig) < 0)
        return -1;
    *set |= (sigset_t)(1ULL << sig);
    return 0;
}

int sigdelset(sigset_t *set, int sig) {
    if (sigset_check(set, sig) < 0)
        return -1;
    *set &= ~(sigset_t)(1ULL << sig);
    return 0;
}

int sigismember(sigset_t *set, int sig) {
    if (sigset_check(set, sig) < 0)
        return -1;
    return (*set & (sigset_t)(1ULL << sig)) != 0;
}

/* sigprocmask: how をカーネルの形へ写す。
 * SIG_BLOCK (1) -> 0、SIG_UNBLOCK (2) -> 1、
 * SIG_SETMASK (3) -> 2。set が NULL なら
 * how によらず問い合わせのみ (-1) で、
 * POSIX の「how は無視される」に合わせる。
 * 戻り値は変更前のマスクで、oset へ入れる。
 * 不正な how はここで弾く (カーネルも -1 を
 * 返すが、マスクの値と見分けが付かない
 * ため)。問い合わせのみで how が不正でも
 * POSIX どおり成功させる */
int sigprocmask(int how, sigset_t *set,
                sigset_t *oset) {
    int khow;
    long prev;
    if (set == NULL) {
        khow = -1;
        prev = kosaba_sig_mask(khow, 0);
    } else {
        if (how == SIG_BLOCK)
            khow = 0;
        else if (how == SIG_UNBLOCK)
            khow = 1;
        else if (how == SIG_SETMASK)
            khow = 2;
        else {
            errno = EINVAL;
            return -1;
        }
        prev = kosaba_sig_mask(khow, *set);
    }
    if (prev < 0) {
        errno = EINVAL;
        return -1;
    }
    if (oset != NULL)
        *oset = (sigset_t)prev;
    return 0;
}

/* sys_signame の表。実在する3種だけ名前を持ち、
 * 他は NULL。ポインタ配列の初期化子が言語に
 * 無いので、初回に組み立てる */
char **kosaba_signame_table(void) {
    static char *table[NSIG];
    static int built;
    if (!built) {
        built = 1;
        table[SIGINT] = "INT";
        table[SIGKILL] = "KILL";
        table[SIGTERM] = "TERM";
    }
    return table;
}
