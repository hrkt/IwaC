# uniq - 隣り合う重複行をまとめる

## Synopsis

```
uniq [-cdu] [-f fields] [-s chars] [file]
```

## Description

隣り合う同じ行を 1 行にまとめる。
`-c` は回数を付ける、`-d` は重複した行だけ、
`-u` は重複しない行だけ。`-f` は先頭の
フィールド数、`-s` は文字数を比較から外す。
全体の重複を消すには sort と組み合わせる。

## Standards

POSIX の uniq に準拠する。OpenBSD の本体を
移植したもの。
