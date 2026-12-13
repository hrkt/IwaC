/* getopt.c -- コマンドラインのオプション解析
 * (設計は doc/libc.md)
 *
 * POSIX の素直な形: 短いオプションだけ、
 * 引数はくっついても離れていてもよい、
 * "--" で終わり、オプションでない引数が
 * 来たらそこで終わる (並び替えはしない)。
 * 知らないオプションと引数不足は '?' を
 * 返し、opterr が立っていれば stderr へ
 * 知らせる。optstring の先頭が ':' なら
 * 知らせず、引数不足は ':' を返す。
 */
#include <unistd.h>
#include <stdio.h>
#include <string.h>

char *optarg;
int optind = 1;
int opterr = 1;
int optopt;

/* 次に見る文字の位置 (argv[optind] の中)。
 * 0 なら新しい引数から */
static int nextchar;

int getopt(int argc, char **argv, char *optstring) {
    char *arg;
    char *p;
    int c;
    int quiet;
    optarg = NULL;
    quiet = 0;
    if (optstring[0] == ':') {
        quiet = 1;
        optstring = optstring + 1;
    }
    if (optind >= argc)
        return -1;
    arg = argv[optind];
    if (nextchar == 0) {
        if (arg[0] != '-' || arg[1] == 0)
            return -1;
        if (arg[1] == '-' && arg[2] == 0) {
            optind = optind + 1;
            return -1;
        }
        nextchar = 1;
    }
    c = arg[nextchar];
    nextchar = nextchar + 1;
    if (arg[nextchar] == 0) {
        optind = optind + 1;
        nextchar = 0;
    }
    p = strchr(optstring, c);
    if (p == NULL || c == ':') {
        optopt = c;
        if (opterr && !quiet)
            fprintf(stderr, "%s: unknown option -- %c\n",
                    argv[0], c);
        return '?';
    }
    if (p[1] == ':') {
        /* 引数が要る */
        if (nextchar != 0) {
            optarg = arg + nextchar;
            optind = optind + 1;
            nextchar = 0;
        } else if (optind < argc) {
            optarg = argv[optind];
            optind = optind + 1;
        } else {
            optopt = c;
            if (opterr && !quiet)
                fprintf(stderr,
                        "%s: option requires an argument -- %c\n",
                        argv[0], c);
            if (quiet)
                return ':';
            return '?';
        }
    }
    return c;
}
