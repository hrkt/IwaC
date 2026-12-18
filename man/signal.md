# signal(3) / kill(2)

## 名前

signal - シグナルの動作を設定する
kill - ジョブへシグナルを送る

## 書式

```c
#include <signal.h>

sighandler_t signal(int sig, sighandler_t handler);
int kill(int job, int sig);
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

kill は job 番号 (1〜4) のジョブへ sig を
送る。第1引数は PID ではない。成功で 0、
失敗で -1。ジョブ番号が範囲外なら errno は
ESRCH、sig が3種以外なら EINVAL。
sig が 0 のときは存在確認のつもりで、
ジョブ番号の範囲だけ見て 0 を返す
(実際にジョブがあるかは確かめていない)。

SIGPIPE は名前だけある。signal(SIGPIPE, ...)
は受け付けて何もしない (パイプの書き込み先
が閉じてもシグナルは来ない)。

raise は無い。自分宛てに送る口が OS に
無いため。

## 準拠

POSIX の signal / kill の形に合わせた
独自実装。準拠していない部分:

- シグナルは SIGINT / SIGKILL / SIGTERM の
  3種だけ。他の番号は EINVAL
- 捕捉してもハンドラは呼ばれない。
  保留フラグ + EINTR 型で、確認は
  sig_take_pending (独自の口) で行う
- kill の対象は PID ではなくジョブ番号。
  負数 (プロセスグループ) と 0 (自グループ)
  は使えない
- kill(job, 0) は存在を確かめていない
- raise、sigaction、sigprocmask 等は無い
- sys_signame は "INT" / "KILL" / "TERM"
  だけ名前を持ち、他は NULL。NSIG は 16
