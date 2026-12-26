# fileops(3)

## 名前

unlink, mkdir, rmdir, chmod, umask, access,
chdir, getcwd, rename, remove, realpath,
setmode, getmode - ファイル操作

## 書式

```
#include <unistd.h>
int unlink(char *path);
int rmdir(char *path);
int access(char *path, int mode);
int chdir(char *path);
char *getcwd(char *buf, size_t size);

#include <sys/stat.h>
int mkdir(char *path, mode_t mode);
int chmod(char *path, mode_t mode);
mode_t umask(mode_t mask);

#include <stdio.h>
int rename(char *oldpath, char *newpath);
int remove(char *path);

#include <stdlib.h>
char *realpath(char *path, char *resolved);
void *setmode(char *mode_str);
mode_t getmode(void *set, mode_t mode);
```

## 説明

KosabaOS のシステムコールへの写しが中心で、
実体は libc/file.c (umask の保持と open の
mode 適用は libc/kosaba_io.c)。

- unlink (12): ファイルを消す。ディレクトリは
  消せない
- mkdir (13): ディレクトリを作る。mode は
  umask で削って chmod (60) で付ける
- rmdir (14): 空のディレクトリを消す
- chdir (15) / getcwd (16): カレント
  ディレクトリの移動と取得
- chmod (60): モードを付ける。OS の検査は
  実行ビットだけだが、モード自体は記録される
- umask: プロセスごとの値として libc が持つ
  (初期値 022)。open の新規作成と mkdir が
  mode を削るのに使う
- access: stat のモードビットで判定する。
  F_OK は存在確認
- rename: OS に口が無いので、通常ファイルは
  コピー+unlink で移し、モードも写す。
  ディレクトリは EXDEV を返す (mv が
  cp+rm 経路へ落ちる)。宛先があれば
  置き換える。原子的ではない
- remove: ディレクトリなら rmdir、
  それ以外は unlink
- realpath: リンクが無いので字句的な
  正規化だけ (相対パスは getcwd とつなぎ、
  "." と ".." を畳む)。存在確認は stat で行う
- setmode / getmode: BSD のモード文字列解析。
  8進と [ugoa][+-=][rwxXst] のカンマつなぎを
  受ける。set は free できる

実体が無いもの (宣言だけ置く):

- symlink / mkfifo / mknod: ENOSYS
- chown / fchown / lchown: EPERM
- futimens / utimensat: 何もせず成功
  (時刻は保存されない)
- fchflags / chflagsat: EOPNOTSUPP
- fchmod: fd からパスが引けないので何もせず
  成功 (モードは open / mkdir / chmod の
  時点で付ける)。fchmodat は AT_FDCWD の
  ときだけ chmod へ写す
- fsync: カーネルの fsync (88) への写し。
  通常ファイルのみ
- ftruncate: カーネルの ftruncate (89) への
  写し。縮小・延長とも可
- flock: man/flock.md
- statfs / fstatfs: ENOSYS
- arc4random_buf: xorshift の簡易な乱数。
  暗号用途には使えない

errno は OS が理由を分けないので、
呼び出しの種類から大まかに割り当てる
(rmdir の失敗は ENOTEMPTY、mkdir の失敗は
EEXIST など)。正確な理由が要る場面では
stat で確かめること。

## 準拠

POSIX の形に合わせた独自実装。割り切りは
上の通り。setmode / getmode と
arc4random_buf は BSD の形。
