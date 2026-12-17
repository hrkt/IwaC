# cut - 行の一部を切り出す

## Synopsis

```
cut -b list [-n] [file ...]
cut -c list [file ...]
cut -f list [-s] [-d delim] [file ...]
```

## Description

各行から list で指定したバイト (`-b`)、
文字 (`-c`)、フィールド (`-f`) を切り出す。
list は `1,3-5` の形。`-d` は区切り文字
(既定はタブ)、`-s` は区切りの無い行を省く。

## Standards

POSIX の cut に準拠する。文字はバイト単位で
数える。OpenBSD の本体を移植したもの。
