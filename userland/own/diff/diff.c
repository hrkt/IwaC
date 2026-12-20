/* diff.c -- 2ファイルの差分表示 (自作、段0)
 *
 * 主成果物は libc の核 (diffseq.h / diffseq.c、
 * Myers の線形空間版) で、このコマンドは核の
 * 利用者であり副産物。薄く保ち、厚い機能
 * (-D、-n、-I、-p、-x 等) は自作で追いかけ
 * ない。厚い機能が欲しくなったら BSD 系の
 * 移植で試す対象であり、自作コマンドを
 * 太らせる対象ではない (doc/diff-inventory.md)。
 *
 * 名前は素の diff を使う。名前の約束 (素の
 * 名前=本物の移植) の例外で、理由は POSIX の
 * 範囲で形式互換・相互運用できる自作である
 * こと。fgrep、gzip の前例に倣う。
 *
 * 参照仕様: POSIX の diff ユーティリティ仕様
 * (オプション、既定の normal 形式、最小の
 * 変更リスト、終了ステータス 0/1/2、片方
 * ディレクトリの扱い)。unified 形式と -q、-a、
 * -L は広く使われる拡張として持つ。公開仕様を
 * 基準にクリーンルームで自作した。既存 diff の
 * 実装ソースは参照していない。
 *
 * 段0の範囲: 2ファイル比較、normal 既定、
 * -u / -U n、-q、-a、-L label、stdin (-)、
 * 片方ディレクトリ、バイナリ判定、末尾改行
 * なしの表示。-r、-c / -C、-e / -f、-b / -w /
 * -i 等は段1以降 (man diff)。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <diffseq.h>

static char *prog;
static int opt_unified;
static long opt_context;
static int opt_quiet;
static int opt_text;
static char *label1;
static char *label2;

struct line {
    uint32_t off;
    uint32_t len;
    uint32_t id;
};

struct input {
    char *name;
    unsigned char *data;
    size_t size;
    struct line *lines;
    size_t nlines;
    int binary;
};

static void
usage(void)
{
    fprintf(stderr,
        "usage: %s [-aqu] [-U n] [-L label] "
        "file1 file2\n", prog);
    exit(2);
}

static void
die_nomem(void)
{
    fprintf(stderr, "%s: out of memory\n", prog);
    exit(2);
}

static void *
xmalloc(size_t n)
{
    void *p;

    if (n == 0)
        n = 1;
    p = malloc(n);
    if (p == NULL)
        die_nomem();
    return p;
}

static void *
xrealloc(void *ptr, size_t n)
{
    void *p;

    if (n == 0)
        n = 1;
    p = realloc(ptr, n);
    if (p == NULL)
        die_nomem();
    return p;
}

/* 入力を全部読む。name が "-" なら標準入力。
 * 読めなければ NULL を返し、errno を残す。 */
static int
read_input(struct input *in, char *name)
{
    FILE *fp;
    size_t cap;
    size_t n;
    size_t got;

    in->name = name;
    in->data = NULL;
    in->size = 0;
    in->lines = NULL;
    in->nlines = 0;
    in->binary = 0;
    if (strcmp(name, "-") == 0) {
        fp = stdin;
    } else {
        fp = fopen(name, "rb");
        if (fp == NULL)
            return -1;
    }
    cap = 8192;
    in->data = xmalloc(cap);
    for (;;) {
        if (in->size == cap) {
            cap = cap * 2;
            in->data = xrealloc(in->data, cap);
        }
        got = fread(in->data + in->size, 1,
            cap - in->size, fp);
        in->size += got;
        if (got == 0) {
            if (ferror(fp)) {
                if (fp != stdin)
                    fclose(fp);
                return -1;
            }
            break;
        }
    }
    if (fp != stdin)
        fclose(fp);
    /* バイナリ判定は NUL バイトの有無
     * (自前判断。POSIX では実装定義)。 */
    for (n = 0; n < in->size; n++) {
        if (in->data[n] == 0) {
            in->binary = 1;
            break;
        }
    }
    return 0;
}

/* 行に分ける。行は改行まで (改行を含む)。
 * 末尾改行なしの最終行も1行として持つ。
 * 改行の有無は行の同一性に含めるので、
 * "abc" と "abc\n" は違う行になる。 */
static void
split_lines(struct input *in)
{
    size_t i;
    size_t start;
    size_t cap;

    cap = 256;
    in->lines = xmalloc(cap * sizeof(struct line));
    in->nlines = 0;
    start = 0;
    for (i = 0; i < in->size; i++) {
        if (in->data[i] == '\n') {
            if (in->nlines == cap) {
                cap = cap * 2;
                in->lines = xrealloc(in->lines,
                    cap * sizeof(struct line));
            }
            in->lines[in->nlines].off =
                (uint32_t)start;
            in->lines[in->nlines].len =
                (uint32_t)(i + 1 - start);
            in->lines[in->nlines].id = 0;
            in->nlines++;
            start = i + 1;
        }
    }
    if (start < in->size) {
        if (in->nlines == cap) {
            cap = cap * 2;
            in->lines = xrealloc(in->lines,
                cap * sizeof(struct line));
        }
        in->lines[in->nlines].off = (uint32_t)start;
        in->lines[in->nlines].len =
            (uint32_t)(in->size - start);
        in->lines[in->nlines].id = 0;
        in->nlines++;
    }
}

/* 行の intern。同一行に同じ ID を振り、核へは
 * ID 列を渡す。ハッシュ表は開番地法で、衝突は
 * バイト列の比較で解くので、ハッシュ値の衝突が
 * 同一性の誤判定になることはない。 */
struct intern {
    unsigned char *ptr;
    uint32_t len;
    uint32_t id;
};

static uint32_t
hash_bytes(unsigned char *ptr, uint32_t len)
{
    uint32_t h;
    uint32_t i;

    /* FNV-1a (一般的なハッシュ。自前判断)。
     * 初期値 2166136261 はリテラルの上限を
     * 超えるので負数経由で作る。 */
    h = (uint32_t)-2128831035;
    for (i = 0; i < len; i++) {
        h = h ^ ptr[i];
        h = h * 16777619;
    }
    return h;
}

static uint32_t
intern_lines(struct input *a, struct input *b)
{
    struct intern *table;
    size_t tsize;
    size_t mask;
    size_t i;
    uint32_t next_id;
    struct input *in;
    int side;

    tsize = 1024;
    while (tsize < (a->nlines + b->nlines) * 3 / 2 + 16)
        tsize = tsize * 2;
    mask = tsize - 1;
    table = xmalloc(tsize * sizeof(struct intern));
    for (i = 0; i < tsize; i++)
        table[i].ptr = NULL;
    next_id = 1;
    for (side = 0; side < 2; side++) {
        in = side == 0 ? a : b;
        for (i = 0; i < in->nlines; i++) {
            unsigned char *ptr;
            uint32_t len;
            uint32_t h;
            size_t slot;

            ptr = in->data + in->lines[i].off;
            len = in->lines[i].len;
            h = hash_bytes(ptr, len);
            slot = h & mask;
            while (table[slot].ptr != NULL) {
                if (table[slot].len == len &&
                    memcmp(table[slot].ptr, ptr,
                        len) == 0)
                    break;
                slot = (slot + 1) & mask;
            }
            if (table[slot].ptr == NULL) {
                table[slot].ptr = ptr;
                table[slot].len = len;
                table[slot].id = next_id;
                next_id++;
            }
            in->lines[i].id = table[slot].id;
        }
    }
    free(table);
    return next_id - 1;
}

/* 1行を接頭辞付きで出す。末尾改行が無ければ
 * 改行と印を足す (unified 形式の慣習)。 */
static void
print_line(struct input *in, size_t idx, char *prefix)
{
    struct line *ln;

    ln = in->lines + idx;
    fputs(prefix, stdout);
    fwrite(in->data + ln->off, 1, ln->len, stdout);
    if (ln->len == 0 ||
        in->data[ln->off + ln->len - 1] != '\n') {
        putchar('\n');
        printf("\\ No newline at end of file\n");
    }
}

/* 変更のまとまり。連続する非 EQUAL 演算を
 * a 側・b 側の範囲に直したもの。 */
struct group {
    uint32_t a0;
    uint32_t a1;
    uint32_t b0;
    uint32_t b1;
};

static size_t
collect_groups(struct diffseq_op *ops, size_t nops,
    struct group *groups)
{
    size_t i;
    size_t n;

    n = 0;
    i = 0;
    while (i < nops) {
        if (ops[i].kind == DIFFSEQ_EQUAL) {
            i++;
            continue;
        }
        groups[n].a0 = ops[i].a_pos;
        groups[n].b0 = ops[i].b_pos;
        while (i < nops &&
            ops[i].kind != DIFFSEQ_EQUAL) {
            groups[n].a1 =
                ops[i].a_pos + ops[i].a_len;
            groups[n].b1 =
                ops[i].b_pos + ops[i].b_len;
            i++;
        }
        n++;
    }
    return n;
}

/* normal 形式の行範囲。空の範囲は直前の行番号
 * で表す (POSIX の normal 形式)。 */
static void
print_range(uint32_t pos, uint32_t len)
{
    if (len == 0)
        printf("%u", pos);
    else if (len == 1)
        printf("%u", pos + 1);
    else
        printf("%u,%u", pos + 1, pos + len);
}

static void
print_normal(struct input *a, struct input *b,
    struct group *groups, size_t ngroups)
{
    size_t g;
    uint32_t i;
    uint32_t alen;
    uint32_t blen;
    char cmd;

    for (g = 0; g < ngroups; g++) {
        alen = groups[g].a1 - groups[g].a0;
        blen = groups[g].b1 - groups[g].b0;
        if (alen == 0)
            cmd = 'a';
        else if (blen == 0)
            cmd = 'd';
        else
            cmd = 'c';
        print_range(groups[g].a0, alen);
        putchar(cmd);
        print_range(groups[g].b0, blen);
        putchar('\n');
        for (i = groups[g].a0; i < groups[g].a1; i++)
            print_line(a, i, "< ");
        if (alen > 0 && blen > 0)
            printf("---\n");
        for (i = groups[g].b0; i < groups[g].b1; i++)
            print_line(b, i, "> ");
    }
}

/* unified 形式の行範囲。長さ1は省略し、長さ0は
 * 直前の行番号で表す。 */
static void
print_urange(uint32_t pos, uint32_t len)
{
    if (len == 1)
        printf("%u", pos + 1);
    else if (len == 0)
        printf("%u,0", pos);
    else
        printf("%u,%u", pos + 1, len);
}

static void
print_unified(struct input *a, struct input *b,
    struct group *groups, size_t ngroups,
    char *name1, char *name2)
{
    size_t g;
    size_t h;
    uint32_t ctx;
    uint32_t ha0;
    uint32_t ha1;
    uint32_t hb0;
    uint32_t hb1;
    uint32_t i;
    uint32_t j;

    ctx = (uint32_t)opt_context;
    /* ヘッダはラベル中心で時刻は出さない。
     * 壁時計と暦変換が無いための割り切り
     * (man diff)。 */
    printf("--- %s\n", name1);
    printf("+++ %s\n", name2);
    g = 0;
    while (g < ngroups) {
        /* 文脈が重なる変更を1つのハンクにまとめる */
        ha0 = groups[g].a0 > ctx ?
            groups[g].a0 - ctx : 0;
        hb0 = groups[g].b0 - (groups[g].a0 - ha0);
        ha1 = groups[g].a1 + ctx;
        if (ha1 > a->nlines)
            ha1 = (uint32_t)a->nlines;
        hb1 = groups[g].b1 + (ha1 - groups[g].a1);
        h = g;
        while (h + 1 < ngroups &&
            groups[h + 1].a0 - groups[h].a1 <=
                2 * ctx) {
            h++;
            ha1 = groups[h].a1 + ctx;
            if (ha1 > a->nlines)
                ha1 = (uint32_t)a->nlines;
            hb1 = groups[h].b1 + (ha1 - groups[h].a1);
        }
        printf("@@ -");
        print_urange(ha0, ha1 - ha0);
        printf(" +");
        print_urange(hb0, hb1 - hb0);
        printf(" @@\n");
        i = ha0;
        j = hb0;
        for (;;) {
            uint32_t ga0;
            uint32_t ga1;
            uint32_t gb0;
            uint32_t gb1;
            uint32_t k;

            if (g <= h) {
                ga0 = groups[g].a0;
                ga1 = groups[g].a1;
                gb0 = groups[g].b0;
                gb1 = groups[g].b1;
            } else {
                ga0 = ha1;
                ga1 = ha1;
                gb0 = hb1;
                gb1 = hb1;
            }
            while (i < ga0) {
                print_line(a, i, " ");
                i++;
                j++;
            }
            for (k = ga0; k < ga1; k++)
                print_line(a, k, "-");
            for (k = gb0; k < gb1; k++)
                print_line(b, k, "+");
            i = ga1;
            j = gb1;
            if (g > h)
                break;
            g++;
        }
    }
}

/* 2入力を比較して表示し、終了ステータス
 * (0 同一、1 差異、2 エラー) を返す。 */
static int
compare(struct input *a, struct input *b,
    char *name1, char *name2)
{
    uint32_t *a_ids;
    uint32_t *b_ids;
    struct diffseq_op *ops;
    struct group *groups;
    uint64_t *work;
    size_t nops;
    size_t ngroups;
    size_t i;
    uint32_t nids;
    int differ;
    int r;

    if (a->size == b->size &&
        (a->size == 0 ||
        memcmp(a->data, b->data, a->size) == 0))
        return 0;
    if (!opt_text && (a->binary || b->binary)) {
        if (opt_quiet)
            printf("Files %s and %s differ\n",
                name1, name2);
        else
            printf("Binary files %s and %s differ\n",
                name1, name2);
        return 1;
    }
    split_lines(a);
    split_lines(b);
    nids = intern_lines(a, b);
    a_ids = xmalloc((a->nlines + 1) * sizeof(uint32_t));
    b_ids = xmalloc((b->nlines + 1) * sizeof(uint32_t));
    for (i = 0; i < a->nlines; i++)
        a_ids[i] = a->lines[i].id;
    for (i = 0; i < b->nlines; i++)
        b_ids[i] = b->lines[i].id;
    ops = xmalloc((a->nlines + b->nlines + 1) *
        sizeof(struct diffseq_op));
    /* 共通の行が1つも無ければ、全削除+全挿入が
     * 最小で、核の二乗時間を避けられる
     * (自前判断)。 */
    differ = 1;
    nops = 0;
    if (a->nlines > 0 && b->nlines > 0) {
        unsigned char *seen;
        int common;

        seen = xmalloc(nids + 1);
        for (i = 0; i <= nids; i++)
            seen[i] = 0;
        for (i = 0; i < a->nlines; i++)
            seen[a_ids[i]] = 1;
        common = 0;
        for (i = 0; i < b->nlines; i++) {
            if (seen[b_ids[i]]) {
                common = 1;
                break;
            }
        }
        free(seen);
        if (!common) {
            ops[0].kind = DIFFSEQ_DELETE;
            ops[0].a_pos = 0;
            ops[0].a_len = (uint32_t)a->nlines;
            ops[0].b_pos = 0;
            ops[0].b_len = 0;
            ops[1].kind = DIFFSEQ_INSERT;
            ops[1].a_pos = (uint32_t)a->nlines;
            ops[1].a_len = 0;
            ops[1].b_pos = 0;
            ops[1].b_len = (uint32_t)b->nlines;
            nops = 2;
        }
    }
    if (nops == 0) {
        struct diffseq_job job;

        work = xmalloc(diffseq_work_words(a->nlines,
            b->nlines) * sizeof(uint64_t));
        job.ops = ops;
        job.ops_cap = a->nlines + b->nlines + 1;
        job.ops_len = 0;
        job.work = work;
        job.work_words = diffseq_work_words(
            a->nlines, b->nlines);
        r = diffseq(a_ids, a->nlines, b_ids,
            b->nlines, &job);
        nops = job.ops_len;
        free(work);
        if (r != DIFFSEQ_OK) {
            fprintf(stderr, "%s: diff failed\n", prog);
            return 2;
        }
    }
    groups = xmalloc((nops + 1) *
        sizeof(struct group));
    ngroups = collect_groups(ops, nops, groups);
    differ = ngroups > 0;
    if (differ) {
        if (opt_quiet)
            printf("Files %s and %s differ\n",
                name1, name2);
        else if (opt_unified)
            print_unified(a, b, groups, ngroups,
                name1, name2);
        else
            print_normal(a, b, groups, ngroups);
    }
    free(a_ids);
    free(b_ids);
    free(ops);
    free(groups);
    return differ ? 1 : 0;
}

static char *
basename_of(char *name)
{
    char *slash;

    slash = strrchr(name, '/');
    if (slash != NULL)
        return slash + 1;
    return name;
}

int
main(int argc, char **argv)
{
    int ch;
    char *name1;
    char *name2;
    char *disp1;
    char *disp2;
    char joined[1024];
    struct stat sb1;
    struct stat sb2;
    int dir1;
    int dir2;
    struct input a;
    struct input b;
    int status;

    prog = argv[0];
    opt_context = 3;
    while ((ch = getopt(argc, argv, "auU:qL:")) != -1) {
        if (ch == 'a') {
            opt_text = 1;
        } else if (ch == 'u') {
            opt_unified = 1;
            opt_context = 3;
        } else if (ch == 'U') {
            char *end;

            opt_unified = 1;
            opt_context = strtol(optarg, &end, 10);
            if (end == optarg || *end != 0 ||
                opt_context < 0 ||
                opt_context > 1000000)
                usage();
        } else if (ch == 'q') {
            opt_quiet = 1;
        } else if (ch == 'L') {
            if (label1 == NULL)
                label1 = optarg;
            else
                label2 = optarg;
        } else {
            usage();
        }
    }
    if (argc - optind != 2)
        usage();
    name1 = argv[optind];
    name2 = argv[optind + 1];
    /* 両方 stdin は自分自身との比較で同一 */
    if (strcmp(name1, "-") == 0 &&
        strcmp(name2, "-") == 0) {
        if (read_input(&a, name1) != 0) {
            fprintf(stderr, "%s: stdin: %s\n", prog,
                strerror(errno));
            return 2;
        }
        return 0;
    }
    dir1 = 0;
    dir2 = 0;
    if (strcmp(name1, "-") != 0) {
        if (stat(name1, &sb1) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                name1, strerror(errno));
            return 2;
        }
        dir1 = S_ISDIR(sb1.st_mode);
    }
    if (strcmp(name2, "-") != 0) {
        if (stat(name2, &sb2) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                name2, strerror(errno));
            return 2;
        }
        dir2 = S_ISDIR(sb2.st_mode);
    }
    if (dir1 && dir2) {
        fprintf(stderr,
            "%s: %s: is a directory "
            "(-r is not supported yet)\n",
            prog, name1);
        return 2;
    }
    /* 片方ディレクトリなら同名ファイルと比較
     * (POSIX)。 */
    if (dir1 || dir2) {
        char *dir;
        char *file;

        dir = dir1 ? name1 : name2;
        file = dir1 ? name2 : name1;
        if (strcmp(file, "-") == 0) {
            fprintf(stderr,
                "%s: %s: is a directory\n",
                prog, dir);
            return 2;
        }
        if (strlen(dir) + 1 +
            strlen(basename_of(file)) + 1 >
            sizeof(joined)) {
            fprintf(stderr, "%s: name too long\n",
                prog);
            return 2;
        }
        strcpy(joined, dir);
        if (joined[strlen(joined) - 1] != '/')
            strcat(joined, "/");
        strcat(joined, basename_of(file));
        if (dir1)
            name1 = joined;
        else
            name2 = joined;
        if (stat(joined, &sb1) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                joined, strerror(errno));
            return 2;
        }
        if (S_ISDIR(sb1.st_mode)) {
            fprintf(stderr,
                "%s: %s: is a directory\n",
                prog, joined);
            return 2;
        }
    }
    if (read_input(&a, name1) != 0) {
        fprintf(stderr, "%s: %s: %s\n", prog, name1,
            strerror(errno));
        return 2;
    }
    if (read_input(&b, name2) != 0) {
        fprintf(stderr, "%s: %s: %s\n", prog, name2,
            strerror(errno));
        return 2;
    }
    disp1 = label1 != NULL ? label1 : name1;
    disp2 = label2 != NULL ? label2 : name2;
    status = compare(&a, &b, disp1, disp2);
    if (fflush(stdout) != 0 || ferror(stdout))
        status = 2;
    return status;
}
