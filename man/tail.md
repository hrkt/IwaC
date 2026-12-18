# tail - ファイルの末尾を表示する

## Synopsis

```
tail [-f | -r] [-b number | -c number | -n number] [file ...]
tail [+/-number[lbc][fr]] [file ...]
```

## Description

tail は各ファイルの末尾を表示する。ファイルが
なければ標準入力を読む。複数ファイルのときは
ファイルごとに `==> 名前 <==` の見出しが付く。

- `-n number`: 末尾の number 行 (既定は 10 行)
- `-c number`: 末尾の number バイト
- `-b number`: 末尾の number ブロック (512 バイト単位)
- `+number`: number 行目から末尾まで
- `-r`: 行を逆順に表示する。number を伴えば
  末尾の number 行を逆順に表示する
- `-f`: ファイルの末尾に留まり、追記された分を
  表示し続ける

旧形式 `tail -20 file`、`tail +5 file`、
`tail -20r file` も使える。

## Standards

POSIX の tail に準拠する。`-r` と `-b` は
POSIX にはない BSD の拡張。

実装は OpenBSD の tail (2008 年頃の版) の移植で、
userland/ports/tail/ にある。KosabaOS には kqueue が
ないため、`-f` は sleep で間隔を空けて読み直す
経路で動く。
