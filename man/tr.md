# tr - 文字を置き換える

## Synopsis

```
tr [-Ccds] string1 [string2]
```

## Description

標準入力の文字を string1 から string2 へ
置き換えて標準出力へ書く。`-d` は削除、
`-s` は連続の圧縮、`-c` は補集合。
`a-z` の範囲、`[:upper:]` 等の文字クラス、
`[a*3]` の繰り返しが使える。

## Standards

POSIX の tr に準拠する。文字はバイト単位で
扱う (UTF-8 の日本語はバイトごとに置き換わる)。
OpenBSD の本体を移植したもの。
