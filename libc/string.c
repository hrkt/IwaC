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

char *strncat(char *dst, char *src, size_t n) {
    size_t dlen;
    size_t i;
    dlen = strlen(dst);
    for (i = 0; i < n && src[i] != 0; i++)
        dst[dlen + i] = src[i];
    dst[dlen + i] = 0;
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

char *strrchr(char *s, int c) {
    char *found;
    size_t i;
    found = NULL;
    i = 0;
    while (1) {
        if (s[i] == c)
            found = s + i;
        if (s[i] == 0)
            return found;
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

/* strmode -- モードを "-rwxr-xr-x " の形にする
 * (BSD)。bp は 12 バイト以上。最後は空白と
 * 終端で、ls -l がそのまま印字する */
void strmode(int mode, char *bp) {
    int i;
    char *perm;
    if ((mode & 0170000) == 0040000)
        bp[0] = 'd';
    else if ((mode & 0170000) == 0120000)
        bp[0] = 'l';
    else if ((mode & 0170000) == 0020000)
        bp[0] = 'c';
    else if ((mode & 0170000) == 0060000)
        bp[0] = 'b';
    else if ((mode & 0170000) == 0010000)
        bp[0] = 'p';
    else if ((mode & 0170000) == 0140000)
        bp[0] = 's';
    else
        bp[0] = '-';
    perm = "rwxrwxrwx";
    for (i = 0; i < 9; i++) {
        if (mode & (0400 >> i))
            bp[1 + i] = perm[i];
        else
            bp[1 + i] = '-';
    }
    if (mode & 04000)
        bp[3] = (mode & 0100) ? 's' : 'S';
    if (mode & 02000)
        bp[6] = (mode & 0010) ? 's' : 'S';
    if (mode & 01000)
        bp[9] = (mode & 0001) ? 't' : 'T';
    bp[10] = ' ';
    bp[11] = 0;
}

static int lower_of(int c) {
    if (c >= 65 && c <= 90)
        return c + 32;
    return c;
}

int strcasecmp(char *a, char *b) {
    int i;
    i = 0;
    while (a[i] && lower_of(a[i]) == lower_of(b[i]))
        i = i + 1;
    return lower_of(a[i]) - lower_of(b[i]);
}

int strncasecmp(char *a, char *b, size_t n) {
    size_t i;
    i = 0;
    while (i < n && a[i] && lower_of(a[i]) == lower_of(b[i]))
        i = i + 1;
    if (i == n)
        return 0;
    return lower_of(a[i]) - lower_of(b[i]);
}

size_t strspn(char *s, char *accept) {
    size_t i;
    i = 0;
    while (s[i] && strchr(accept, s[i]))
        i = i + 1;
    return i;
}

size_t strcspn(char *s, char *reject) {
    size_t i;
    i = 0;
    while (s[i] && !strchr(reject, s[i]))
        i = i + 1;
    return i;
}

char *strsep(char **stringp, char *delim) {
    char *s;
    char *e;
    s = *stringp;
    if (s == 0)
        return 0;
    e = s + strcspn(s, delim);
    if (*e) {
        *e = 0;
        *stringp = e + 1;
    } else {
        *stringp = 0;
    }
    return s;
}

char *strstr(char *haystack, char *needle) {
    size_t n;
    n = strlen(needle);
    if (n == 0)
        return haystack;
    while (*haystack) {
        if (strncmp(haystack, needle, n) == 0)
            return haystack;
        haystack = haystack + 1;
    }
    return 0;
}

void bzero(void *s, size_t n) {
    memset(s, 0, n);
}

char *strpbrk(char *s, char *accept) {
    while (*s) {
        if (strchr(accept, *s))
            return s;
        s = s + 1;
    }
    return 0;
}
