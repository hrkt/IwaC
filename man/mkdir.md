# mkdir(1)

## 名前

mkdir - ディレクトリを作る

## 書式

```
mkdir [-p] [-m mode] directory ...
```

## 説明

directory を作る。-p で途中の
ディレクトリも作る (既にあっても
エラーにしない)。-m でモードを指定する
(8進、または [ugoa][+-=][rwxXst] の形)。

モードを指定しなければ 0777 を umask で
削ったものになる。

## 準拠

POSIX の mkdir に準拠する形で、OpenBSD の
本体を移植したもの。
