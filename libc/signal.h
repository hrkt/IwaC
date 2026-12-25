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
 * kosaba_kill で、signal.c と一緒に
 * リンクする。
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
