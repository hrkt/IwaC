/* strdup.c -- malloc が要る文字列と書式出力
 * (設計は doc/libc.md)
 *
 * stdio.c / string.c だけを使う利用者に
 * malloc への依存を増やさないよう分けた
 * (getline.c と同じ考え方)。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

char *strdup(char *s) {
    char *p;
    size_t n;
    n = strlen(s) + 1;
    p = malloc(n);
    if (p == NULL)
        return NULL;
    memcpy(p, s, n);
    return p;
}

char *strndup(char *s, size_t n) {
    char *p;
    size_t len;
    len = 0;
    while (len < n && s[len] != 0)
        len = len + 1;
    p = malloc(len + 1);
    if (p == NULL)
        return NULL;
    memcpy(p, s, len);
    p[len] = 0;
    return p;
}

int vasprintf(char **strp, char *fmt, va_list ap) {
    va_list ap2;
    char *buf;
    int len;
    /* va_list はただのポインタなので写しが取れる */
    ap2 = ap;
    len = vsnprintf(NULL, 0, fmt, ap2);
    if (len < 0)
        return -1;
    buf = malloc(len + 1);
    if (buf == NULL)
        return -1;
    vsnprintf(buf, len + 1, fmt, ap);
    *strp = buf;
    return len;
}

int asprintf(char **strp, char *fmt, ...) {
    va_list ap;
    int len;
    va_start(ap, fmt);
    len = vasprintf(strp, fmt, ap);
    va_end(ap);
    return len;
}
