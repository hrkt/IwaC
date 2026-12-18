# rmdir(1)

## 名前

rmdir - 空のディレクトリを消す

## 書式

```
rmdir [-p] directory ...
```

## 説明

空の directory を消す。-p で親の
ディレクトリも順に消す (空でなくなった
所で止まってエラーになる)。

## 準拠

POSIX の rmdir に準拠する形で、OpenBSD の
本体を移植したもの。
