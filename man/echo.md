# echo - 引数を表示する

## Synopsis

```
echo [-n] [string ...]
```

## Description

引数を空白で区切って表示し、改行する。
`-n` で改行を省く。`\c`、`\n`、`\t` 等の
エスケープも解釈する (OpenBSD の形)。

## Standards

POSIX の echo に準拠する。エスケープ解釈は
BSD の拡張。OpenBSD の本体を移植したもの。
