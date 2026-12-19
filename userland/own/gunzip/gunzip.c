/* gunzip.c -- gzip 形式の伸長 (自作、段0)
 *
 * 主成果物は libc の核 (deflate.h / deflate.c) で、
 * このコマンドは核の最初の利用者であり副産物。
 * 薄く保ち、本家 gzip の厚い機能 (多様な
 * オプション、一覧表示、再帰処理、時刻・所有者
 * の復元等) は自作で追いかけない。厚い機能が
 * 欲しくなったら BSD 系の移植で試す対象であり、
 * 自作コマンドを太らせる対象ではない
 * (doc/compression-design.md)。
 *
 * 名前は gunzip / zcat の素の名前を使う。名前の
 * 約束 (素の名前=本物の移植) の例外で、理由は
 * gzip 形式互換で相互運用できる自作であること。
 * fgrep の前例に倣う。argv[0] で切り替え、
 * usage とエラーも argv[0] に追随する。
 *
 * 参照仕様: RFC 1952 §2.2、§2.3。公開仕様を
 * 基準にクリーンルームで自作した。既存実装の
 * ソースは参照していない。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <deflate.h>

static char *prog;
static int opt_stdout;
static int opt_keep;
static int opt_force;
static int opt_test;

static void
usage(void)
{
    fprintf(stderr,
        "usage: %s [-cdfkt] [file ...]\n", prog);
    exit(1);
}

static char *
status_text(int r)
{
    if (r == DEFLATE_CHECKSUM_ERROR)
        return "checksum error";
    if (r == DEFLATE_TRUNCATED)
        return "unexpected end of file";
    return "invalid gzip data";
}

/* 核を回して in から out へ伸長する。out が
 * NULL なら検査のみで捨てる。成功で 0。 */
static int
expand(FILE *in, FILE *out, char *name)
{
    struct gzip_inflate *st;
    unsigned char *window;
    /* バッファは static に置く。大きなローカル
     * 配列を2つ並べるとフレームが大きくなり、
     * KosabaOS 上でスタック上端を踏んだため
     * (実測)。単一スレッドのコマンドなので
     * static でよい。 */
    static unsigned char ibuf[1024];
    static unsigned char obuf[1024];
    size_t n;
    size_t pos;
    size_t used;
    size_t produced;
    int finish;
    int r;

    st = malloc(sizeof(*st));
    window = malloc(DEFLATE_WINDOW_SIZE);
    if (st == NULL || window == NULL) {
        fprintf(stderr, "%s: %s: out of memory\n",
            prog, name);
        free(st);
        free(window);
        return 1;
    }
    gzip_inflate_init(st, window);
    r = DEFLATE_NEED_INPUT;
    while (r != DEFLATE_STREAM_END) {
        n = fread(ibuf, 1, sizeof(ibuf), in);
        if (n == 0 && ferror(in)) {
            fprintf(stderr, "%s: %s: read error\n",
                prog, name);
            free(st);
            free(window);
            return 1;
        }
        finish = feof(in) ? 1 : 0;
        pos = 0;
        while (1) {
            r = gzip_inflate(st, ibuf + pos, n - pos,
                finish, &used, obuf, sizeof(obuf),
                &produced);
            pos += used;
            if (produced > 0 && out != NULL) {
                if (fwrite(obuf, 1, produced, out) !=
                    produced) {
                    fprintf(stderr,
                        "%s: %s: write error\n",
                        prog, name);
                    free(st);
                    free(window);
                    return 1;
                }
            }
            if (r == DEFLATE_STREAM_END)
                break;
            if (r < 0) {
                fprintf(stderr, "%s: %s: %s\n",
                    prog, name, status_text(r));
                free(st);
                free(window);
                return 1;
            }
            if (r == DEFLATE_NEED_INPUT)
                break;
            /* OUTPUT_FULL は同じ入力で続ける */
        }
        if (finish && r != DEFLATE_STREAM_END) {
            fprintf(stderr, "%s: %s: %s\n", prog, name,
                status_text(DEFLATE_TRUNCATED));
            free(st);
            free(window);
            return 1;
        }
    }
    if (out != NULL && fflush(out) != 0) {
        fprintf(stderr, "%s: %s: write error\n",
            prog, name);
        free(st);
        free(window);
        return 1;
    }
    free(st);
    free(window);
    return 0;
}

static int
has_gz_suffix(char *name)
{
    size_t len;
    len = strlen(name);
    return len > 3 && strcmp(name + len - 3, ".gz") == 0;
}

static int
expand_file(char *name)
{
    FILE *in;
    FILE *out;
    struct stat sb;
    char outname[512];
    size_t len;
    int r;
    int answer;

    if (strcmp(name, "-") == 0)
        return expand(stdin, opt_test ? NULL : stdout,
            "stdin");
    in = fopen(name, "rb");
    if (in == NULL) {
        fprintf(stderr, "%s: %s: cannot open\n",
            prog, name);
        return 1;
    }
    if (stat(name, &sb) == 0 && S_ISDIR(sb.st_mode)) {
        fprintf(stderr, "%s: %s: is a directory\n",
            prog, name);
        fclose(in);
        return 1;
    }
    if (opt_stdout || opt_test) {
        r = expand(in, opt_test ? NULL : stdout, name);
        fclose(in);
        return r;
    }
    if (!has_gz_suffix(name)) {
        fprintf(stderr,
            "%s: %s: unknown suffix -- ignored\n",
            prog, name);
        fclose(in);
        return 1;
    }
    len = strlen(name) - 3;
    if (len >= sizeof(outname)) {
        fprintf(stderr, "%s: %s: name too long\n",
            prog, name);
        fclose(in);
        return 1;
    }
    memcpy(outname, name, len);
    outname[len] = 0;
    if (!opt_force && stat(outname, &sb) == 0) {
        if (!isatty(0)) {
            fprintf(stderr,
                "%s: %s already exists; use -f\n",
                prog, outname);
            fclose(in);
            return 1;
        }
        fprintf(stderr, "%s: %s already exists; "
            "overwrite? ", prog, outname);
        answer = getchar();
        if (answer != 'y' && answer != 'Y') {
            fclose(in);
            return 1;
        }
        while (answer != '\n' && answer != EOF)
            answer = getchar();
    }
    out = fopen(outname, "wb");
    if (out == NULL) {
        fprintf(stderr, "%s: %s: cannot create\n",
            prog, outname);
        fclose(in);
        return 1;
    }
    r = expand(in, out, name);
    fclose(in);
    if (fclose(out) != 0 && r == 0)
        r = 1;
    if (r != 0) {
        /* 途中まで書いた出力を成功として残さない。
         * 元ファイルは消さない。 */
        unlink(outname);
        return 1;
    }
    if (stat(name, &sb) == 0)
        chmod(outname, sb.st_mode & 0777);
    if (!opt_keep)
        unlink(name);
    return 0;
}

int
main(int argc, char **argv)
{
    int ch;
    int i;
    int status;
    char *base;
    char *slash;

    prog = argv[0];
    base = prog;
    slash = strrchr(prog, '/');
    if (slash != NULL)
        base = slash + 1;
    /* zcat の顔では標準出力へ出し、元を残す */
    if (strncmp(base, "zcat", 4) == 0) {
        opt_stdout = 1;
        opt_keep = 1;
    }
    while ((ch = getopt(argc, argv, "cdfkt")) != -1) {
        if (ch == 'c') {
            opt_stdout = 1;
            opt_keep = 1;
        } else if (ch == 'd') {
            /* 伸長が本業なので何もしない */
        } else if (ch == 'f') {
            opt_force = 1;
        } else if (ch == 'k') {
            opt_keep = 1;
        } else if (ch == 't') {
            opt_test = 1;
            opt_keep = 1;
        } else {
            usage();
        }
    }
    status = 0;
    if (optind >= argc) {
        status = expand(stdin,
            opt_test ? NULL : stdout, "stdin");
    } else {
        for (i = optind; i < argc; i++) {
            if (expand_file(argv[i]) != 0)
                status = 1;
        }
    }
    return status;
}
