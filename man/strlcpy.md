# strlcpy, strlcat - サイズ付きの文字列コピーと連結

## Synopsis

```c
#include <string.h>

size_t strlcpy(char *dst, char *src, size_t size);
size_t strlcat(char *dst, char *src, size_t size);
```

## Description

strlcpy は src を dst へ写す。size は dst の
大きさで、末尾の NUL を含めて size バイトを
超えて書かない。size が 0 でなければ dst は
必ず NUL で終わる。

strlcat は src を dst の末尾へ繋ぐ。同じく
size を超えて書かず、dst は必ず NUL で終わる。

戻り値は、切り捨てが無かった場合の文字列の
長さ (strlcpy は strlen(src)、strlcat は
元の strlen(dst) + strlen(src))。戻り値が
size 以上なら切り捨てが起きている。

## Standards

POSIX にはない BSD の関数。OpenBSD の仕様に
準拠する。
