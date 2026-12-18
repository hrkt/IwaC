/* fgrep.c -- 固定文字列検索 (grep -F 相当)
 *
 * 正規表現は扱わない。パターンは文字列そのもの。
 * -e は改行区切りで複数、-f はファイルから読む。
 * POSIX の fgrep の範囲を目安に書いた自前実装。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <err.h>

#define MAX_PATTERNS 256

static char *patterns[MAX_PATTERNS];
static int npatterns;
static int iflag;
static int vflag;
static int xflag;
static int cflag;
static int lflag;
static int nflag;
static int qflag;
static int sflag;

static void
usage(void)
{
    fprintf(stderr,
        "usage: fgrep [-cinqsvx] [-e pattern] [-f file] [pattern] [file ...]\n");
    exit(2);
}

static void
add_pattern(char *p)
{
    if (npatterns >= MAX_PATTERNS)
        errx(2, "too many patterns");
    patterns[npatterns] = p;
    npatterns++;
}

/* 改行区切りの文字列をパターン列へ分ける */
static void
add_pattern_list(char *s)
{
    char *start;
    char *p;
    start = s;
    p = s;
    while (1) {
        if (*p == '\n' || *p == 0) {
            int last;
            last = (*p == 0);
            *p = 0;
            add_pattern(start);
            if (last)
                break;
            p++;
            start = p;
        } else {
            p++;
        }
    }
}

static void
add_pattern_file(char *path)
{
    FILE *fp;
    char *line;
    size_t cap;
    long len;
    fp = fopen(path, "r");
    if (fp == NULL)
        err(2, "%s", path);
    line = NULL;
    cap = 0;
    while ((len = getline(&line, &cap, fp)) >= 0) {
        char *copy;
        if (len > 0 && line[len - 1] == '\n') {
            len--;
            line[len] = 0;
        }
        copy = malloc(len + 1);
        if (copy == NULL)
            err(2, "malloc");
        strcpy(copy, line);
        add_pattern(copy);
    }
    fclose(fp);
}

static int
eq_char(int a, int b)
{
    if (iflag) {
        a = tolower(a);
        b = tolower(b);
    }
    return a == b;
}

/* line (改行を除く長さ len) がパターンに当たるか */
static int
match_one(char *line, long len, char *pat)
{
    long plen;
    long i;
    long j;
    plen = strlen(pat);
    if (xflag) {
        if (plen != len)
            return 0;
        for (i = 0; i < len; i++) {
            if (!eq_char(line[i], pat[i]))
                return 0;
        }
        return 1;
    }
    if (plen == 0)
        return 1;
    for (i = 0; i + plen <= len; i++) {
        int ok;
        ok = 1;
        for (j = 0; j < plen; j++) {
            if (!eq_char(line[i + j], pat[j])) {
                ok = 0;
                break;
            }
        }
        if (ok)
            return 1;
    }
    return 0;
}

static int
match_line(char *line, long len)
{
    int i;
    for (i = 0; i < npatterns; i++) {
        if (match_one(line, len, patterns[i]))
            return 1;
    }
    return 0;
}

/* 戻り値: 当たった行数。開けないとき -1 */
static long
search(FILE *fp, char *name, int show_name)
{
    char *line;
    size_t cap;
    long len;
    long lineno;
    long hits;
    line = NULL;
    cap = 0;
    lineno = 0;
    hits = 0;
    while ((len = getline(&line, &cap, fp)) >= 0) {
        long body;
        int hit;
        lineno++;
        body = len;
        if (body > 0 && line[body - 1] == '\n')
            body--;
        hit = match_line(line, body);
        if (vflag)
            hit = !hit;
        if (!hit)
            continue;
        hits++;
        if (qflag)
            return hits;
        if (lflag) {
            printf("%s\n", name);
            return hits;
        }
        if (cflag)
            continue;
        if (show_name)
            printf("%s:", name);
        if (nflag)
            printf("%ld:", lineno);
        fwrite(line, 1, len, stdout);
        if (len == 0 || line[len - 1] != '\n')
            printf("\n");
    }
    if (cflag) {
        if (show_name)
            printf("%s:", name);
        printf("%ld\n", hits);
    }
    return hits;
}

int
main(int argc, char **argv)
{
    int ch;
    int i;
    int nfiles;
    int any_hit;
    int any_err;
    while ((ch = getopt(argc, argv, "ce:f:ilnqsvx")) != -1) {
        if (ch == 'c')
            cflag = 1;
        else if (ch == 'e')
            add_pattern_list(optarg);
        else if (ch == 'f')
            add_pattern_file(optarg);
        else if (ch == 'i')
            iflag = 1;
        else if (ch == 'l')
            lflag = 1;
        else if (ch == 'n')
            nflag = 1;
        else if (ch == 'q')
            qflag = 1;
        else if (ch == 's')
            sflag = 1;
        else if (ch == 'v')
            vflag = 1;
        else if (ch == 'x')
            xflag = 1;
        else
            usage();
    }
    argc -= optind;
    argv += optind;
    if (npatterns == 0) {
        if (argc == 0)
            usage();
        add_pattern_list(argv[0]);
        argc--;
        argv++;
    }
    nfiles = argc;
    any_hit = 0;
    any_err = 0;
    if (nfiles == 0) {
        if (search(stdin, "(standard input)", 0) > 0)
            any_hit = 1;
    } else {
        for (i = 0; i < nfiles; i++) {
            FILE *fp;
            long hits;
            if (strcmp(argv[i], "-") == 0) {
                hits = search(stdin, "(standard input)", nfiles > 1);
            } else {
                fp = fopen(argv[i], "r");
                if (fp == NULL) {
                    if (!sflag)
                        warn("%s", argv[i]);
                    any_err = 1;
                    continue;
                }
                hits = search(fp, argv[i], nfiles > 1);
                fclose(fp);
            }
            if (hits > 0)
                any_hit = 1;
            if (qflag && any_hit)
                break;
        }
    }
    if (any_err && !any_hit)
        return 2;
    if (any_hit)
        return 0;
    return 1;
}
