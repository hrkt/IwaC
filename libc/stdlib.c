/* stdlib.c -- 汎用ユーティリティ (設計は doc/libc.md)
 *
 * exit は FILE のフラッシュが要るので
 * stdio.c 側にある。
 */
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <err.h>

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

/* strtol -- 文字列を long に変換する (POSIX)。
 * base 0 は接頭辞で 16/8/10 進を判定する。
 * 変換できなければ 0 で endptr は元の位置。
 * 範囲を超えたら LONG_MAX / LONG_MIN で
 * errno に ERANGE を入れる。 */
long strtol(char *s, char **endptr, int base) {
    char *p;
    long v;
    int neg;
    int any;
    int d;
    p = s;
    while (isspace(*p))
        p = p + 1;
    neg = 0;
    if (*p == 45) {
        neg = 1;
        p = p + 1;
    } else if (*p == 43) {
        p = p + 1;
    }
    if ((base == 0 || base == 16) && p[0] == 48 &&
        (p[1] == 120 || p[1] == 88)) {
        base = 16;
        p = p + 2;
    } else if (base == 0) {
        if (p[0] == 48)
            base = 8;
        else
            base = 10;
    }
    v = 0;
    any = 0;
    while (1) {
        if (*p >= 48 && *p <= 57)
            d = *p - 48;
        else if (*p >= 97 && *p <= 122)
            d = *p - 97 + 10;
        else if (*p >= 65 && *p <= 90)
            d = *p - 65 + 10;
        else
            break;
        if (d >= base)
            break;
        any = 1;
        if (v > (LONG_MAX - d) / base) {
            /* あふれ。残りの数字を読み飛ばす */
            while (isalnum(*p))
                p = p + 1;
            if (endptr)
                *endptr = p;
            errno = ERANGE;
            if (neg)
                return LONG_MIN;
            return LONG_MAX;
        }
        v = v * base + d;
        p = p + 1;
    }
    if (!any) {
        if (endptr)
            *endptr = s;
        return 0;
    }
    if (endptr)
        *endptr = p;
    if (neg)
        v = -v;
    return v;
}

/* ワード幅が同じなので strtol と同じ */
long strtoll(char *s, char **endptr, int base) {
    return strtol(s, endptr, base);
}

/* strtoul -- 文字列を unsigned long に変換する
 * (POSIX)。chmod 束移植 (2026-12-24) で追加。
 * 負号は符号なしで折り返す。範囲を超えたら
 * ULONG_MAX で errno に ERANGE を入れる。 */
unsigned long strtoul(char *s, char **endptr, int base) {
    char *p;
    unsigned long v;
    int neg;
    int any;
    int d;
    p = s;
    while (isspace(*p))
        p = p + 1;
    neg = 0;
    if (*p == 45) {
        neg = 1;
        p = p + 1;
    } else if (*p == 43) {
        p = p + 1;
    }
    if ((base == 0 || base == 16) && p[0] == 48 &&
        (p[1] == 120 || p[1] == 88)) {
        base = 16;
        p = p + 2;
    } else if (base == 0) {
        if (p[0] == 48)
            base = 8;
        else
            base = 10;
    }
    v = 0;
    any = 0;
    while (1) {
        if (*p >= 48 && *p <= 57)
            d = *p - 48;
        else if (*p >= 97 && *p <= 122)
            d = *p - 97 + 10;
        else if (*p >= 65 && *p <= 90)
            d = *p - 65 + 10;
        else
            break;
        if (d >= base)
            break;
        any = 1;
        if (v > (ULONG_MAX - d) / base) {
            while (isalnum(*p))
                p = p + 1;
            if (endptr)
                *endptr = p;
            errno = ERANGE;
            return ULONG_MAX;
        }
        v = v * base + d;
        p = p + 1;
    }
    if (!any) {
        if (endptr)
            *endptr = s;
        return 0;
    }
    if (endptr)
        *endptr = p;
    if (neg)
        v = -v;
    return v;
}

/* ワード幅が同じなので strtoul と同じ */
unsigned long strtoull(char *s, char **endptr, int base) {
    return strtoul(s, endptr, base);
}

/* getenv はここに置く。environ の実体と
 * setenv 一族は libc/env.c にあり、env.c を
 * リンクしないプログラムでは environ が NULL
 * のままなので、getenv は常に NULL を返す
 * (従来の受け口と同じ振る舞い)。env.c を
 * リンクすれば実体を読むようになる。
 * getenv だけを分けたのは、ls のように読む
 * だけの利用者が env.c 無しでもリンクできる
 * ようにするためである */
char *getenv(char *name) {
    int i;
    int j;
    if (name == NULL || name[0] == 0 || environ == NULL)
        return 0;
    for (i = 0; environ[i] != NULL; i++) {
        for (j = 0; name[j] != 0; j++) {
            if (environ[i][j] != name[j])
                break;
        }
        if (name[j] == 0 && environ[i][j] == 61)
            return environ[i] + j + 1;
    }
    return 0;
}

/* strtonum -- 範囲つきの数値変換 (OpenBSD)。
 * 失敗したら errstrp に理由を入れて 0 */
long long strtonum(char *nptr, long long minval,
                   long long maxval, char **errstrp) {
    char *end;
    long v;
    if (errstrp)
        *errstrp = 0;
    errno = 0;
    v = strtol(nptr, &end, 10);
    if (errno == ERANGE || v < minval || v > maxval) {
        if (errstrp)
            *errstrp = "out of range";
        return 0;
    }
    if (end == nptr || *end != 0) {
        if (errstrp)
            *errstrp = "invalid";
        return 0;
    }
    return v;
}

/* ブロック大きさの目安。環境変数 BLOCKSIZE は
 * 読まず、512 固定 (ls -s の表示用) */
char *getbsize(int *headerlenp, long *blocksizep) {
    if (headerlenp)
        *headerlenp = 0;
    if (blocksizep)
        *blocksizep = 512;
    return 0;
}


/* assert の失敗。理由の文字列化は言語に無いので
 * 固定の文面で止める */
void __assert_fail(void) {
    fprintf(stderr, "assertion failed\n");
    exit(1);
}

/* mbtowc / mblen / wctomb はロケールに従うため
 * libc/locale.c にある (設計は
 * doc/locale-design.md) */
