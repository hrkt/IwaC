/* signal.h -- シグナル (設計は doc/libc.md)
 *
 * KosabaOS のシグナルは SIGINT / SIGKILL /
 * SIGTERM の3種だけ。捕捉は非同期ハンドラ
 * ではなく保留フラグ + EINTR 型で、登録した
 * ハンドラ関数は呼ばれない。待ち (コンソール
 * 入力 / sleep / パイプ) が EINTR で戻ったら
 * sig_take_pending で保留を確認する形。
 * 詳細と割り切りは man/signal.md。
 *
 * 実体は libc/signal.c。OS への受け口は
 * kosaba_io.c の kosaba_sig_disposition /
 * kosaba_kill / kosaba_sig_mask で、
 * signal.c と一緒にリンクする。
 *
 * シグナルマスク (sigset_t 一式と
 * sigprocmask) はカーネルの sig_mask
 * (syscall 85、KosabaOS main 8c82219) へ
 * 写す。マスク中のシグナルは保留として
 * 覚えられ、解除時点で届く。SIGKILL は
 * 止められない (2026-12-25)。
 */
#ifndef SIGNAL_H
#define SIGNAL_H

#include <sys/types.h>

#define SIGINT 2
/* abort が上げる番号 (C17)。OS の実在する
 * 3種には入っていないので、raise は失敗し
 * abort は _exit(128 + SIGABRT) で終わる
 * (man/abort.md、2026-12-25) */
#define SIGABRT 6
#define SIGKILL 9
#define SIGPIPE 13
#define SIGTERM 15

/* 番号の範囲。実在するのは 2 / 9 / 15 だけで、
 * sys_signame の他の要素は NULL */
#define NSIG 16

typedef void (*sighandler_t)(int);
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)

sighandler_t signal(int sig, sighandler_t handler);

/* シグナルの集合。内部表現はビット列そのもの
 * で、ビット位置 = シグナル番号 (SIGINT は
 * 1<<2、SIGTERM は 1<<15)。カーネルの
 * sig_mask (syscall 85) のマスクと同じ形。
 * 実在するシグナルは 2 / 9 / 15 だけだが、
 * 集合としては全ビットを持てる */
typedef unsigned long long sigset_t;

/* sigprocmask の how。値は POSIX では
 * 規定されず実装依存。OpenBSD の値に
 * 合わせ、カーネルの how (0 / 1 / 2) へは
 * libc/signal.c で写す */
#define SIG_BLOCK 1
#define SIG_UNBLOCK 2
#define SIG_SETMASK 3

/* 集合の操作。成功で 0、失敗で -1
 * (errno は EINVAL)。sigemptyset は空に、
 * sigfillset は全シグナル入りにする。
 * add / del / ismember は番号が
 * 1 以上 NSIG 未満のものだけ受ける */
int sigemptyset(sigset_t *set);
int sigfillset(sigset_t *set);
int sigaddset(sigset_t *set, int sig);
int sigdelset(sigset_t *set, int sig);
int sigismember(sigset_t *set, int sig);

/* シグナルマスクの変更と問い合わせ。
 * set が NULL なら問い合わせだけ。
 * oset が NULL でなければ変更前のマスクが
 * 入る。SIGKILL は止められず、集合に
 * 入っていても黙って無視される。
 * 成功で 0、失敗で -1 (errno は EINVAL) */
int sigprocmask(int how, sigset_t *set,
                sigset_t *oset);

/* kill の第1引数は対象の PID。sig=0 は
 * 存在確認。man/signal.md 参照 */
int kill(pid_t pid, int sig);

/* 自分宛てにシグナルを送る
 * (getpid + kill)。man/signal.md 参照 */
int raise(int sig);

/* 独自の口: 保留シグナルの確認と消去。
 * 保留があれば 1、無ければ 0、失敗は -1 */
int sig_take_pending(int sig);

/* 独自の口: 現在の動作の問い合わせ。
 * 0 = 既定、1 = 無視、2 = 捕捉、失敗は -1 */
int sig_get_disposition(int sig);

/* BSD の sys_signame。ポインタ配列の初期化子が
 * 言語に無いので、表を組み立てる関数を
 * マクロで隠す。要素は "INT" / "KILL" /
 * "TERM" の3つだけで他は NULL */
char **kosaba_signame_table(void);
#define sys_signame (kosaba_signame_table())

#endif
