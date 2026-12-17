/* signal.h -- シグナルの互換ヘッダ (設計は doc/libc.md)
 *
 * シグナルの実体はまだ無い。tee が SIGINT を
 * 無視する形だけ受ける仮実装で、signal は
 * 何もせず SIG_DFL を返す。
 */
#ifndef SIGNAL_H
#define SIGNAL_H

#define SIGINT 2
#define SIGPIPE 13
#define SIGTERM 15

typedef void (*sighandler_t)(int);
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)

sighandler_t signal(int sig, sighandler_t handler);

#endif
