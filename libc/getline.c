/* getline.c -- getline (設計は doc/libc.md)
 *
 * realloc を使うので stdio.c と分けた
 * (malloc 無しで stdio だけ使う形を壊さないため)。
 */
#include <stdio.h>
#include <stdlib.h>

/* getline -- 行を動的に確保して読む (POSIX)。
 * 戻りは読んだバイト数、EOF で -1 */
long getline(char **lineptr, size_t *n, FILE *fp) {
    long len;
    int c;
    if (*lineptr == NULL || *n == 0) {
        *n = 128;
        *lineptr = (char *)realloc(*lineptr, *n);
        if (*lineptr == NULL)
            return -1;
    }
    len = 0;
    while (1) {
        c = fgetc(fp);
        if (c == EOF)
            break;
        if (len + 2 > (long)*n) {
            *n = *n * 2;
            *lineptr = (char *)realloc(*lineptr, *n);
            if (*lineptr == NULL)
                return -1;
        }
        (*lineptr)[len] = c;
        len = len + 1;
        if (c == 10)
            break;
    }
    if (len == 0)
        return -1;
    (*lineptr)[len] = 0;
    return len;
}

/* fgetln -- 次の行へのポインタを返す (BSD)。
 * バッファは静的で、次の呼び出しで上書きされる。
 * *lenp に改行を含む長さが入る。EOF で NULL */
char *fgetln(FILE *fp, size_t *lenp) {
    static char *buf;
    static size_t cap;
    long len;
    len = getline(&buf, &cap, fp);
    if (len < 0)
        return NULL;
    *lenp = len;
    return buf;
}
