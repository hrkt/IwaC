/* tar.c -- tar アーカイブの作成・一覧・展開
 * (自作、段0)
 *
 * 主成果物は libc の核 (tarcore.h / tarcore.c、
 * tar 形式の読み書き) で、このコマンドは核の
 * 利用者であり副産物。薄く保ち、厚い機能
 * (除外パターン、名前置換、増分、他形式、
 * 所有者・時刻の復元等) は自作で追いかけない。
 * 厚い機能が欲しくなったら BSD 系の移植で
 * 試す対象である (doc/tar-inventory.md)。
 *
 * 名前は素の tar を使う。名前の約束 (素の
 * 名前=本物の移植) の例外で、理由は形式互換で
 * 相互運用できる自作であること。fgrep、gzip、
 * diff、patch の前例に倣う。
 *
 * gzip 連携は、外部の gzip プロセスをパイプで
 * 呼ぶ形ではなく、tar 核と gzip 核 (deflate.h)
 * をライブラリの中で直接つなぐ BSD 系の形に
 * する。作成時は tar 核の出力を gzip 圧縮核の
 * 入力へ、展開・一覧時は gzip 伸長核の出力を
 * tar 核の入力へ、バッファを介して回す。
 *
 * 参照仕様: POSIX pax 仕様の ustar / pax
 * Interchange Format (形式の正本)。現在の
 * POSIX に tar ユーティリティ自体の仕様は
 * 無いため、モード文字 c / t / x 等の顔は
 * 歴史的な慣習として扱い、仕様由来と自前判断
 * を区別する。クリーンルームで自作し、既存
 * tar 実装のソースは参照していない。
 *
 * 段0の範囲: c / t / x、-f、-z、-v、-C、
 * stdin / stdout、メンバー指定 (完全一致・
 * 接頭辞)。モード文字形式 (tar czf ...) と
 * ハイフン形式 (tar -czf ...) の両方を受ける。
 * 書きは ustar のみ、読みは ustar + pax 拡張
 * + GNU 長い名前 + base-256。展開の安全規則
 * と割り切りは man tar を参照。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <stdint.h>
#include <sys/stat.h>
#include <tarcore.h>
#include <deflate.h>

static char *prog;
static int opt_mode;        /* 'c' / 't' / 'x' */
static int opt_verbose;
static int opt_gzip;
static char *opt_archive;   /* NULL は stdin/stdout */
static int status;

static void
usage(void)
{
    fprintf(stderr,
        "usage: %s [ctxvzfC] ...\n"
        "       %s -c [-vz] [-f archive] "
        "[-C dir] file ...\n"
        "       %s -t [-vz] [-f archive] "
        "[-C dir] [member ...]\n"
        "       %s -x [-vz] [-f archive] "
        "[-C dir] [member ...]\n",
        prog, prog, prog, prog);
    exit(1);
}

static void *
xmalloc(size_t n)
{
    void *p;
    if (n == 0)
        n = 1;
    p = malloc(n);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", prog);
        exit(1);
    }
    return p;
}

static void *
xrealloc(void *ptr, size_t n)
{
    void *p;
    if (n == 0)
        n = 1;
    p = realloc(ptr, n);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", prog);
        exit(1);
    }
    return p;
}

static char *
xstrdup(char *s)
{
    char *p;
    size_t n;
    n = strlen(s) + 1;
    p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

/* 64 ビット整数の十進表記。printf の長さ
 * 修飾子の扱いが処理系で違うため自前で書く
 * (自前判断)。buf は 32 バイト以上。 */
static char *
u64_text(uint64_t v, char *buf)
{
    char tmp[32];
    int i;
    int j;
    i = 0;
    if (v == 0)
        tmp[i++] = '0';
    while (v > 0) {
        tmp[i++] = (char)('0' + (v % 10));
        v = v / 10;
    }
    j = 0;
    while (i > 0)
        buf[j++] = tmp[--i];
    buf[j] = 0;
    return buf;
}

static char *
i64_text(int64_t v, char *buf)
{
    if (v < 0) {
        buf[0] = '-';
        u64_text((uint64_t)(-(v + 1)) + 1, buf + 1);
        return buf;
    }
    return u64_text((uint64_t)v, buf);
}

/* 出力側の配管。tar 核の出力を、そのまま
 * ファイルへ書くか、gzip 圧縮核へ直接渡す。
 * 外部プロセスは使わない。 */
/* flags の印。構造体メンバの合計上限 (iwac)
 * に当たらないよう印はまとめる。 */
#define OS_GZIP 1
#define OS_ERROR 2

struct tar_stream {
    FILE *fp;
    void *gz;
    unsigned char buf[8192];
    int state[5];
};

static unsigned char sink_buf[4096];

static int
sink_write(struct tar_stream *os,
    unsigned char *buf, size_t len)
{
    size_t pos;
    size_t used;
    size_t produced;
    int r;

    if ((os->state[0] & OS_ERROR) != 0)
        return -1;
    if ((os->state[0] & OS_GZIP) == 0) {
        if (len > 0 &&
            fwrite(buf, 1, len, os->fp) != len) {
            os->state[0] |= OS_ERROR;
            return -1;
        }
        return 0;
    }
    pos = 0;
    while (pos < len) {
        r = gzip_deflate((struct gzip_deflate *)os->gz, buf + pos,
            len - pos, 0, &used, sink_buf,
            sizeof(sink_buf), &produced);
        pos += used;
        if (produced > 0 &&
            fwrite(sink_buf, 1, produced,
                os->fp) != produced) {
            os->state[0] |= OS_ERROR;
            return -1;
        }
        if (r < 0) {
            os->state[0] |= OS_ERROR;
            return -1;
        }
        if (r == DEFLATE_NEED_INPUT && used == 0 &&
            produced == 0) {
            os->state[0] |= OS_ERROR;
            return -1;
        }
    }
    return 0;
}

static int
sink_finish(struct tar_stream *os)
{
    size_t used;
    size_t produced;
    int r;

    if ((os->state[0] & OS_GZIP) != 0 &&
        (os->state[0] & OS_ERROR) == 0) {
        r = DEFLATE_NEED_INPUT;
        while (r != DEFLATE_STREAM_END) {
            r = gzip_deflate((struct gzip_deflate *)os->gz, sink_buf, 0, 1,
                &used, sink_buf, sizeof(sink_buf),
                &produced);
            if (produced > 0 &&
                fwrite(sink_buf, 1, produced,
                    os->fp) != produced) {
                os->state[0] |= OS_ERROR;
                break;
            }
            if (r < 0) {
                os->state[0] |= OS_ERROR;
                break;
            }
        }
    }
    if (fflush(os->fp) != 0)
        os->state[0] |= OS_ERROR;
    return (os->state[0] & OS_ERROR) ? -1 : 0;
}

/* 入力側の配管。ファイルから読み、gzip 形式
 * なら伸長核を通して tar 核へ渡す。-z 無指定
 * でも先頭2バイト (RFC 1952 の ID1 / ID2)
 * で gzip を自動判定する (自前判断。日常使い
 * では効くため)。-z 指定時は gzip でなければ
 * エラーにする。 */
/* flags の印と pos の添字 (out_stream と
 * 同じ理由)。buf の前半が読み込み用、後半が
 * tar 核へ渡す用。 */
#define IS_GZIP 1
#define IS_DECIDED 2
#define IS_ERROR 4
#define IS_RAW_EOF 8
#define IS_PLAIN_EOF 16
#define IS_RAW_POS 1
#define IS_RAW_LEN 2
#define IS_PLAIN_POS 3
#define IS_PLAIN_LEN 4


static int
in_raw_fill(struct tar_stream *is)
{
    size_t n;
    if (is->state[IS_RAW_POS] < is->state[IS_RAW_LEN])
        return 0;
    if ((is->state[0] & IS_RAW_EOF) != 0)
        return 0;
    n = fread(is->buf, 1, 4096, is->fp);
    if (n == 0 && ferror(is->fp)) {
        is->state[0] |= IS_ERROR;
        return -1;
    }
    is->state[IS_RAW_POS] = 0;
    is->state[IS_RAW_LEN] = n;
    if (n < 4096)
        is->state[0] |= IS_RAW_EOF;
    return 0;
}

static int
in_decide(struct tar_stream *is)
{
    if ((is->state[0] & IS_DECIDED) != 0)
        return (is->state[0] & IS_ERROR) ? -1 : 0;
    is->state[0] |= IS_DECIDED;
    if (in_raw_fill(is) != 0)
        return -1;
    if (is->state[IS_RAW_LEN] >= 2 && is->buf[0] == 0x1f &&
        is->buf[1] == 0x8b) {
        is->state[0] |= IS_GZIP;
    } else if (opt_gzip) {
        fprintf(stderr,
            "%s: archive is not gzip data\n", prog);
        is->state[0] |= IS_ERROR;
        return -1;
    }
    if ((is->state[0] & IS_GZIP) != 0) {
        is->gz = xmalloc(
            sizeof(struct gzip_inflate) +
            DEFLATE_WINDOW_SIZE);
        gzip_inflate_init(
            (struct gzip_inflate *)is->gz,
            (unsigned char *)is->gz +
            sizeof(struct gzip_inflate));
    }
    return 0;
}

/* tar 核へ渡す次の刻みを用意する。戻り値は
 * 刻みの長さで、0 なら入力の終わり。
 * *finish はこの刻みが最後であることの宣言。 */
static size_t
in_next(struct tar_stream *is, unsigned char **ptr,
    int *finish)
{
    size_t used;
    size_t produced;
    int r;

    *ptr = (is->buf + 4096);
    *finish = 0;
    if (is->state[IS_PLAIN_POS] < is->state[IS_PLAIN_LEN]) {
        *ptr = (is->buf + 4096) + is->state[IS_PLAIN_POS];
        *finish = (is->state[0] & IS_PLAIN_EOF) != 0;
        return is->state[IS_PLAIN_LEN] - is->state[IS_PLAIN_POS];
    }
    if ((is->state[0] & (IS_PLAIN_EOF | IS_ERROR)) != 0) {
        *finish = 1;
        return 0;
    }
    if (in_decide(is) != 0) {
        *finish = 1;
        return 0;
    }
    is->state[IS_PLAIN_POS] = 0;
    is->state[IS_PLAIN_LEN] = 0;
    if ((is->state[0] & IS_GZIP) == 0) {
        if (in_raw_fill(is) != 0) {
            *finish = 1;
            return 0;
        }
        memcpy((is->buf + 4096), is->buf + is->state[IS_RAW_POS],
            is->state[IS_RAW_LEN] - is->state[IS_RAW_POS]);
        is->state[IS_PLAIN_LEN] = is->state[IS_RAW_LEN] - is->state[IS_RAW_POS];
        is->state[IS_RAW_POS] = is->state[IS_RAW_LEN];
        if ((is->state[0] & IS_RAW_EOF) != 0)
            is->state[0] |= IS_PLAIN_EOF;
        *finish = (is->state[0] & IS_PLAIN_EOF) != 0;
        return is->state[IS_PLAIN_LEN];
    }
    while (is->state[IS_PLAIN_LEN] == 0) {
        if (in_raw_fill(is) != 0) {
            *finish = 1;
            return 0;
        }
        r = gzip_inflate((struct gzip_inflate *)is->gz,
            is->buf + is->state[IS_RAW_POS],
            is->state[IS_RAW_LEN] - is->state[IS_RAW_POS],
            (is->state[0] & IS_RAW_EOF) != 0,
            &used, (is->buf + 4096),
            4096, &produced);
        is->state[IS_RAW_POS] += used;
        is->state[IS_PLAIN_LEN] = produced;
        if (r == DEFLATE_STREAM_END) {
            is->state[0] |= IS_PLAIN_EOF;
            break;
        }
        if (r < 0) {
            fprintf(stderr,
                "%s: invalid gzip data\n", prog);
            is->state[0] |= IS_ERROR;
            *finish = 1;
            return 0;
        }
        if (r == DEFLATE_NEED_INPUT &&
            (is->state[0] & IS_RAW_EOF) != 0 &&
            used == 0) {
            fprintf(stderr,
                "%s: truncated gzip data\n", prog);
            is->state[0] |= IS_ERROR;
            *finish = 1;
            return 0;
        }
    }
    *finish = (is->state[0] & IS_PLAIN_EOF) != 0;
    return is->state[IS_PLAIN_LEN];
}

static char *
join_path(char *a, char *b)
{
    char *p;
    size_t la;
    size_t lb;
    la = strlen(a);
    lb = strlen(b);
    p = xmalloc(la + lb + 2);
    memcpy(p, a, la);
    if (la > 0 && a[la - 1] != '/')
        p[la++] = '/';
    memcpy(p + la, b, lb + 1);
    return p;
}

/* メンバー名を展開先の相対パスへ正規化する。
 * 安全規則 (自前判断): 絶対パスと .. 要素は
 * 拒否する (NULL を返す)。patch が絶対パスを
 * 拒否した前例に揃え、展開先の外へ書かない
 * ことを保証する。. 要素と空要素は落とす。
 * 末尾の / は落とす。結果が空文字列になる
 * こともある ("." 等)。 */
static char *
normalize_member(char *name)
{
    char *out;
    size_t i;
    size_t pos;
    size_t start;
    size_t len;

    if (name[0] == '/')
        return NULL;
    out = xmalloc(strlen(name) + 1);
    pos = 0;
    i = 0;
    while (name[i] != 0) {
        start = i;
        while (name[i] != 0 && name[i] != '/')
            i++;
        len = i - start;
        if (name[i] == '/')
            i++;
        if (len == 0)
            continue;
        if (len == 1 && name[start] == '.')
            continue;
        if (len == 2 && name[start] == '.' &&
            name[start + 1] == '.') {
            free(out);
            return NULL;
        }
        if (pos > 0)
            out[pos++] = '/';
        memcpy(out + pos, name + start, len);
        pos += len;
    }
    out[pos] = 0;
    return out;
}

/* 展開先の上限 (KosabaOS のパス解決: 要素
 * 31 文字、全体 128 文字)。収まらない
 * メンバーは黙って切り捨てず、エラーとして
 * 報告して読み飛ばす。ホスト上でも同じ規則
 * にする (自前判断。挙動を揃えるため)。 */
static int
path_fits(char *path)
{
    size_t i;
    size_t start;
    if (strlen(path) > 128)
        return 0;
    i = 0;
    while (path[i] != 0) {
        start = i;
        while (path[i] != 0 && path[i] != '/')
            i++;
        if (i - start > 31)
            return 0;
        if (path[i] == '/')
            i++;
    }
    return 1;
}

/* 親ディレクトリを作る。既にあるものは
 * ディレクトリでなければエラー。モードは
 * 0777 を umask で削ったもの (自前判断)。 */
static int
make_parents(char *path)
{
    char *copy;
    size_t i;
    struct stat sb;
    int r;

    copy = xstrdup(path);
    r = 0;
    for (i = 1; copy[i] != 0; i++) {
        if (copy[i] != '/')
            continue;
        copy[i] = 0;
        if (stat(copy, &sb) == 0) {
            if (!S_ISDIR(sb.st_mode))
                r = -1;
        } else if (mkdir(copy, 0777) != 0) {
            if (stat(copy, &sb) != 0 ||
                !S_ISDIR(sb.st_mode))
                r = -1;
        }
        copy[i] = '/';
        if (r != 0)
            break;
    }
    free(copy);
    return r;
}

/* メンバー指定の照合。完全一致か接頭辞一致
 * (fnmatch が無いため段0はここまで)。
 * 末尾の / は落として比べる。 */
static int
member_matches(char *name, char *pattern)
{
    size_t lp;
    char *p;
    int r;

    p = xstrdup(pattern);
    lp = strlen(p);
    while (lp > 1 && p[lp - 1] == '/')
        p[--lp] = 0;
    r = strncmp(name, p, lp) == 0;
    free(p);
    return r;
}

static char **operand_text;
static unsigned char *operand_chdir;
static size_t operands_len;

static void
add_operand(char *text, int is_chdir)
{
    operand_text = xrealloc(operand_text,
        (operands_len + 1) * sizeof(*operand_text));
    operand_chdir = xrealloc(operand_chdir,
        operands_len + 1);
    operand_text[operands_len] = text;
    operand_chdir[operands_len] =
        (unsigned char)is_chdir;
    operands_len++;
}

/* 作成側の状態 */
static tar_writer *writer;
static struct tar_stream out_stream;
static char *archive_path;
static long archive_dev;
static long archive_ino;
static int archive_stat_ok;
static int chdir_done;

static unsigned char create_in[4096];
static unsigned char create_out[4096];

/* メンバー1つ分のヘッダとデータとゼロ埋めを
 * tar 核から出力配管へ流す。fp が NULL なら
 * データは無い (ディレクトリ等)。ファイルが
 * 読んでいる間に縮んだらゼロで埋めてエラー、
 * 伸びたら size 分だけ格納して警告する
 * (自前判断)。 */
static int
write_member(struct tar_member *member,
    char *arc_name, FILE *fp)
{
    uint64_t remaining;
    size_t in_len;
    size_t in_pos;
    size_t used;
    size_t produced;
    int r;
    int warned;

    r = tar_write_header(writer, member,
        (unsigned char *)arc_name, strlen(arc_name),
        NULL, 0);
    if (r != TAR_OK) {
        fprintf(stderr, "%s: %s: %s\n", prog,
            arc_name,
            r == TAR_NAME_TOO_LONG ?
            "name too long for ustar" :
            "value too large for ustar");
        status = 1;
        return -1;
    }
    remaining = member->num64[TAR_MEMBER_SIZE];
    in_len = 0;
    in_pos = 0;
    warned = 0;
    while (1) {
        if (in_pos >= in_len && remaining > 0) {
            if (fp != NULL) {
                in_len = fread(create_in, 1,
                    sizeof(create_in), fp);
                if (in_len == 0 && ferror(fp)) {
                    fprintf(stderr,
                        "%s: %s: read error\n",
                        prog, arc_name);
                    status = 1;
                }
            } else {
                in_len = 0;
            }
            in_pos = 0;
            if (in_len == 0) {
                /* 縮んだ分はゼロで埋める */
                if (!warned) {
                    fprintf(stderr,
                        "%s: %s: file shrank\n",
                        prog, arc_name);
                    status = 1;
                    warned = 1;
                }
                memset(create_in, 0,
                    sizeof(create_in));
                in_len = sizeof(create_in);
                if ((uint64_t)in_len > remaining)
                    in_len = (size_t)remaining;
            }
        }
        r = tar_write_data(writer,
            create_in + in_pos, in_len - in_pos,
            &used, create_out, sizeof(create_out),
            &produced);
        in_pos += used;
        if (used > 0 && remaining > 0) {
            if ((uint64_t)used > remaining)
                remaining = 0;
            else
                remaining -= used;
        }
        if (produced > 0 &&
            sink_write(&out_stream, create_out,
                produced) != 0) {
            fprintf(stderr, "%s: write error\n",
                prog);
            status = 1;
            return -1;
        }
        if (r == TAR_MEMBER_END)
            break;
        if (r < 0) {
            fprintf(stderr, "%s: %s: write error\n",
                prog, arc_name);
            status = 1;
            return -1;
        }
        if (r == TAR_NEED_INPUT && used == 0 &&
            produced == 0 && in_pos >= in_len &&
            remaining == 0) {
            fprintf(stderr, "%s: %s: write error\n",
                prog, arc_name);
            status = 1;
            return -1;
        }
    }
    if (fp != NULL && remaining == 0 &&
        !warned) {
        /* 伸びていないか、読み過ぎた分と
         * 次の1バイトで確かめる */
        if (in_pos < in_len ||
            fread(create_in, 1, 1, fp) > 0) {
            fprintf(stderr,
                "%s: %s: file grew, "
                "extra data ignored\n",
                prog, arc_name);
            status = 1;
        }
    }
    if (opt_verbose)
        fprintf(stderr, "%s\n", arc_name);
    return 0;
}

static void add_path(char *fs_path, char *arc_name);

/* ディレクトリの中身を名前順に辿る。走査順を
 * 決定的にするため並べ替える (自前判断。
 * qsort が無いので挿入ソート)。 */
static void
add_directory(char *fs_path, char *arc_name)
{
    DIR *dir;
    struct dirent *ent;
    char **names;
    size_t count;
    size_t cap;
    size_t i;
    size_t j;
    char *tmp;
    char *child_fs;
    char *child_arc;

    dir = opendir(fs_path);
    if (dir == NULL) {
        fprintf(stderr, "%s: %s: cannot open\n",
            prog, fs_path);
        status = 1;
        return;
    }
    names = NULL;
    count = 0;
    cap = 0;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 ||
            strcmp(ent->d_name, "..") == 0)
            continue;
        if (count >= cap) {
            cap = cap == 0 ? 16 : cap * 2;
            names = xrealloc(names,
                cap * sizeof(*names));
        }
        names[count++] = xstrdup(ent->d_name);
    }
    closedir(dir);
    for (i = 1; i < count; i++) {
        tmp = names[i];
        j = i;
        while (j > 0 &&
            strcmp(names[j - 1], tmp) > 0) {
            names[j] = names[j - 1];
            j--;
        }
        names[j] = tmp;
    }
    for (i = 0; i < count; i++) {
        child_fs = join_path(fs_path, names[i]);
        child_arc = join_path(arc_name, names[i]);
        add_path(child_fs, child_arc);
        free(child_fs);
        free(child_arc);
        free(names[i]);
    }
    free(names);
}

/* パス1つを格納する。ディレクトリは再帰する。
 * symlink は辿って中身を格納する (実体が無い
 * ため。自前判断)。デバイス・FIFO 等は
 * エラーとして飛ばす。hardlink の検出は
 * せず、毎回中身を格納する (段0の割り切り)。 */
static void
add_path(char *fs_path, char *arc_name)
{
    struct stat sb;
    struct tar_member member;
    FILE *fp;
    char *dir_name;
    size_t len;

    if (stat(fs_path, &sb) != 0) {
        fprintf(stderr, "%s: %s: cannot stat\n",
            prog, fs_path);
        status = 1;
        return;
    }
    memset(&member, 0, sizeof(member));
    member.num[TAR_MEMBER_MODE] = (uint32_t)(sb.st_mode & 07777);
    member.num[TAR_MEMBER_UID] = (uint32_t)sb.st_uid;
    member.num[TAR_MEMBER_GID] = (uint32_t)sb.st_gid;
    member.num64[TAR_MEMBER_MTIME] = sb.st_mtime < 0 ? 0 : sb.st_mtime;
    if (S_ISDIR(sb.st_mode)) {
        member.num[TAR_MEMBER_TYPEFLAG] = TAR_TYPE_DIRECTORY;
        member.num64[TAR_MEMBER_SIZE] = 0;
        len = strlen(arc_name);
        if (len == 0 || arc_name[len - 1] != '/') {
            dir_name = xmalloc(len + 2);
            memcpy(dir_name, arc_name, len);
            dir_name[len] = '/';
            dir_name[len + 1] = 0;
        } else {
            dir_name = xstrdup(arc_name);
        }
        if (write_member(&member, dir_name,
            NULL) == 0)
            add_directory(fs_path, dir_name);
        free(dir_name);
        return;
    }
    if (!S_ISREG(sb.st_mode)) {
        fprintf(stderr,
            "%s: %s: not a regular file, skipped\n",
            prog, fs_path);
        status = 1;
        return;
    }
    /* アーカイブ自体は格納しない */
    if (archive_path != NULL && !chdir_done &&
        strcmp(fs_path, archive_path) == 0)
        return;
    if (archive_stat_ok && sb.st_ino != 0 &&
        (long)sb.st_dev == archive_dev &&
        (long)sb.st_ino == archive_ino)
        return;
    member.num[TAR_MEMBER_TYPEFLAG] = TAR_TYPE_REGULAR;
    member.num64[TAR_MEMBER_SIZE] = (uint64_t)sb.st_size;
    fp = fopen(fs_path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "%s: %s: cannot open\n",
            prog, fs_path);
        status = 1;
        return;
    }
    write_member(&member, arc_name, fp);
    fclose(fp);
}

/* 作成時の名前の整形 (自前判断): 先頭の /
 * は落として警告し、./ は落とす。.. 要素を
 * 含む指定は、展開側で拒否される名前になる
 * ため作成側でも拒否する。"." だけは "./"
 * として残す。 */
static char *
arc_name_for(char *operand)
{
    char *p;
    char *out;
    p = operand;
    if (strcmp(p, ".") == 0)
        return xstrdup("./");
    if (p[0] == '/') {
        fprintf(stderr,
            "%s: removing leading '/' from %s\n",
            prog, operand);
        while (p[0] == '/')
            p++;
    }
    while (p[0] == '.' && p[1] == '/')
        p += 2;
    if (p[0] == 0)
        return NULL;
    out = normalize_member(p);
    if (out == NULL)
        return NULL;
    if (out[0] == 0) {
        free(out);
        return NULL;
    }
    return out;
}

static int
create_archive(void)
{
    size_t i;
    size_t paths;
    char *arc;
    struct stat sb;
    size_t produced;
    int r;

    out_stream.fp = stdout;
    archive_path = NULL;
    archive_stat_ok = 0;
    if (opt_archive != NULL &&
        strcmp(opt_archive, "-") != 0) {
        archive_path = opt_archive;
        out_stream.fp = fopen(opt_archive, "wb");
        if (out_stream.fp == NULL) {
            fprintf(stderr, "%s: %s: cannot create\n",
                prog, opt_archive);
            return 1;
        }
        if (stat(opt_archive, &sb) == 0) {
            archive_dev = sb.st_dev;
            archive_ino = sb.st_ino;
            archive_stat_ok = 1;
        }
    } else if (isatty(1)) {
        fprintf(stderr,
            "%s: refusing to write archive "
            "to a terminal\n", prog);
        return 1;
    }
    if (opt_gzip)
        out_stream.state[0] |= OS_GZIP;
    if (opt_gzip) {
        out_stream.gz = xmalloc(
            sizeof(struct gzip_deflate) +
            sizeof(struct deflate_deflate_work));
        gzip_deflate_init(
            (struct gzip_deflate *)out_stream.gz,
            (struct deflate_deflate_work *)
            ((unsigned char *)out_stream.gz +
            sizeof(struct gzip_deflate)),
            0, NULL, 0);
    }
    writer = xmalloc(sizeof(*writer));
    tar_write_init(writer, 10240);
    paths = 0;
    for (i = 0; i < operands_len; i++) {
        if (operand_chdir[i]) {
            chdir_done = 1;
            if (chdir(operand_text[i]) != 0) {
                fprintf(stderr, "%s: %s: cannot "
                    "change directory\n",
                    prog, operand_text[i]);
                status = 1;
            }
            continue;
        }
        paths++;
        arc = arc_name_for(operand_text[i]);
        if (arc == NULL) {
            fprintf(stderr, "%s: %s: invalid name\n",
                prog, operand_text[i]);
            status = 1;
            continue;
        }
        add_path(operand_text[i], arc);
        free(arc);
    }
    if (paths == 0) {
        fprintf(stderr, "%s: no files specified\n",
            prog);
        status = 1;
    }
    r = TAR_OUTPUT_FULL;
    while (r != TAR_STREAM_END) {
        r = tar_write_finish(writer, create_out,
            sizeof(create_out), &produced);
        if (produced > 0 &&
            sink_write(&out_stream, create_out,
                produced) != 0) {
            fprintf(stderr, "%s: write error\n",
                prog);
            status = 1;
            break;
        }
        if (r < 0) {
            status = 1;
            break;
        }
    }
    if (sink_finish(&out_stream) != 0) {
        fprintf(stderr, "%s: write error\n", prog);
        status = 1;
    }
    if (out_stream.fp != stdout)
        fclose(out_stream.fp);
    return status;
}

/* 展開で後付けするディレクトリのモード。
 * 中身を展開した後に付ける (読み取り専用の
 * ディレクトリを先に作ると中へ書けなくなる
 * ため)。並行配列で持つ (構造体メンバの
 * 合計上限に当たらないため)。 */
static char **deferred_path;
static int *deferred_mode;
static size_t deferred_len;
static int umask_value;

static void
defer_dir_mode(char *path, int mode)
{
    deferred_path = xrealloc(deferred_path,
        (deferred_len + 1) * sizeof(*deferred_path));
    deferred_mode = xrealloc(deferred_mode,
        (deferred_len + 1) * sizeof(*deferred_mode));
    deferred_path[deferred_len] = xstrdup(path);
    deferred_mode[deferred_len] = mode;
    deferred_len++;
}

static void
apply_dir_modes(void)
{
    size_t i;
    /* 記録した逆順に付ける (子から親へ) */
    i = deferred_len;
    while (i > 0) {
        i--;
        /* FAT 等で chmod が効かない場所では
         * 黙ってよい (実行可否は拡張子で決まる
         * 割り切り。man tar) */
        chmod(deferred_path[i],
            (mode_t)deferred_mode[i]);
        free(deferred_path[i]);
    }
    deferred_len = 0;
}

static char *
mode_text(struct tar_member *member, char *buf)
{
    char *types;
    int i;
    int mode;
    types = "-rwxrwxrwx";
    mode = (int)member->num[TAR_MEMBER_MODE] & 0777;
    if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_DIRECTORY)
        buf[0] = 'd';
    else if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_SYMLINK)
        buf[0] = 'l';
    else if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_HARDLINK)
        buf[0] = 'h';
    else if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_FIFO)
        buf[0] = 'p';
    else if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_CHARDEV)
        buf[0] = 'c';
    else if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_BLOCKDEV)
        buf[0] = 'b';
    else
        buf[0] = '-';
    for (i = 0; i < 9; i++) {
        if (mode & (0400 >> i))
            buf[1 + i] = types[1 + i];
        else
            buf[1 + i] = '-';
    }
    buf[10] = 0;
    return buf;
}

static void
print_member(struct tar_member *member,
    char *name, char *link)
{
    char mode_buf[16];
    char size_buf[32];
    char mtime_buf[32];
    char uid_buf[32];
    char gid_buf[32];

    if (!opt_verbose) {
        printf("%s\n", name);
        return;
    }
    /* 時刻は暦変換が無いため、エポック秒の
     * まま出す (段0の割り切り) */
    printf("%s %s/%s %s %s %s",
        mode_text(member, mode_buf),
        u64_text(member->num[TAR_MEMBER_UID], uid_buf),
        u64_text(member->num[TAR_MEMBER_GID], gid_buf),
        u64_text(member->num64[TAR_MEMBER_SIZE], size_buf),
        i64_text((int64_t)member->num64[TAR_MEMBER_MTIME], mtime_buf),
        name);
    if (link[0] != 0 &&
        (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_SYMLINK ||
        member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_HARDLINK))
        printf(" -> %s", link);
    printf("\n");
}

static FILE *cur_fp;
static char *cur_path;
static int cur_mode;

static void
finish_member(void)
{
    if (cur_fp != NULL) {
        fclose(cur_fp);
        cur_fp = NULL;
        if (cur_path != NULL)
            chmod(cur_path, (mode_t)cur_mode);
    }
    free(cur_path);
    cur_path = NULL;
}

/* 展開側でメンバー1つを始める。安全規則に
 * 反するもの、収まらないもの、作れない
 * 種別は、エラーとして報告して読み飛ばす
 * (データは核が捨てる)。既存ファイルは
 * unlink してから作る (上書きの既定。
 * モードと実体を新しくする自前判断)。
 * モードは umask で削り、setuid / setgid /
 * sticky は落とす。時刻・所有者は復元しない。 */
static void
begin_extract(struct tar_member *member,
    char *name, char *link)
{
    char *path;
    struct stat sb;
    int mode;

    cur_fp = NULL;
    cur_path = NULL;
    path = normalize_member(name);
    if (path == NULL) {
        fprintf(stderr,
            "%s: %s: absolute path or .. "
            "not allowed, skipped\n", prog, name);
        status = 1;
        return;
    }
    if (path[0] == 0) {
        if (member->num[TAR_MEMBER_TYPEFLAG] !=
            TAR_TYPE_DIRECTORY) {
            fprintf(stderr, "%s: %s: invalid "
                "name, skipped\n", prog, name);
            status = 1;
        }
        free(path);
        return;
    }
    if (!path_fits(path)) {
        fprintf(stderr, "%s: %s: name too long "
            "for destination, skipped\n",
            prog, name);
        status = 1;
        free(path);
        return;
    }
    mode = (int)member->num[TAR_MEMBER_MODE] & 0777;
    mode = mode & ~umask_value;
    if (member->num[TAR_MEMBER_TYPEFLAG] == TAR_TYPE_DIRECTORY) {
        if (mode == 0)
            mode = 0755 & ~umask_value;
        if (make_parents(path) != 0) {
            fprintf(stderr, "%s: %s: cannot "
                "create directory\n", prog, path);
            status = 1;
            free(path);
            return;
        }
        if (stat(path, &sb) == 0) {
            if (!S_ISDIR(sb.st_mode)) {
                fprintf(stderr, "%s: %s: exists "
                    "and is not a directory, "
                    "skipped\n", prog, path);
                status = 1;
                free(path);
                return;
            }
        } else if (mkdir(path, 0777) != 0) {
            fprintf(stderr, "%s: %s: cannot "
                "create directory, skipped\n",
                prog, path);
            status = 1;
            free(path);
            return;
        }
        defer_dir_mode(path, mode);
        if (opt_verbose)
            printf("%s\n", name);
        free(path);
        return;
    }
    if (member->num[TAR_MEMBER_TYPEFLAG] != TAR_TYPE_REGULAR &&
        member->num[TAR_MEMBER_TYPEFLAG] != TAR_TYPE_RESERVED) {
        fprintf(stderr, "%s: %s: unsupported "
            "type '%c', skipped\n", prog, name,
            member->num[TAR_MEMBER_TYPEFLAG] >= 32 &&
            member->num[TAR_MEMBER_TYPEFLAG] < 127 ?
            member->num[TAR_MEMBER_TYPEFLAG] : '?');
        if (link[0] != 0)
            fprintf(stderr, "%s: %s: link to %s\n",
                prog, name, link);
        status = 1;
        free(path);
        return;
    }
    if (mode == 0)
        mode = 0644 & ~umask_value;
    if (make_parents(path) != 0) {
        fprintf(stderr, "%s: %s: cannot create "
            "parent directory, skipped\n",
            prog, path);
        status = 1;
        free(path);
        return;
    }
    if (stat(path, &sb) == 0) {
        if (S_ISDIR(sb.st_mode)) {
            fprintf(stderr, "%s: %s: is a "
                "directory, skipped\n",
                prog, path);
            status = 1;
            free(path);
            return;
        }
        if (unlink(path) != 0) {
            fprintf(stderr, "%s: %s: cannot "
                "remove existing file, skipped\n",
                prog, path);
            status = 1;
            free(path);
            return;
        }
    }
    cur_fp = fopen(path, "wb");
    if (cur_fp == NULL) {
        /* FAT の 8.3 名や RAM FS の枠など、
         * 展開先に収まらない場合はここで
         * エラーとして報告して読み飛ばす。
         * 黙って切り捨てた名前では作らない。 */
        fprintf(stderr, "%s: %s: cannot create, "
            "skipped\n", prog, path);
        status = 1;
        free(path);
        return;
    }
    cur_path = path;
    cur_mode = mode;
    if (opt_verbose)
        printf("%s\n", name);
}

static int
read_archive(void)
{
    /* is は buf[8192] を含むため static に置く。
     * 局所に置くと KosabaOS 上でスタックトップを
     * 踏んで fault した (実測。gunzip の前例と同じ)。
     * 単一スレッドで再入しないため static でよい。 */
    static struct tar_stream is;
    tar_reader *reader;
    unsigned char *name_buf;
    unsigned char *link_buf;
    static unsigned char data_buf[4096];
    struct tar_read_job job;
    unsigned char *chunk;
    size_t chunk_len;
    size_t used;
    size_t produced;
    int finish;
    int r;
    size_t i;
    int *matched;
    size_t patterns;
    int selected;
    char *name;
    char *link;

    memset(&is, 0, sizeof(is));
    is.fp = stdin;
    if (opt_archive != NULL &&
        strcmp(opt_archive, "-") != 0) {
        is.fp = fopen(opt_archive, "rb");
        if (is.fp == NULL) {
            fprintf(stderr, "%s: %s: cannot open\n",
                prog, opt_archive);
            return 1;
        }
    } else if (isatty(0)) {
        fprintf(stderr,
            "%s: refusing to read archive "
            "from a terminal\n", prog);
        return 1;
    }
    /* -C は展開・一覧では先に全部適用する。
     * アーカイブは移動前に開いてあるので、
     * 相対パスは元の場所を指す (自前判断)。 */
    patterns = 0;
    for (i = 0; i < operands_len; i++) {
        if (operand_chdir[i]) {
            chdir_done = 1;
            if (chdir(operand_text[i]) != 0) {
                fprintf(stderr, "%s: %s: cannot "
                    "change directory\n",
                    prog, operand_text[i]);
                return 1;
            }
        } else {
            patterns++;
        }
    }
    matched = xmalloc(operands_len *
        sizeof(*matched));
    for (i = 0; i < operands_len; i++)
        matched[i] = 0;
    umask_value = (int)umask(0);
    umask((mode_t)umask_value);
    reader = xmalloc(sizeof(*reader));
    name_buf = xmalloc(4096);
    link_buf = xmalloc(4096);
    tar_read_init(reader, name_buf, 4096,
        link_buf, 4096);
    cur_fp = NULL;
    cur_path = NULL;

    while (1) {
        chunk_len = in_next(&is, &chunk, &finish);
        if ((is.state[0] & IS_ERROR) != 0) {
            status = 1;
            break;
        }
        r = tar_read(reader, chunk, chunk_len,
            finish,
            cur_fp != NULL ? data_buf : NULL,
            cur_fp != NULL ? sizeof(data_buf) : 0,
            &job);
        used = job.io[TAR_JOB_USED];
        produced = job.io[TAR_JOB_PRODUCED];
        is.state[IS_PLAIN_POS] += used;
        if (r == TAR_HEADER) {
            name = xstrdup((char *)name_buf);
            link = xstrdup((char *)link_buf);
            selected = patterns == 0;
            for (i = 0; i < operands_len; i++) {
                if (operand_chdir[i])
                    continue;
                if (member_matches(name,
                    operand_text[i]) ||
                    (name[0] == '.' &&
                    name[1] == '/' &&
                    member_matches(name + 2,
                    operand_text[i]))) {
                    matched[i] = 1;
                    selected = 1;
                }
            }
            if ((job.member.num[TAR_MEMBER_FLAGS] &
                (TAR_MEMBER_NAME_TRUNCATED |
                TAR_MEMBER_LINK_TRUNCATED)) != 0 ||
                strlen(name) != job.member.num64[TAR_MEMBER_NAME_LEN] ||
                strlen(link) != job.member.num64[TAR_MEMBER_LINK_LEN]) {
                fprintf(stderr, "%s: %s: name too "
                    "long, skipped\n", prog, name);
                status = 1;
                selected = 0;
            }
            if (selected && opt_mode == 't') {
                print_member(&job.member, name, link);
            } else if (selected &&
                opt_mode == 'x') {
                begin_extract(&job.member, name, link);
            }
            free(name);
            free(link);
            continue;
        }
        if (r == TAR_DATA) {
            if (cur_fp != NULL && produced > 0 &&
                fwrite(data_buf, 1, produced,
                    cur_fp) != produced) {
                fprintf(stderr, "%s: %s: write "
                    "error\n", prog,
                    cur_path != NULL ?
                    cur_path : "?");
                status = 1;
                fclose(cur_fp);
                cur_fp = NULL;
            }
            continue;
        }
        if (r == TAR_MEMBER_END) {
            finish_member();
            continue;
        }
        if (r == TAR_NEED_INPUT) {
            if (chunk_len > 0 && used == 0) {
                fprintf(stderr,
                    "%s: invalid archive\n", prog);
                status = 1;
                break;
            }
            if (chunk_len == 0 && finish) {
                fprintf(stderr,
                    "%s: truncated archive\n", prog);
                status = 1;
                break;
            }
            continue;
        }
        if (r == TAR_STREAM_END) {
            /* 終端の後ろはゼロ埋めだけを許す。
             * gzip の場合はトレーラの検査まで
             * 読み切る。 */
            while (1) {
                chunk_len = in_next(&is, &chunk,
                    &finish);
                if ((is.state[0] & IS_ERROR) != 0) {
                    status = 1;
                    break;
                }
                if (chunk_len == 0)
                    break;
                for (i = 0; i < chunk_len; i++) {
                    if (chunk[i] != 0) {
                        fprintf(stderr, "%s: "
                            "trailing garbage "
                            "after archive\n",
                            prog);
                        status = 1;
                        break;
                    }
                }
                is.state[IS_PLAIN_POS] += chunk_len;
                if (status != 0)
                    break;
            }
            break;
        }
        /* エラー */
        if (r == TAR_CHECKSUM_ERROR)
            fprintf(stderr,
                "%s: header checksum error\n", prog);
        else if (r == TAR_TRUNCATED)
            fprintf(stderr,
                "%s: truncated archive\n", prog);
        else
            fprintf(stderr,
                "%s: invalid archive\n", prog);
        status = 1;
        break;
    }
    finish_member();
    apply_dir_modes();
    for (i = 0; i < operands_len; i++) {
        if (!operand_chdir[i] && !matched[i]) {
            fprintf(stderr, "%s: %s: not found "
                "in archive\n", prog,
                operand_text[i]);
            status = 1;
        }
    }
    if (is.fp != stdin)
        fclose(is.fp);
    return status;
}

static void
set_mode(int mode)
{
    if (opt_mode != 0 && opt_mode != mode)
        usage();
    opt_mode = mode;
}

/* ハイフン形式のオプション1引数分を読む。
 * -f / -C は値がくっついていても次の引数
 * でもよい。次の引数を消費したらその番号を、
 * 消費しなければ 0 を返す。 */
static int
parse_option_arg(int argc, char **argv, int i)
{
    char *arg;
    size_t j;

    arg = argv[i];
    for (j = 1; arg[j] != 0; j++) {
        if (arg[j] == 'c' || arg[j] == 't' ||
            arg[j] == 'x') {
            set_mode(arg[j]);
        } else if (arg[j] == 'v') {
            opt_verbose = 1;
        } else if (arg[j] == 'z') {
            opt_gzip = 1;
        } else if (arg[j] == 'f' ||
            arg[j] == 'C') {
            char *value;
            if (arg[j + 1] != 0) {
                value = arg + j + 1;
            } else if (i + 1 < argc) {
                value = argv[i + 1];
                i++;
            } else {
                usage();
                value = NULL;
            }
            if (arg[j] == 'f')
                opt_archive = value;
            else
                add_operand(value, 1);
            return i;
        } else {
            usage();
        }
    }
    return i;
}

int
main(int argc, char **argv)
{
    int i;
    int r;
    int old_style;
    int seen_path;
    size_t j;
    char *arg;

    prog = argv[0];
    opt_mode = 0;
    opt_verbose = 0;
    opt_gzip = 0;
    opt_archive = NULL;
    status = 0;
    operand_text = NULL;
    operand_chdir = NULL;
    operands_len = 0;
    if (argc < 2)
        usage();

    /* モード文字形式 (tar czf archive ...)。
     * 最初の引数がモード文字と修飾文字だけで
     * できていて、モードを1つ含む場合に限る。
     * -f / -C の値は、文字の現れる順に次の
     * 引数から取る (歴史的な慣習)。 */
    old_style = 0;
    arg = argv[1];
    if (arg[0] != '-' && arg[0] != 0) {
        old_style = 1;
        r = 0;
        for (j = 0; arg[j] != 0; j++) {
            if (arg[j] == 'c' || arg[j] == 't' ||
                arg[j] == 'x')
                r = 1;
            else if (arg[j] != 'v' &&
                arg[j] != 'z' && arg[j] != 'f' &&
                arg[j] != 'C')
                old_style = 0;
        }
        if (!r)
            old_style = 0;
    }
    i = 1;
    if (old_style) {
        i = 2;
        for (j = 0; arg[j] != 0; j++) {
            if (arg[j] == 'c' || arg[j] == 't' ||
                arg[j] == 'x') {
                set_mode(arg[j]);
            } else if (arg[j] == 'v') {
                opt_verbose = 1;
            } else if (arg[j] == 'z') {
                opt_gzip = 1;
            } else if (arg[j] == 'f' ||
                arg[j] == 'C') {
                if (i >= argc)
                    usage();
                if (arg[j] == 'f')
                    opt_archive = argv[i];
                else
                    add_operand(argv[i], 1);
                i++;
            }
        }
    }

    /* ハイフン形式とオペランド。-C は
     * オペランドの間にも現れてよい (作成時は
     * その位置で移動する)。-- の後は全部
     * オペランド。 */
    seen_path = 0;
    for (; i < argc; i++) {
        arg = argv[i];
        if (strcmp(arg, "--") == 0) {
            i++;
            break;
        }
        if (arg[0] == '-' && arg[1] != 0 &&
            !seen_path && !old_style) {
            r = parse_option_arg(argc, argv, i);
            if (r > i)
                i = r;
            continue;
        }
        if (strcmp(arg, "-C") == 0) {
            if (i + 1 >= argc)
                usage();
            add_operand(argv[i + 1], 1);
            i++;
            continue;
        }
        if (arg[0] == '-' && arg[1] == 'C' &&
            arg[2] != 0) {
            add_operand(arg + 2, 1);
            continue;
        }
        seen_path = 1;
        add_operand(arg, 0);
    }
    for (; i < argc; i++)
        add_operand(argv[i], 0);

    if (opt_mode == 0)
        usage();
    if (opt_mode == 'c')
        return create_archive();
    return read_archive();
}
