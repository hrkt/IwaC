# signal(3) / kill(2)

## 名前

signal - シグナルの動作を設定する
kill - プロセスへシグナルを送る
raise - 自分宛てにシグナルを送る

## 書式

```c
#include <signal.h>

sighandler_t signal(int sig, sighandler_t handler);
int kill(pid_t pid, int sig);
int raise(int sig);
int sig_take_pending(int sig);
int sig_get_disposition(int sig);
```

実体は libc/signal.c。リンクには signal.c と
kosaba_io.c が要る。

## 説明

KosabaOS のシグナルは3種だけある。

| 番号 | 名前 | 既定の動作 |
|---|---|---|
| 2 | SIGINT | 終了 (Ctrl-C) |
| 9 | SIGKILL | 終了 (設定変更不可) |
| 15 | SIGTERM | 終了 |

シグナルで終了したときの終了ステータスは
`-(100 + 番号)` (SIGINT なら -102)。

signal は sig の動作を設定し、前の動作を
返す。handler は SIG_DFL (既定)、SIG_IGN
(無視)、または関数ポインタ (捕捉)。
失敗したら SIG_ERR を返し、errno に EINVAL
が入る。SIGKILL の動作は変えられない。

捕捉は非同期ハンドラではない。登録した
関数は呼ばれず、シグナルは保留フラグに
残る。待ち (コンソール入力、sleep、パイプ
の読み書き) は中断されて EINTR で戻るので、
そこで sig_take_pending(sig) を呼んで保留を
確認する。保留があれば 1 を返して消し、
無ければ 0、失敗は -1。

```c
signal(SIGINT, handler);   /* 捕捉にする */
while (fgets(buf, sizeof buf, stdin) == NULL) {
    if (errno == EINTR && sig_take_pending(SIGINT))
        break;             /* Ctrl-C を受けた */
    clearerr(stdin);
}
```

getc / fgets / fread がシグナルで中断された
ときは EOF を返し、errno に EINTR が入る
(ferror も立つので、読み直す前に clearerr
が要る)。read / write は -1 で errno が
EINTR。sleep は要求秒数を返し、errno が
EINTR (眠り残しは分からない)。

sig_get_disposition(sig) は現在の動作を
0 (既定) / 1 (無視) / 2 (捕捉) で返す。
失敗は -1。

kill は pid のプロセスへ sig を送る。
PID は単調増加で再利用しない (getty=1、
clock=2、vtcon=3、Nish=4)。成功で 0、
失敗で -1。pid が 1 未満か、対象が
いなければ errno は ESRCH、sig が
0 と3種以外なら EINVAL。
sig が 0 のときはシグナルを送らず、
対象が存在するかだけ確かめる。

raise は自分宛てに sig を送る
(getpid + kill と同じ)。成功で 0、
失敗で -1。

SIGPIPE は名前だけある。signal(SIGPIPE, ...)
は受け付けて何もしない (パイプの書き込み先
が閉じてもシグナルは来ない)。


## 準拠

POSIX の signal / kill の形に合わせた
独自実装。準拠していない部分:

- シグナルは SIGINT / SIGKILL / SIGTERM の
  3種だけ。他の番号は EINVAL
- 捕捉してもハンドラは呼ばれない。
  保留フラグ + EINTR 型で、確認は
  sig_take_pending (独自の口) で行う
- kill の負数 (プロセスグループ) と
  0 (自グループ) は使えない (ESRCH)
- sigaction 等は無い。sigprocmask と
  sigset_t 一式はある (man/sigprocmask.md)
- sys_signame は "INT" / "KILL" / "TERM"
  だけ名前を持ち、他は NULL。NSIG は 16
