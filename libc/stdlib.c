/* stdlib.c -- 汎用ユーティリティ (設計は doc/libc.md)
 *
 * exit は FILE のフラッシュが要るので
 * stdio.c 側にある。
 */
#include <stdlib.h>
#include <ctype.h>

int atoi(char *s) {
    long v;
    int neg;
    v = 0;
    neg = 0;
    while (isspace(*s))
        s = s + 1;
    if (*s == 45) {
        neg = 1;
        s = s + 1;
    } else if (*s == 43) {
        s = s + 1;
    }
    while (isdigit(*s)) {
        v = v * 10 + (*s - 48);
        s = s + 1;
    }
    if (neg)
        v = -v;
    return v;
}

int abs(int v) {
    if (v < 0)
        return -v;
    return v;
}
