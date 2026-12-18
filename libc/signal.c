/* signal.c -- シグナル (設計は doc/libc.md、
 * 仕様は man/signal.md)
 *
 * OS の口への写し:
 *   signal / sig_take_pending /
 *   sig_get_disposition
 *     -> syscall 28 (sig_disposition)
 *        a1: 0 既定 / 1 無視 / 2 捕捉 /
 *            -1 問い合わせ / 3 保留の確認と消去
 *   kill -> syscall 23 (job_kill)
 *        a0 はジョブ番号 (1〜4)、a1 は
 *        シグナル番号
 *
 * syscall そのものは kosaba_io.c の
 * kosaba_sig_disposition / kosaba_job_kill が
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

int kosaba_sig_disposition(int sig, int mode);
int kosaba_job_kill(int job, int sig);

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

int kill(int job, int sig) {
    int r;
    if (job < 1 || job > 4) {
        /* PID ではなくジョブ番号。負数は
         * プロセスグループの意味だが実体が無い */
        errno = ESRCH;
        return -1;
    }
    if (sig == 0) {
        /* 存在確認。OS の job_kill は a1=0 が
         * SIGKILL の意味なので素通しできない。
         * ジョブ番号の範囲だけ見て成功を返す
         * 割り切り (man/signal.md) */
        return 0;
    }
    if (sig != SIGINT && sig != SIGKILL &&
        sig != SIGTERM) {
        errno = EINVAL;
        return -1;
    }
    r = kosaba_job_kill(job, sig);
    if (r < 0) {
        errno = ESRCH;
        return -1;
    }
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
