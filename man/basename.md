# basename(1) / basename(3)

## 名前

basename - パスの末尾の要素を取り出す

## 書式

```
basename string [suffix]
char *basename(char *path);
```

## 説明

string の末尾の / を取り除き、最後の /
より後ろを出す。suffix があれば、末尾と
一致する分を取り除く。

関数の形は POSIX の basename で、空文字列
や NULL では "."、全部 / なら "/" を返す。
引数は書き換えず、静的バッファへの
ポインタを返す。dirname とはバッファが
別なので、両方の結果を同時に持てる。
PATH_MAX を超えるパスは ENAMETOOLONG で
NULL を返す。

## 準拠

POSIX の basename に準拠する形で、
コマンドは OpenBSD の本体を移植し、
関数は libc で自作したもの。
