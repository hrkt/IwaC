# dirent - ディレクトリの列挙

## Synopsis

```c
#include <dirent.h>

DIR *opendir(char *name);
struct dirent *readdir(DIR *dirp);
int closedir(DIR *dirp);
void rewinddir(DIR *dirp);
```

## Description

opendir は name のディレクトリを開き、列挙用の
DIR を返す。失敗したら NULL を返し、errno に
理由が入る (無いとき ENOENT、ディレクトリで
ないとき ENOTDIR)。

readdir は次の要素を 1 件返す。終わったら NULL。
errno は終わりでは変わらないので、エラーと
終わりは errno を先に 0 にしてから呼ぶことで
区別できる。

struct dirent の中身:

- d_name — 要素名 (パスではなく名前だけ)
- d_namlen — d_name の長さ
- d_type — DT_REG (ファイル) か DT_DIR
  (ディレクトリ)
- d_ino — inode 相当。今は 0

返った dirent は DIR の中にあるので、次の
readdir や closedir で上書きされる。持ち続け
たいときは写すこと。

rewinddir は列挙を先頭へ戻す。closedir は
DIR を解放して 0 を返す。

## 割り切り

- OS 側の readdir システムコールは番号指定で
  1 件ずつ取る形のため、列挙の途中でファイルが
  増減すると番号がずれて、同じ要素が 2 回出たり
  飛んだりする
- 名前バッファは OS 側が 32 バイトのため、
  31 バイトを超える名前は切れる
- "." と ".." は出てこない
- d_ino は 0。実体が要るときは stat で取る

## Standards

POSIX の opendir / readdir / closedir /
rewinddir に準拠する。d_type と d_namlen は
BSD 拡張で、POSIX では d_name だけが保証される。
