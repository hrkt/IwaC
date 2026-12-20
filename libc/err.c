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

/* スタートアップ (v78): iwac の入口が main の前に
 * 呼ぶ約束 (kosaba_init)。BSD の crt0 が __progname
 * に argv[0] を入れるのと同じ仕事を、ここでやる。
 * envp はここでは使わない (environ の初期化は
 * libc/env.c の __kosaba_env_start が、リンク
 * されている場合だけ入口から呼ばれる)。
 * 移植する側は何もしなくてよい */
void kosaba_init(int argc, char *argv[], char **envp) {
    if (argc > 0 && argv != NULL && argv[0] != NULL)
        __progname = argv[0];
}

char *getprogname(void) {
    return __progname;
}

void setprogname(char *name) {
    __progname = name;
}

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

/* 理由を引数で渡す形。errno は変えない */
void warnc(int code, char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "%s: ", __progname);
    if (fmt != NULL) {
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, ": %s\n", strerror(code));
}

void errc(int eval, int code, char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "%s: ", __progname);
    if (fmt != NULL) {
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, ": %s\n", strerror(code));
    exit(eval);
}
