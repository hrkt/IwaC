/* err.c -- warn / err 一族 (設計は doc/libc.md)
 *
 * 表示は stderr へ。stderr はバッファなし
 * なので、stdout の溜まった分より先に出る
 * ことがある (BSD と同じ約束)。
 */
#include <err.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <errno.h>

char *__progname = "prog";

static void vwarn(char *fmt, va_list ap, int use_errno) {
    int saved;
    saved = errno;
    fprintf(stderr, "%s: ", __progname);
    if (fmt != NULL)
        vfprintf(stderr, fmt, ap);
    if (use_errno)
        fprintf(stderr, ": %s", strerror(saved));
    fprintf(stderr, "\n");
}

void warn(char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vwarn(fmt, ap, 1);
    va_end(ap);
}

void warnx(char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vwarn(fmt, ap, 0);
    va_end(ap);
}

void err(int eval, char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vwarn(fmt, ap, 1);
    va_end(ap);
    exit(eval);
}

void errx(int eval, char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vwarn(fmt, ap, 0);
    va_end(ap);
    exit(eval);
}
