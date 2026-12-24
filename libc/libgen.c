/* libgen.c -- basename / dirname (自作)
 *
 * chmod 束移植 (2026-12-24) で追加。
 * 振る舞いは POSIX の basename / dirname の
 * 規定に従う:
 * - 空文字列や NULL は "."
 * - 末尾の / は取り除く
 * - 全部 / なら basename は "/"、dirname も "/"
 * - / が無ければ dirname は "."
 * POSIX は引数を書き換えてよいとするが、
 * ここでは書き換えず静的バッファへ写す。
 * basename と dirname でバッファを分けるので
 * 両方の結果を同時に持てる。再入はしない。
 * PATH_MAX を超えるパスは ENAMETOOLONG で
 * NULL を返す。
 */
#include <libgen.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

static char base_buf[PATH_MAX];
static char dir_buf[PATH_MAX];

/* 末尾の / を落とした長さを返す。
 * 全部 / のときは 1 (根そのもの) */
static long strip_trailing(char *path) {
    long n;
    n = strlen(path);
    while (n > 1 && path[n - 1] == '/')
        n = n - 1;
    return n;
}

char *basename(char *path) {
    long n;
    long start;
    long i;
    if (path == NULL || path[0] == 0) {
        strcpy(base_buf, ".");
        return base_buf;
    }
    n = strip_trailing(path);
    if (n == 1 && path[0] == '/') {
        strcpy(base_buf, "/");
        return base_buf;
    }
    start = n;
    while (start > 0 && path[start - 1] != '/')
        start = start - 1;
    if (n - start >= PATH_MAX) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    for (i = 0; i < n - start; i++)
        base_buf[i] = path[start + i];
    base_buf[n - start] = 0;
    return base_buf;
}

char *dirname(char *path) {
    long n;
    long end;
    long i;
    if (path == NULL || path[0] == 0) {
        strcpy(dir_buf, ".");
        return dir_buf;
    }
    n = strip_trailing(path);
    /* 末尾の要素を落とす */
    end = n;
    while (end > 0 && path[end - 1] != '/')
        end = end - 1;
    if (end == 0) {
        /* / が無い */
        strcpy(dir_buf, ".");
        return dir_buf;
    }
    /* 残りの末尾の / を落とす。根だけなら "/" */
    while (end > 1 && path[end - 1] == '/')
        end = end - 1;
    if (end >= PATH_MAX) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    for (i = 0; i < end; i++)
        dir_buf[i] = path[i];
    dir_buf[end] = 0;
    return dir_buf;
}
