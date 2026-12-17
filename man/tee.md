# tee - 標準入力をファイルと標準出力へ写す

## Synopsis

```
tee [-ai] [file ...]
```

## Description

標準入力を標準出力と各ファイルへ写す。
`-a` は追記、`-i` は SIGINT を無視する
(シグナルの実体がまだ無いため `-i` は
受け付けるだけ)。

## Standards

POSIX の tee に準拠する。OpenBSD の本体を
移植したもの。
