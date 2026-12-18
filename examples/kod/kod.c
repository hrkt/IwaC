/* kod.c -- バイト列をダンプする
 *
 * POSIX の od の範囲を目安に書いた自前実装。
 * 形式は -t で複数指定でき、1ブロックにつき
 * 形式ごとに1行出す。数値はリトルエンディアン。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <err.h>

#define MAX_FORMATS 8
#define MAX_WIDTH 256

static int fmt_kind[MAX_FORMATS]; /* 'a' 'c' 'd' 'o' 'u' 'x' */
static int fmt_size[MAX_FORMATS]; /* 1 2 4 8 */
static int nformats;
static int addr_base; /* 'd' 'o' 'x' 'n' */
static int vflag;
static long skip_bytes;
static long limit_bytes; /* -1 は無制限 */
static int width;        /* 1行のバイト数 */

static void
usage(void)
{
    fprintf(stderr,
        "usage: kod [-bcdosx] [-A d|o|x|n] [-j skip] [-N bytes] "
        "[-t type] [-v] [-w width] [file ...]\n");
    exit(1);
}

static void
add_format(int kind, int size)
{
    if (nformats >= MAX_FORMATS)
        errx(1, "too many -t");
    fmt_kind[nformats] = kind;
    fmt_size[nformats] = size;
    nformats++;
}

/* -t の引数 (例: x1, o2, c, d4) を読む */
static void
parse_type(char *s)
{
    int kind;
    int size;
    kind = s[0];
    if (kind != 'a' && kind != 'c' && kind != 'd' && kind != 'o' &&
        kind != 'u' && kind != 'x')
        errx(1, "bad type: %s", s);
    if (kind == 'a' || kind == 'c') {
        if (s[1] != 0)
            errx(1, "bad type: %s", s);
        add_format(kind, 1);
        return;
    }
    if (s[1] == 0) {
        size = 4;
    } else if (s[1] >= '1' && s[1] <= '8' && s[2] == 0) {
        size = s[1] - '0';
        if (size != 1 && size != 2 && size != 4 && size != 8)
            errx(1, "bad type: %s", s);
    } else {
        errx(1, "bad type: %s", s);
    }
    add_format(kind, size);
}

static long
parse_num(char *s)
{
    char *end;
    long v;
    v = strtol(s, &end, 0);
    if (end == s || *end != 0 || v < 0)
        errx(1, "bad number: %s", s);
    return v;
}

static void
print_addr(long off)
{
    if (addr_base == 'n')
        return;
    if (addr_base == 'd')
        printf("%07ld", off);
    else if (addr_base == 'x')
        printf("%06lx", off);
    else
        printf("%07lo", off);
}

/* buf の pos から size バイトをリトルエンディアンで読む。
 * 足りない分は 0 で埋める */
static unsigned long
load_le(unsigned char *buf, int len, int pos, int size)
{
    unsigned long v;
    int i;
    v = 0;
    for (i = size - 1; i >= 0; i--) {
        v = v << 8;
        if (pos + i < len)
            v = v | buf[pos + i];
    }
    return v;
}

static void
print_char(unsigned char c)
{
    if (c == 0)
        printf("  \\0");
    else if (c == '\a')
        printf("  \\a");
    else if (c == '\b')
        printf("  \\b");
    else if (c == '\t')
        printf("  \\t");
    else if (c == '\n')
        printf("  \\n");
    else if (c == '\v')
        printf("  \\v");
    else if (c == '\f')
        printf("  \\f");
    else if (c == '\r')
        printf("  \\r");
    else if (isprint(c))
        printf("   %c", c);
    else
        printf(" %03o", c);
}

static void
print_ascii(unsigned char c)
{
    if (isprint(c))
        printf("  %c", c);
    else if (c == 0)
        printf(" nul");
    else if (c == '\t')
        printf("  ht");
    else if (c == '\n')
        printf("  nl");
    else if (c == '\r')
        printf("  cr");
    else if (c == ' ')
        printf("  sp");
    else
        printf(" %03o", c);
}

static void
print_block(unsigned char *buf, int len, long off)
{
    int f;
    for (f = 0; f < nformats; f++) {
        int kind;
        int size;
        int pos;
        kind = fmt_kind[f];
        size = fmt_size[f];
        if (f == 0)
            print_addr(off);
        else if (addr_base != 'n')
            printf("       ");
        for (pos = 0; pos < len; pos = pos + size) {
            unsigned long v;
            v = load_le(buf, len, pos, size);
            if (kind == 'c')
                print_char(buf[pos]);
            else if (kind == 'a')
                print_ascii(buf[pos]);
            else if (kind == 'x') {
                if (size == 1)
                    printf(" %02lx", v);
                else if (size == 2)
                    printf(" %04lx", v);
                else if (size == 4)
                    printf(" %08lx", v);
                else
                    printf(" %016lx", v);
            } else if (kind == 'o') {
                if (size == 1)
                    printf(" %03lo", v);
                else if (size == 2)
                    printf(" %06lo", v);
                else if (size == 4)
                    printf(" %011lo", v);
                else
                    printf(" %022lo", v);
            } else if (kind == 'u') {
                if (size == 1)
                    printf(" %3lu", v);
                else if (size == 2)
                    printf(" %5lu", v);
                else if (size == 4)
                    printf(" %10lu", v);
                else
                    printf(" %20lu", v);
            } else { /* 'd' 符号付き */
                long sv;
                sv = (long)v;
                if (size == 1 && v >= 128)
                    sv = sv - 256;
                else if (size == 2 && v >= 32768)
                    sv = sv - 65536;
                else if (size == 4 && v >= 0x80000000)
                    sv = -(long)(0xffffffff - v) - 1;
                if (size == 1)
                    printf(" %4ld", sv);
                else if (size == 2)
                    printf(" %6ld", sv);
                else if (size == 4)
                    printf(" %11ld", sv);
                else
                    printf(" %20ld", sv);
            }
        }
        printf("\n");
    }
}

static unsigned char block[MAX_WIDTH];
static unsigned char prev[MAX_WIDTH];
static int prev_len;
static long offset;
static long remaining; /* limit の残り、-1 は無制限 */
static int starred;

/* 入力全体を1本の流れとして読むための状態 */
static FILE *cur_fp;
static char **file_list;
static int file_count;
static int file_index;
static int any_err;

static int
next_byte(void)
{
    while (1) {
        int c;
        if (cur_fp == NULL) {
            if (file_index >= file_count)
                return -1;
            if (strcmp(file_list[file_index], "-") == 0) {
                cur_fp = stdin;
            } else {
                cur_fp = fopen(file_list[file_index], "r");
                if (cur_fp == NULL) {
                    warn("%s", file_list[file_index]);
                    any_err = 1;
                    file_index++;
                    continue;
                }
            }
        }
        c = fgetc(cur_fp);
        if (c >= 0)
            return c;
        if (cur_fp != stdin)
            fclose(cur_fp);
        cur_fp = NULL;
        file_index++;
    }
}

int
main(int argc, char **argv)
{
    int ch;
    long i;
    addr_base = 'o';
    limit_bytes = -1;
    width = 16;
    while ((ch = getopt(argc, argv, "A:bcdj:N:ost:vwx")) != -1) {
        if (ch == 'A') {
            if (optarg[0] != 'd' && optarg[0] != 'o' &&
                optarg[0] != 'x' && optarg[0] != 'n')
                usage();
            addr_base = optarg[0];
        } else if (ch == 'b')
            add_format('o', 1);
        else if (ch == 'c')
            add_format('c', 1);
        else if (ch == 'd')
            add_format('u', 2);
        else if (ch == 'j')
            skip_bytes = parse_num(optarg);
        else if (ch == 'N')
            limit_bytes = parse_num(optarg);
        else if (ch == 'o')
            add_format('o', 2);
        else if (ch == 's')
            add_format('d', 2);
        else if (ch == 't')
            parse_type(optarg);
        else if (ch == 'v')
            vflag = 1;
        else if (ch == 'w') {
            width = (int)parse_num(optarg);
            if (width < 1 || width > MAX_WIDTH)
                errx(1, "bad width: %s", optarg);
        } else if (ch == 'x')
            add_format('x', 2);
        else
            usage();
    }
    if (nformats == 0)
        add_format('o', 2);
    argc -= optind;
    argv += optind;
    file_list = argv;
    file_count = argc;
    file_index = 0;
    cur_fp = NULL;
    if (file_count == 0) {
        /* 標準入力だけ */
        static char *stdin_list[1];
        stdin_list[0] = "-";
        file_list = stdin_list;
        file_count = 1;
    }
    for (i = 0; i < skip_bytes; i++) {
        if (next_byte() < 0)
            break;
        offset++;
    }
    remaining = limit_bytes;
    prev_len = -1;
    while (1) {
        int len;
        int c;
        len = 0;
        while (len < width) {
            if (remaining == 0)
                break;
            c = next_byte();
            if (c < 0)
                break;
            block[len] = (unsigned char)c;
            len++;
            if (remaining > 0)
                remaining--;
        }
        if (len == 0)
            break;
        if (!vflag && len == prev_len &&
            memcmp(block, prev, len) == 0) {
            if (!starred) {
                printf("*\n");
                starred = 1;
            }
        } else {
            print_block(block, len, offset);
            starred = 0;
        }
        memcpy(prev, block, len);
        prev_len = len;
        offset += len;
    }
    print_addr(offset);
    if (addr_base != 'n')
        printf("\n");
    if (any_err)
        return 1;
    return 0;
}
