# kill(1)

## 名前

kill - ジョブへシグナルを送る

## 書式

```
kill [-signal_number | -signal_name |
      -s signal_name] job ...
kill -l [exit_status]
```

## 説明

job 番号 (1〜4) のジョブへシグナルを送る。
対象は PID ではなくジョブ番号。Nish 内蔵の
方は nikill で、素の kill はこの外部版。

シグナルを指定しなければ SIGTERM。
名前は INT / KILL / TERM の3種だけで、
SIG の接頭辞を付けてもよい (-SIGINT、
-s sigterm 等、大文字小文字は問わない)。
番号でも指定できる (-9、-2、-15)。

`-l` は送れるシグナルの一覧を出す
(`INT KILL TERM`)。exit_status を付けると、
その終了ステータスに対応するシグナル名を
出す。例えば `kill -l 130` は INT と出す
(128 + 2 の形)。

終了ステータスは、全部送れたら 0、
送れないものがあれば 1。

## 準拠

POSIX の kill に準拠する形で、OpenBSD の
本体を移植したもの。割り切り:

- 対象は PID ではなくジョブ番号 (1〜4)
- シグナルは INT / KILL / TERM の3種だけ
- 負数の対象 (プロセスグループ) は無い
