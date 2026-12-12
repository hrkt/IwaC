/* stdio.c -- printf 一族 (設計は doc/libc.md)
 *
 * 書式の解釈と整形は fmt_core が1か所で担い、
 * 出力先は struct fmt_out で切り替える:
 *   buf != NULL: snprintf の宛先 (cap は終端の
 *                0 込みの容量。あふれた分は
 *                数えるだけ)
 *   buf == NULL: fd へ write で出す (printf)
 * 戻り値は「出力した (はずの) 長さ」で、
 * snprintf の約束に合わせる。
 *
 * %d はワード 1 つを読む (IwaC の int は
 * 8 バイト)。長さ修飾子 (h / l / ll / z / j /
 * t) は受け付けて読み飛ばし、どれもワードと
 * して扱う。%c は格上げ済みの int32 を読む。
 * %f は浮動小数点段2のときに足す。
 */
#include <stdio.h>
#include <string.h>

long write(int fd, char *buf, long len);

struct fmt_out {
    char *buf;
    long cap;
    long len;
    int fd;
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
    if (o->tused > 0) {
        write(o->fd, o->tmp, o->tused);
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
    o.fd = 1;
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

int printf(char *fmt, ...) {
    struct fmt_out o;
    va_list ap;
    long len;
    o.buf = NULL;
    o.cap = 0;
    o.len = 0;
    o.fd = 1;
    o.tused = 0;
    va_start(ap, fmt);
    len = fmt_core(&o, fmt, ap);
    va_end(ap);
    return len;
}

int puts(char *s) {
    long n;
    n = strlen(s);
    write(1, s, n);
    write(1, "\n", 1);
    return n + 1;
}

int putchar(int c) {
    char ch;
    ch = c;
    write(1, &ch, 1);
    return c;
}
