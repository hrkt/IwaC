/* stdio.c -- printf 一族と FILE (設計は doc/libc.md)
 *
 * 書式の解釈と整形は fmt_core が1か所で担い、
 * 出力先は struct fmt_out で切り替える:
 *   buf != NULL: snprintf の宛先 (cap は終端の
 *                0 込みの容量。あふれた分は
 *                数えるだけ)
 *   buf == NULL: FILE へ fwrite で出す
 * 戻り値は「出力した (はずの) 長さ」で、
 * snprintf の約束に合わせる。
 *
 * %d はワード 1 つを読む (IwaC の int は
 * 8 バイト)。長さ修飾子 (h / l / ll / z / j /
 * t) は受け付けて読み飛ばし、どれもワードと
 * して扱う。%c は格上げ済みの int32 を読む。
 * %f 一族は libc/fmt_float.c の正確な桁列を
 * 丸めて整形する (doc/printf-float.md)。
 *
 * FILE は malloc がまだ無いので静的な表に
 * 置く (最大 8 本、バッファ 512 バイト)。
 * stdout は行バッファ、stderr はバッファ
 * なし、他はフルバッファ。exit で全部
 * フラッシュする。
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>

#define FILE_READ 1
#define FILE_WRITE 2
#define FILE_EOF 4
#define FILE_ERR 8
#define FILE_LINEBUF 16
#define FILE_NOBUF 32
#define FILE_OPEN 64

#define NFILE 8
#define FILE_BUFSIZE 512

FILE __file_table[NFILE];
static char file_bufs[NFILE][FILE_BUFSIZE];
static int file_inited;

static void file_init(void) {
    int i;
    if (file_inited)
        return;
    file_inited = 1;
    for (i = 0; i < NFILE; i++) {
        __file_table[i].fd = -1;
        __file_table[i].flags = 0;
        __file_table[i].buf = file_bufs[i];
        __file_table[i].cap = FILE_BUFSIZE;
        __file_table[i].pos = 0;
        __file_table[i].len = 0;
    }
    __file_table[0].fd = 0;
    __file_table[0].flags = FILE_OPEN | FILE_READ;
    __file_table[1].fd = 1;
    __file_table[1].flags = FILE_OPEN | FILE_WRITE | FILE_LINEBUF;
    __file_table[2].fd = 2;
    __file_table[2].flags = FILE_OPEN | FILE_WRITE | FILE_NOBUF;
}

/* バッファに溜まった書き込み分を fd へ出す */
static int file_flush_buf(FILE *fp) {
    long done;
    if (fp->pos == 0)
        return 0;
    done = 0;
    while (done < fp->pos) {
        long n;
        char *b;
        b = fp->buf;
        n = write(fp->fd, b + done, fp->pos - done);
        if (n <= 0) {
            fp->flags = fp->flags | FILE_ERR;
            fp->pos = 0;
            return EOF;
        }
        done = done + n;
    }
    fp->pos = 0;
    return 0;
}

int fflush(FILE *fp) {
    int i;
    int r;
    file_init();
    if (fp != NULL) {
        if (fp->flags & FILE_WRITE)
            return file_flush_buf(fp);
        return 0;
    }
    r = 0;
    for (i = 0; i < NFILE; i++) {
        if ((__file_table[i].flags & FILE_OPEN) &&
            (__file_table[i].flags & FILE_WRITE)) {
            if (file_flush_buf(&__file_table[i]) != 0)
                r = EOF;
        }
    }
    return r;
}

FILE *fopen(char *path, char *mode) {
    int i;
    int fd;
    int flags;
    int oflags;
    file_init();
    flags = 0;
    oflags = 0;
    if (mode[0] == 'r') {
        flags = FILE_READ;
        oflags = O_RDONLY;
    } else if (mode[0] == 'w') {
        flags = FILE_WRITE;
        oflags = O_WRONLY | O_CREAT | O_TRUNC;
    } else if (mode[0] == 'a') {
        flags = FILE_WRITE;
        oflags = O_WRONLY | O_CREAT | O_APPEND;
    } else {
        errno = EINVAL;
        return NULL;
    }
    for (i = 1; mode[i] != 0; i++) {
        if (mode[i] == '+')
            flags = flags | FILE_READ | FILE_WRITE;
    }
    fd = open(path, oflags, 0666);
    if (fd < 0)
        return NULL;
    for (i = 0; i < NFILE; i++) {
        if (!(__file_table[i].flags & FILE_OPEN)) {
            __file_table[i].fd = fd;
            __file_table[i].flags = FILE_OPEN | flags;
            __file_table[i].pos = 0;
            __file_table[i].len = 0;
            return &__file_table[i];
        }
    }
    close(fd);
    errno = ENOMEM;
    return NULL;
}

/* fdopen -- 既に開いている fd を FILE で包む (POSIX)。
 * mode は fopen と同じ読み方で、fd の開き方とは
 * 照合しない (割り切り)。失敗したら fd は閉じない。
 * fclose で fd も閉じる。wc 最新版 (OpenBSD v1.32) の
 * 移植で追加した。 */
FILE *fdopen(int fd, char *mode) {
    int i;
    int flags;
    file_init();
    flags = 0;
    if (mode[0] == 'r') {
        flags = FILE_READ;
    } else if (mode[0] == 'w' || mode[0] == 'a') {
        flags = FILE_WRITE;
    } else {
        errno = EINVAL;
        return NULL;
    }
    for (i = 1; mode[i] != 0; i++) {
        if (mode[i] == '+')
            flags = flags | FILE_READ | FILE_WRITE;
    }
    for (i = 0; i < NFILE; i++) {
        if (!(__file_table[i].flags & FILE_OPEN)) {
            __file_table[i].fd = fd;
            __file_table[i].flags = FILE_OPEN | flags;
            __file_table[i].pos = 0;
            __file_table[i].len = 0;
            return &__file_table[i];
        }
    }
    errno = ENOMEM;
    return NULL;
}

/* freopen -- fp を閉じて path で開き直す。
 * head が stdin をファイルに付け替える形。
 * 開けなければ fp は閉じたまま NULL を返す。 */
FILE *freopen(char *path, char *mode, FILE *fp) {
    FILE *nf;
    fclose(fp);
    nf = fopen(path, mode);
    if (nf == NULL)
        return NULL;
    if (nf == fp)
        return fp;
    /* 表の席を fp へ移す */
    fp->fd = nf->fd;
    fp->flags = nf->flags;
    fp->pos = 0;
    fp->len = 0;
    nf->fd = -1;
    nf->flags = 0;
    return fp;
}

int fclose(FILE *fp) {
    int r;
    file_init();
    r = 0;
    if (fp->flags & FILE_WRITE) {
        if (file_flush_buf(fp) != 0)
            r = EOF;
    }
    if (close(fp->fd) != 0)
        r = EOF;
    fp->fd = -1;
    fp->flags = 0;
    fp->pos = 0;
    fp->len = 0;
    return r;
}

int ferror(FILE *fp) {
    file_init();
    return (fp->flags & FILE_ERR) != 0;
}

int fileno(FILE *fp) {
    file_init();
    return fp->fd;
}

void clearerr(FILE *fp) {
    file_init();
    fp->flags = fp->flags & ~(FILE_ERR | FILE_EOF);
}

void setbuf(FILE *fp, char *buf) {
    file_init();
    if (buf == NULL)
        fp->flags = fp->flags | FILE_NOBUF;
}

/* バッファの指定。実体のバッファは静的な表の
 * まま変えず、行バッファかどうかと無バッファ
 * だけを反映する (割り切り) */
int setvbuf(FILE *fp, char *buf, int mode, size_t size) {
    file_init();
    if (mode == _IONBF)
        fp->flags = fp->flags | FILE_NOBUF;
    else if (mode == _IOLBF) {
        fp->flags = fp->flags & ~FILE_NOBUF;
        fp->flags = fp->flags | FILE_LINEBUF;
    } else if (mode == _IOFBF) {
        fp->flags = fp->flags & ~FILE_NOBUF;
        fp->flags = fp->flags & ~FILE_LINEBUF;
    } else {
        return -1;
    }
    return 0;
}


int feof(FILE *fp) {
    file_init();
    return (fp->flags & FILE_EOF) != 0;
}

/* 読みバッファを補充する。読めたら 1、
 * 終端か失敗なら 0 */
static int file_fill(FILE *fp) {
    long n;
    char *b;
    b = fp->buf;
    n = read(fp->fd, b, fp->cap);
    if (n > 0) {
        fp->pos = 0;
        fp->len = n;
        return 1;
    }
    fp->pos = 0;
    fp->len = 0;
    if (n == 0)
        fp->flags = fp->flags | FILE_EOF;
    else
        fp->flags = fp->flags | FILE_ERR;
    return 0;
}

int fgetc(FILE *fp) {
    char *b;
    int c;
    file_init();
    if (fp->pos >= fp->len) {
        if (!file_fill(fp))
            return EOF;
    }
    b = fp->buf;
    c = b[fp->pos];
    fp->pos = fp->pos + 1;
    return c;
}

int getc(FILE *fp) {
    return fgetc(fp);
}

int getchar(void) {
    return fgetc(stdin);
}

char *fgets(char *s, int size, FILE *fp) {
    int i;
    int c;
    file_init();
    if (size <= 0)
        return NULL;
    i = 0;
    while (i < size - 1) {
        c = fgetc(fp);
        if (c == EOF)
            break;
        s[i] = c;
        i = i + 1;
        if (c == 10)
            break;
    }
    if (i == 0)
        return NULL;
    s[i] = 0;
    return s;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *fp) {
    char *dst;
    long total;
    long done;
    file_init();
    if (size == 0 || nmemb == 0)
        return 0;
    dst = ptr;
    total = size * nmemb;
    done = 0;
    while (done < total) {
        long avail;
        long want;
        long k;
        char *b;
        if (fp->pos >= fp->len) {
            /* 大きい読みはバッファを経由しない */
            if (total - done >= fp->cap) {
                long n;
                n = read(fp->fd, dst + done, total - done);
                if (n > 0) {
                    done = done + n;
                    continue;
                }
                if (n == 0)
                    fp->flags = fp->flags | FILE_EOF;
                else
                    fp->flags = fp->flags | FILE_ERR;
                break;
            }
            if (!file_fill(fp))
                break;
        }
        avail = fp->len - fp->pos;
        want = total - done;
        if (want > avail)
            want = avail;
        b = fp->buf;
        for (k = 0; k < want; k++)
            dst[done + k] = b[fp->pos + k];
        fp->pos = fp->pos + want;
        done = done + want;
    }
    return done / size;
}

int fputc(int c, FILE *fp) {
    char *b;
    file_init();
    if (fp->flags & FILE_NOBUF) {
        char ch;
        ch = c;
        if (write(fp->fd, &ch, 1) != 1) {
            fp->flags = fp->flags | FILE_ERR;
            return EOF;
        }
        return c;
    }
    b = fp->buf;
    b[fp->pos] = c;
    fp->pos = fp->pos + 1;
    if (fp->pos >= fp->cap ||
        ((fp->flags & FILE_LINEBUF) && c == 10)) {
        if (file_flush_buf(fp) != 0)
            return EOF;
    }
    return c;
}

size_t fwrite(void *ptr, size_t size, size_t nmemb, FILE *fp) {
    char *src;
    long total;
    long done;
    file_init();
    if (size == 0 || nmemb == 0)
        return 0;
    src = ptr;
    total = size * nmemb;
    done = 0;
    if (fp->flags & FILE_NOBUF) {
        while (done < total) {
            long n;
            n = write(fp->fd, src + done, total - done);
            if (n <= 0) {
                fp->flags = fp->flags | FILE_ERR;
                break;
            }
            done = done + n;
        }
        return done / size;
    }
    while (done < total) {
        long room;
        long want;
        long k;
        char *b;
        int has_nl;
        if (fp->pos >= fp->cap) {
            if (file_flush_buf(fp) != 0)
                break;
        }
        room = fp->cap - fp->pos;
        want = total - done;
        if (want > room)
            want = room;
        b = fp->buf;
        has_nl = 0;
        for (k = 0; k < want; k++) {
            b[fp->pos + k] = src[done + k];
            if (src[done + k] == 10)
                has_nl = 1;
        }
        fp->pos = fp->pos + want;
        done = done + want;
        if (fp->pos >= fp->cap ||
            ((fp->flags & FILE_LINEBUF) && has_nl)) {
            if (file_flush_buf(fp) != 0)
                break;
        }
    }
    return done / size;
}

int fputs(char *s, FILE *fp) {
    long n;
    n = strlen(s);
    if (fwrite(s, 1, n, fp) != n)
        return EOF;
    return 0;
}

int fseek(FILE *fp, long offset, int whence) {
    long r;
    file_init();
    if (fp->flags & FILE_WRITE) {
        if (file_flush_buf(fp) != 0)
            return -1;
    }
    /* 読みバッファの残り分だけ現在位置を戻す */
    if (whence == SEEK_CUR && fp->len > fp->pos)
        offset = offset - (fp->len - fp->pos);
    r = lseek(fp->fd, offset, whence);
    if (r < 0)
        return -1;
    fp->pos = 0;
    fp->len = 0;
    fp->flags = fp->flags & ~FILE_EOF;
    return 0;
}

long ftell(FILE *fp) {
    long r;
    file_init();
    if (fp->flags & FILE_WRITE) {
        if (file_flush_buf(fp) != 0)
            return -1;
    }
    r = lseek(fp->fd, 0, SEEK_CUR);
    if (r < 0)
        return -1;
    if (fp->len > fp->pos)
        r = r - (fp->len - fp->pos);
    return r;
}

/* off_t は long と同じ幅なので fseek / ftell へ
 * そのまま渡す */
int fseeko(FILE *fp, long offset, int whence) {
    return fseek(fp, offset, whence);
}

long ftello(FILE *fp) {
    return ftell(fp);
}

/* KosabaOS 向け入口のフック (iwac の約束):
 * main から戻った後、exit の前に呼ばれる。
 * 改行で終わらない printf もここで出る */
void kosaba_flush(void) {
    fflush(NULL);
}

void exit(int status) {
    fflush(NULL);
    _exit(status);
    /* 戻らないはず。戻ってきたら止まる */
    while (1) {
    }
}

struct fmt_out {
    char *buf;
    long cap;
    long len;
    FILE *fp;
    char tmp[128];
    int tused;
};

/* 書式指定 1 つ分の解析結果 (引数の上限 8 つに
 * 収めるため、fmt_int へはこれで渡す) */
struct fmt_spec {
    long width;
    long prec;
    int flag_minus;
    int flag_zero;
    int flag_plus;
    int flag_space;
    int flag_hash;
};

static void fmt_flush(struct fmt_out *o) {
    if (o->tused > 0 && o->fp != NULL) {
        fwrite(o->tmp, 1, o->tused, o->fp);
        o->tused = 0;
    }
}

static void fmt_ch(struct fmt_out *o, int c) {
    if (o->buf != NULL) {
        char *b;
        b = o->buf;
        if (o->len < o->cap - 1)
            b[o->len] = c;
    } else {
        o->tmp[o->tused] = c;
        o->tused = o->tused + 1;
        if (o->tused == 128)
            fmt_flush(o);
    }
    o->len = o->len + 1;
}

static void fmt_strn(struct fmt_out *o, char *s, long n) {
    long i;
    for (i = 0; i < n; i++)
        fmt_ch(o, s[i]);
}

static void fmt_pad(struct fmt_out *o, int c, long n) {
    while (n > 0) {
        fmt_ch(o, c);
        n = n - 1;
    }
}

/* 整数 1 つ分の整形。mag は符号なしの大きさ、
 * sign は '-' / '+' / ' ' / 0、prefix は
 * "0x" 等か NULL。sp->prec は最小桁数 (-1 なら
 * 指定なし)、sp->width は全体の最小幅 */
static void fmt_int(struct fmt_out *o, unsigned long mag,
                    int base, int upper, int sign,
                    char *prefix, struct fmt_spec *sp) {
    char digs[64];
    int nd;
    long body;
    long zeros;
    long spaces;
    nd = 0;
    if (mag == 0) {
        if (sp->prec != 0) {
            digs[nd] = '0';
            nd = nd + 1;
        }
    } else {
        while (mag > 0) {
            int d;
            d = mag % base;
            if (d < 10)
                digs[nd] = '0' + d;
            else if (upper)
                digs[nd] = 'A' + d - 10;
            else
                digs[nd] = 'a' + d - 10;
            nd = nd + 1;
            mag = mag / base;
        }
    }
    zeros = 0;
    if (sp->prec > nd)
        zeros = sp->prec - nd;
    body = nd + zeros;
    if (sign != 0)
        body = body + 1;
    if (prefix != NULL)
        body = body + strlen(prefix);
    spaces = 0;
    if (sp->width > body)
        spaces = sp->width - body;
    /* 0 詰めは符号と接頭辞の後ろに入る。
     * 精度指定があるときは効かない */
    if (sp->flag_zero && !sp->flag_minus && sp->prec < 0) {
        zeros = zeros + spaces;
        spaces = 0;
    }
    if (!sp->flag_minus)
        fmt_pad(o, ' ', spaces);
    if (sign != 0)
        fmt_ch(o, sign);
    if (prefix != NULL)
        fmt_strn(o, prefix, strlen(prefix));
    fmt_pad(o, '0', zeros);
    while (nd > 0) {
        nd = nd - 1;
        fmt_ch(o, digs[nd]);
    }
    if (sp->flag_minus)
        fmt_pad(o, ' ', spaces);
}

/* 浮動小数点変換の核は libc/fmt_float.c。
 * 正確な桁列 (10進または16進) を受け取り、
 * ここでは丸めと整形だけを行う。
 * 設計は doc/printf-float.md */
int __fmt_float_decimal(double v, char *digs, int *ndig,
                        int *exp10, int *sign);
int __fmt_float_hex(double v, char *digs, int *ndig,
                    int *exp2, int *sign);

static int
fmt_digit_val(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    return c - 'a' + 10;
}

static int
fmt_digit_ch(int v, int upper)
{
    if (v < 10)
        return '0' + v;
    if (upper)
        return 'A' + v - 10;
    return 'a' + v - 10;
}

/* 桁列 digs (ndig 桁、末尾 0 なし、正確な値) を
 * keep 桁に丸める。base は 10 か 16。
 * 丸めは最近接偶数: 捨てる部分がちょうど半分
 * (半分の桁 + 以降全部 0) のときは、残る最後の
 * 桁が偶数になる方へ寄せる。keep が 0 のときは
 * 先頭桁の1つ上の位へ丸める (残る桁は暗黙の0)。
 * keep が負なら半分にも届かないのでゼロになる。
 * 桁上がりで桁数が増えたら *exp を1つ上げる。
 * 戻り値は丸めた後の桁数 (ゼロは1) */
static int
fmt_round(char *digs, int ndig, long keep, int base,
          int *exp)
{
    int d;
    int rest;
    int up;
    long i;
    if (keep >= ndig)
        return ndig;
    if (keep < 0) {
        digs[0] = '0';
        digs[1] = 0;
        return 1;
    }
    d = fmt_digit_val(digs[keep]);
    rest = 0;
    for (i = keep + 1; i < ndig; i++) {
        if (digs[i] != '0')
            rest = 1;
    }
    up = 0;
    if (d > base / 2)
        up = 1;
    else if (d == base / 2) {
        if (rest)
            up = 1;
        else if (keep > 0 &&
                 (fmt_digit_val(digs[keep - 1]) & 1))
            up = 1;
    }
    if (!up) {
        if (keep == 0) {
            digs[0] = '0';
            digs[1] = 0;
            return 1;
        }
        digs[keep] = 0;
        return (int)keep;
    }
    if (keep == 0) {
        digs[0] = '1';
        digs[1] = 0;
        *exp = *exp + 1;
        return 1;
    }
    i = keep - 1;
    while (i >= 0) {
        int v;
        v = fmt_digit_val(digs[i]) + 1;
        if (v < base) {
            digs[i] = fmt_digit_ch(v, 0);
            digs[keep] = 0;
            return (int)keep;
        }
        digs[i] = '0';
        i = i - 1;
    }
    /* 999 -> 1000 の形。指数を上げて 1 だけ残す */
    digs[0] = '1';
    digs[1] = 0;
    *exp = *exp + 1;
    return 1;
}

/* 指数部の桁数 (符号は含まない) */
static int
fmt_exp_digits(int exp)
{
    int n;
    n = 1;
    if (exp < 0)
        exp = -exp;
    while (exp >= 10) {
        exp = exp / 10;
        n = n + 1;
    }
    return n;
}

static void
fmt_put_exp(struct fmt_out *o, int ech, int exp, int minw)
{
    char buf[16];
    int n;
    int i;
    int v;
    fmt_ch(o, ech);
    if (exp < 0) {
        fmt_ch(o, '-');
        v = -exp;
    } else {
        fmt_ch(o, '+');
        v = exp;
    }
    n = 0;
    if (v == 0) {
        buf[n] = '0';
        n = n + 1;
    }
    while (v > 0) {
        buf[n] = '0' + (v % 10);
        n = n + 1;
        v = v / 10;
    }
    for (i = n; i < minw; i++)
        fmt_ch(o, '0');
    while (n > 0) {
        n = n - 1;
        fmt_ch(o, buf[n]);
    }
}

/* inf / nan の整形。0 詰めは効かない */
static void
fmt_float_word(struct fmt_out *o, char *word, int sign,
               struct fmt_spec *sp)
{
    long body;
    long spaces;
    body = 3;
    if (sign != 0)
        body = body + 1;
    spaces = 0;
    if (sp->width > body)
        spaces = sp->width - body;
    if (!sp->flag_minus)
        fmt_pad(o, ' ', spaces);
    if (sign != 0)
        fmt_ch(o, sign);
    fmt_strn(o, word, 3);
    if (sp->flag_minus)
        fmt_pad(o, ' ', spaces);
}

/* %a / %A の整形。digs は16進の正確な桁列 */
static void
fmt_float_hex(struct fmt_out *o, double v, int upper,
              int sign, struct fmt_spec *sp)
{
    char digs[16];
    int ndig;
    int exp2;
    int sgn;
    int cls;
    long prec;
    long eff;
    long body;
    long spaces;
    long zeros;
    int point;
    int i;
    cls = __fmt_float_hex(v, digs, &ndig, &exp2, &sgn);
    if (cls != 0) {
        if (cls == 1)
            fmt_float_word(o, upper ? "INF" : "inf",
                           sign, sp);
        else
            fmt_float_word(o, upper ? "NAN" : "nan",
                           sign, sp);
        return;
    }
    if (sp->prec < 0) {
        /* 精度省略: 正確に表せるだけ出す */
        eff = ndig - 1;
    } else {
        prec = sp->prec;
        ndig = fmt_round(digs, ndig, prec + 1, 16,
                         &exp2);
        eff = prec;
    }
    point = (eff > 0 || sp->flag_hash);
    body = 2 + 1 + eff + 2 + fmt_exp_digits(exp2);
    if (point)
        body = body + 1;
    if (sign != 0)
        body = body + 1;
    spaces = 0;
    if (sp->width > body)
        spaces = sp->width - body;
    zeros = 0;
    if (sp->flag_zero && !sp->flag_minus) {
        zeros = spaces;
        spaces = 0;
    }
    if (!sp->flag_minus)
        fmt_pad(o, ' ', spaces);
    if (sign != 0)
        fmt_ch(o, sign);
    fmt_ch(o, '0');
    fmt_ch(o, upper ? 'X' : 'x');
    /* 0 詰めは 0x の後ろに入る */
    fmt_pad(o, '0', zeros);
    fmt_ch(o, fmt_digit_ch(fmt_digit_val(digs[0]),
                           upper));
    if (point) {
        long shown;
        fmt_ch(o, '.');
        shown = eff;
        if (shown > ndig - 1)
            shown = ndig - 1;
        for (i = 0; i < shown; i++) {
            fmt_ch(o, fmt_digit_ch(
                fmt_digit_val(digs[1 + i]), upper));
        }
        /* 正確な展開が終わった先は 0 で埋める */
        fmt_pad(o, '0', eff - shown);
    }
    fmt_put_exp(o, upper ? 'P' : 'p', exp2, 1);
    if (sp->flag_minus)
        fmt_pad(o, ' ', spaces);
}

/* %f / %e / %g 一族の整形。
 * digs は10進の正確な桁列で、値は
 * digs[0].digs[1..] * 10^exp10 */
static void
fmt_float_dec(struct fmt_out *o, double v, int conv,
              int upper, int sign, struct fmt_spec *sp)
{
    char digs[800];
    int ndig;
    int exp10;
    int sgn;
    int cls;
    long prec;
    long prec_f;
    long eff;
    int estyle;
    int point;
    long int_digits;
    long exp_len;
    long body;
    long spaces;
    long zeros;
    cls = __fmt_float_decimal(v, digs, &ndig, &exp10,
                              &sgn);
    if (cls != 0) {
        if (cls == 1)
            fmt_float_word(o, upper ? "INF" : "inf",
                           sign, sp);
        else
            fmt_float_word(o, upper ? "NAN" : "nan",
                           sign, sp);
        return;
    }
    estyle = 0;
    if (conv == 'f' || conv == 'F') {
        prec = sp->prec;
        if (prec < 0)
            prec = 6;
        ndig = fmt_round(digs, ndig, exp10 + 1 + prec,
                         10, &exp10);
        prec_f = prec;
    } else if (conv == 'e' || conv == 'E') {
        prec = sp->prec;
        if (prec < 0)
            prec = 6;
        ndig = fmt_round(digs, ndig, prec + 1, 10,
                         &exp10);
        prec_f = prec;
        estyle = 1;
    } else {
        /* %g: 有効数字 prec 桁に丸めてから、
         * 指数で %f 形か %e 形かを決める */
        prec = sp->prec;
        if (prec < 0)
            prec = 6;
        if (prec == 0)
            prec = 1;
        ndig = fmt_round(digs, ndig, prec, 10, &exp10);
        while (ndig > 1 && digs[ndig - 1] == '0') {
            ndig = ndig - 1;
            digs[ndig] = 0;
        }
        if (prec > exp10 && exp10 >= -4) {
            prec_f = prec - 1 - exp10;
        } else {
            prec_f = prec - 1;
            estyle = 1;
        }
    }
    /* 小数部の出す桁数。%g は末尾の 0 を落とす
     * (# のときは落とさない) */
    eff = prec_f;
    if ((conv == 'g' || conv == 'G') && !sp->flag_hash) {
        if (estyle) {
            if (eff > ndig - 1)
                eff = ndig - 1;
        } else {
            long last;
            last = ndig - 1;
            if (last > exp10 + prec_f)
                last = exp10 + prec_f;
            eff = last - exp10;
            if (eff < 0)
                eff = 0;
        }
    }
    point = (eff > 0 || sp->flag_hash);
    if (estyle)
        int_digits = 1;
    else if (exp10 >= 0)
        int_digits = exp10 + 1;
    else
        int_digits = 1;
    exp_len = 0;
    if (estyle) {
        int ed;
        ed = fmt_exp_digits(exp10);
        if (ed < 2)
            ed = 2;
        exp_len = 2 + ed;
    }
    body = int_digits + eff + exp_len;
    if (point)
        body = body + 1;
    if (sign != 0)
        body = body + 1;
    spaces = 0;
    if (sp->width > body)
        spaces = sp->width - body;
    zeros = 0;
    if (sp->flag_zero && !sp->flag_minus) {
        zeros = spaces;
        spaces = 0;
    }
    if (!sp->flag_minus)
        fmt_pad(o, ' ', spaces);
    if (sign != 0)
        fmt_ch(o, sign);
    fmt_pad(o, '0', zeros);
    if (estyle) {
        fmt_ch(o, digs[0]);
    } else if (exp10 < 0) {
        fmt_ch(o, '0');
    } else {
        int i;
        for (i = 0; i <= exp10; i++) {
            if (i < ndig)
                fmt_ch(o, digs[i]);
            else
                fmt_ch(o, '0');
        }
    }
    if (point) {
        fmt_ch(o, '.');
        if (eff > 0) {
            if (estyle) {
                long shown;
                int i;
                shown = eff;
                if (shown > ndig - 1)
                    shown = ndig - 1;
                for (i = 0; i < shown; i++)
                    fmt_ch(o, digs[1 + i]);
                fmt_pad(o, '0', eff - shown);
            } else {
                /* 小数部の桁位置は桁列の添字
                 * exp10+1 から exp10+eff まで。
                 * 添字が負の分と桁列を超えた分は
                 * 0 で、数えて出す */
                long start;
                long lead;
                long first;
                long last;
                long i;
                start = exp10 + 1;
                lead = 0;
                if (start < 0) {
                    lead = -start;
                    if (lead > eff)
                        lead = eff;
                }
                fmt_pad(o, '0', lead);
                first = start;
                if (first < 0)
                    first = 0;
                last = exp10 + eff;
                if (last > ndig - 1)
                    last = ndig - 1;
                for (i = first; i <= last; i++)
                    fmt_ch(o, digs[i]);
                if (last >= first)
                    fmt_pad(o, '0',
                            eff - lead - (last - first + 1));
                else
                    fmt_pad(o, '0', eff - lead);
            }
        }
    }
    if (estyle)
        fmt_put_exp(o, upper ? 'E' : 'e', exp10, 2);
    if (sp->flag_minus)
        fmt_pad(o, ' ', spaces);
}

static void
fmt_float(struct fmt_out *o, double v, int conv,
          struct fmt_spec *sp)
{
    int upper;
    int sign;
    unsigned long bits;
    upper = (conv >= 'A' && conv <= 'Z');
    bits = *(unsigned long *)&v;
    if (bits >> 63)
        sign = '-';
    else if (sp->flag_plus)
        sign = '+';
    else if (sp->flag_space)
        sign = ' ';
    else
        sign = 0;
    if (conv == 'a' || conv == 'A')
        fmt_float_hex(o, v, upper, sign, sp);
    else
        fmt_float_dec(o, v, conv, upper, sign, sp);
}

/* 書式文字列を解釈して出す本体 */
static long fmt_core(struct fmt_out *o, char *fmt, va_list ap) {
    long i;
    i = 0;
    while (fmt[i] != 0) {
        struct fmt_spec sp;
        int conv;
        if (fmt[i] != '%') {
            fmt_ch(o, fmt[i]);
            i = i + 1;
            continue;
        }
        i = i + 1;
        if (fmt[i] == 0)
            break;
        sp.flag_minus = 0;
        sp.flag_zero = 0;
        sp.flag_plus = 0;
        sp.flag_space = 0;
        sp.flag_hash = 0;
        while (1) {
            if (fmt[i] == '-')
                sp.flag_minus = 1;
            else if (fmt[i] == '0')
                sp.flag_zero = 1;
            else if (fmt[i] == '+')
                sp.flag_plus = 1;
            else if (fmt[i] == ' ')
                sp.flag_space = 1;
            else if (fmt[i] == '#')
                sp.flag_hash = 1;
            else
                break;
            i = i + 1;
        }
        sp.width = 0;
        if (fmt[i] == '*') {
            sp.width = va_arg(ap, int64);
            if (sp.width < 0) {
                sp.flag_minus = 1;
                sp.width = -sp.width;
            }
            i = i + 1;
        } else {
            while (fmt[i] >= '0' && fmt[i] <= '9') {
                sp.width = sp.width * 10 + (fmt[i] - '0');
                i = i + 1;
            }
        }
        sp.prec = -1;
        if (fmt[i] == '.') {
            i = i + 1;
            sp.prec = 0;
            if (fmt[i] == '*') {
                sp.prec = va_arg(ap, int64);
                if (sp.prec < 0)
                    sp.prec = -1;
                i = i + 1;
            } else {
                while (fmt[i] >= '0' && fmt[i] <= '9') {
                    sp.prec = sp.prec * 10 + (fmt[i] - '0');
                    i = i + 1;
                }
            }
        }
        /* 長さ修飾子は読み飛ばす (全部ワード扱い) */
        while (fmt[i] == 'h' || fmt[i] == 'l' ||
               fmt[i] == 'z' || fmt[i] == 'j' ||
               fmt[i] == 't' || fmt[i] == 'q')
            i = i + 1;
        conv = fmt[i];
        if (conv != 0)
            i = i + 1;
        if (conv == 'd' || conv == 'i') {
            long v;
            unsigned long mag;
            int sign;
            v = va_arg(ap, int64);
            sign = 0;
            if (v < 0) {
                sign = '-';
                mag = 0 - v;
            } else {
                mag = v;
                if (sp.flag_plus)
                    sign = '+';
                else if (sp.flag_space)
                    sign = ' ';
            }
            fmt_int(o, mag, 10, 0, sign, NULL, &sp);
        } else if (conv == 'u' || conv == 'x' ||
                   conv == 'X' || conv == 'o') {
            unsigned long mag;
            int base;
            char *prefix;
            mag = va_arg(ap, uint64);
            base = 10;
            prefix = NULL;
            if (conv == 'x' || conv == 'X') {
                base = 16;
                if (sp.flag_hash && mag != 0)
                    prefix = (conv == 'x') ? "0x" : "0X";
            } else if (conv == 'o') {
                base = 8;
                if (sp.flag_hash && mag != 0)
                    prefix = "0";
            }
            fmt_int(o, mag, base, conv == 'X', 0, prefix, &sp);
        } else if (conv == 'c') {
            int c;
            long spaces;
            c = va_arg(ap, int32);
            spaces = 0;
            if (sp.width > 1)
                spaces = sp.width - 1;
            if (!sp.flag_minus)
                fmt_pad(o, ' ', spaces);
            fmt_ch(o, c);
            if (sp.flag_minus)
                fmt_pad(o, ' ', spaces);
        } else if (conv == 's') {
            char *s;
            long n;
            long spaces;
            s = va_arg(ap, char *);
            if (s == NULL)
                s = "(null)";
            n = strlen(s);
            if (sp.prec >= 0 && sp.prec < n)
                n = sp.prec;
            spaces = 0;
            if (sp.width > n)
                spaces = sp.width - n;
            if (!sp.flag_minus)
                fmt_pad(o, ' ', spaces);
            fmt_strn(o, s, n);
            if (sp.flag_minus)
                fmt_pad(o, ' ', spaces);
        } else if (conv == 'p') {
            unsigned long mag;
            mag = va_arg(ap, uint64);
            if (mag == 0) {
                long spaces;
                spaces = 0;
                if (sp.width > 5)
                    spaces = sp.width - 5;
                if (!sp.flag_minus)
                    fmt_pad(o, ' ', spaces);
                fmt_strn(o, "(nil)", 5);
                if (sp.flag_minus)
                    fmt_pad(o, ' ', spaces);
            } else {
                fmt_int(o, mag, 16, 0, 0, "0x", &sp);
            }
        } else if (conv == 'f' || conv == 'F' ||
                   conv == 'e' || conv == 'E' ||
                   conv == 'g' || conv == 'G' ||
                   conv == 'a' || conv == 'A') {
            double v;
            v = va_arg(ap, double);
            fmt_float(o, v, conv, &sp);
        } else if (conv == '%') {
            fmt_ch(o, '%');
        } else if (conv != 0) {
            /* 知らない変換はそのまま出す */
            fmt_ch(o, '%');
            fmt_ch(o, conv);
        }
    }
    fmt_flush(o);
    return o->len;
}

int vsnprintf(char *buf, size_t n, char *fmt, va_list ap) {
    struct fmt_out o;
    long len;
    o.buf = buf;
    o.cap = n;
    o.len = 0;
    o.fp = NULL;
    o.tused = 0;
    len = fmt_core(&o, fmt, ap);
    if (n > 0) {
        if (len < n)
            buf[len] = 0;
        else
            buf[n - 1] = 0;
    }
    return len;
}

int snprintf(char *buf, size_t n, char *fmt, ...) {
    va_list ap;
    int len;
    va_start(ap, fmt);
    len = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return len;
}

int sprintf(char *buf, char *fmt, ...) {
    va_list ap;
    int len;
    va_start(ap, fmt);
    /* 容量は十分大きいものとして扱う */
    len = vsnprintf(buf, 1073741824, fmt, ap);
    va_end(ap);
    return len;
}

int vfprintf(FILE *fp, char *fmt, va_list ap) {
    struct fmt_out o;
    file_init();
    o.buf = NULL;
    o.cap = 0;
    o.len = 0;
    o.fp = fp;
    o.tused = 0;
    return fmt_core(&o, fmt, ap);
}

int fprintf(FILE *fp, char *fmt, ...) {
    va_list ap;
    int len;
    va_start(ap, fmt);
    len = vfprintf(fp, fmt, ap);
    va_end(ap);
    return len;
}

int printf(char *fmt, ...) {
    va_list ap;
    int len;
    va_start(ap, fmt);
    len = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return len;
}

int puts(char *s) {
    long n;
    n = strlen(s);
    if (fwrite(s, 1, n, stdout) != n)
        return EOF;
    if (fputc(10, stdout) == EOF)
        return EOF;
    return n + 1;
}

int putchar(int c) {
    return fputc(c, stdout);
}

void rewind(FILE *fp) {
    fseek(fp, 0, SEEK_SET);
    clearerr(fp);
}
