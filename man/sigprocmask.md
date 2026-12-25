# sigprocmask(2) / sigsetops(3)

## 名前

sigprocmask - シグナルマスクを変更・問い合わせる
sigemptyset / sigfillset / sigaddset /
sigdelset / sigismember - シグナル集合の操作

## 書式

```c
#include <signal.h>

int sigprocmask(int how, sigset_t *set,
                sigset_t *oset);
int sigemptyset(sigset_t *set);
int sigfillset(sigset_t *set);
int sigaddset(sigset_t *set, int sig);
int sigdelset(sigset_t *set, int sig);
int sigismember(sigset_t *set, int sig);
```

実体は libc/signal.c。リンクには signal.c と
kosaba_io.c が要る。

## 説明

シグナルマスクは、止めておくシグナルの集合
である。マスクに入っているシグナルが来ても
すぐには届かず、保留として覚えられる。
マスクから外した時点で届く (既定の動作なら
終了、捕捉なら保留フラグ + EINTR。
man/signal.md 参照)。マスクは実行単位ごと
にあり、exec の子とジョブは引き継ぐ。

sigprocmask は how でマスクを変える。

| how | 意味 |
|---|---|
| SIG_BLOCK | set のシグナルをマスクへ追加 |
| SIG_UNBLOCK | set のシグナルをマスクから解除 |
| SIG_SETMASK | マスクを set で置き換え |

set が NULL のときは変更せず問い合わせだけ
を行う (how は無視される)。oset が NULL で
なければ、変更前のマスクが oset に入る。
成功で 0、失敗で -1 を返し、errno に
EINVAL が入る (set が NULL でないのに how
が上の3つでないとき)。

SIGKILL は止められない。set に入っていても
黙って無視され、oset にも現れない。

典型的な使い方は、割り込まれたくない区間の
前後で全部止めて元に戻す形である
(Berkeley DB がこの形を使う)。

```c
sigset_t set, oset;
sigfillset(&set);
sigprocmask(SIG_BLOCK, &set, &oset);
/* 割り込まれたくない処理 */
sigprocmask(SIG_SETMASK, &oset, NULL);
```

sigemptyset は集合を空に、sigfillset は
全シグナル入りにする。sigaddset /
sigdelset は sig を集合へ加える / 外す。
sigismember は sig が集合に入っていれば 1、
いなければ 0 を返す。番号が 1 以上 NSIG
未満でないときや set が NULL のときは
-1 を返し、errno に EINVAL が入る。

sigset_t の内部表現はビット列そのもので、
ビット位置はシグナル番号に等しい
(SIGINT は 1<<2、SIGTERM は 1<<15)。
カーネルの sig_mask (syscall 85) のマスクと
同じ形である。

## 準拠

POSIX の sigprocmask / sigsetops の形に
合わせた独自実装。準拠していない部分:

- 実在するシグナルは SIGINT / SIGKILL /
  SIGTERM の3種だけで、実際に止まるのは
  SIGINT と SIGTERM だけ。集合には NSIG
  未満の全番号を入れられるが、実在しない
  番号のビットはカーネルが黙って無視する
- SIG_BLOCK / SIG_UNBLOCK / SIG_SETMASK の
  値は POSIX では規定されず、OpenBSD の値
  (1 / 2 / 3) に合わせた
- sigpending、sigsuspend、sigaction は無い。
  保留の確認は sig_take_pending
  (独自の口、man/signal.md) で行う
- スレッドは無いので pthread_sigmask も無い
