# dirname(1) / dirname(3)

## 名前

dirname - パスの親の部分を取り出す

## 書式

```
dirname pathname
char *dirname(char *path);
```

## 説明

pathname の末尾の要素を取り除いた部分を
出す。/ が無ければ "."、根の直下なら
"/" になる。

関数の形は POSIX の dirname で、空文字列
や NULL では "." を返す。引数は書き換えず、
静的バッファへのポインタを返す。
basename とはバッファが別なので、両方の
結果を同時に持てる。PATH_MAX を超える
パスは ENAMETOOLONG で NULL を返す。

## 準拠

POSIX の dirname に準拠する形で、
コマンドは OpenBSD の本体を移植し、
関数は libc で自作したもの。
