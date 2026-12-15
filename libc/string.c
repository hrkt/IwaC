/* string.c -- 文字列とメモリ (設計は doc/libc.md)
 *
 * IwaC の言語で書く。消費者は入力にこのファイルを
 * 足す (libdashi と同じ形)。
 */
#include <string.h>

size_t strlen(char *s) {
    size_t n;
    n = 0;
    while (s[n] != 0)
        n = n + 1;
    return n;
}

char *strcpy(char *dst, char *src) {
    size_t i;
    i = 0;
    while (src[i] != 0) {
        dst[i] = src[i];
        i = i + 1;
    }
    dst[i] = 0;
    return dst;
}

char *strncpy(char *dst, char *src, size_t n) {
    size_t i;
    i = 0;
    while (i < n && src[i] != 0) {
        dst[i] = src[i];
        i = i + 1;
    }
    while (i < n) {
        dst[i] = 0;
        i = i + 1;
    }
    return dst;
}

char *strcat(char *dst, char *src) {
    strcpy(dst + strlen(dst), src);
    return dst;
}

int strcmp(char *a, char *b) {
    size_t i;
    i = 0;
    while (a[i] != 0 && a[i] == b[i])
        i = i + 1;
    return a[i] - b[i];
}

int strncmp(char *a, char *b, size_t n) {
    size_t i;
    i = 0;
    while (i < n && a[i] != 0 && a[i] == b[i])
        i = i + 1;
    if (i == n)
        return 0;
    return a[i] - b[i];
}

char *strchr(char *s, int c) {
    size_t i;
    i = 0;
    while (1) {
        if (s[i] == c)
            return s + i;
        if (s[i] == 0)
            return NULL;
        i = i + 1;
    }
}

void *memcpy(void *dst, void *src, size_t n) {
    char *d;
    char *s;
    size_t i;
    d = dst;
    s = src;
    for (i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

void *memmove(void *dst, void *src, size_t n) {
    char *d;
    char *s;
    size_t i;
    d = dst;
    s = src;
    if (d < s) {
        for (i = 0; i < n; i++)
            d[i] = s[i];
    } else {
        i = n;
        while (i > 0) {
            i = i - 1;
            d[i] = s[i];
        }
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    char *d;
    size_t i;
    d = dst;
    for (i = 0; i < n; i++)
        d[i] = c;
    return dst;
}

int memcmp(void *a, void *b, size_t n) {
    char *x;
    char *y;
    size_t i;
    x = a;
    y = b;
    for (i = 0; i < n; i++) {
        if (x[i] != y[i])
            return x[i] - y[i];
    }
    return 0;
}

/* strlcpy / strlcat (BSD): 戻り値は作ろうとした
 * 文字列の長さ。size が 0 でなければ必ず終端する */
size_t strlcpy(char *dst, char *src, size_t size) {
    size_t n = strlen(src);
    if (size > 0) {
        size_t c = n < size - 1 ? n : size - 1;
        for (size_t i = 0; i < c; i++)
            dst[i] = src[i];
        dst[c] = '\0';
    }
    return n;
}

size_t strlcat(char *dst, char *src, size_t size) {
    size_t d = strlen(dst);
    size_t n = strlen(src);
    if (d < size) {
        size_t room = size - d - 1;
        size_t c = n < room ? n : room;
        for (size_t i = 0; i < c; i++)
            dst[d + i] = src[i];
        dst[d + c] = '\0';
    }
    return d + n;
}
