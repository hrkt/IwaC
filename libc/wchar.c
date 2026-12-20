/* wchar.c -- ワイド文字の変換と分類
 * (設計は doc/locale-design.md)
 *
 * 現在の LC_CTYPE の codec / ctype 番号は
 * libc/locale.c の内部口から取る。ロケール
 * 定義の表は locale.c 側にあり、ここは
 * 番号ごとの処理だけを持つ。新しい文字集合は
 * codec 番号と処理を1組足す形で増やせる。
 * locale.c と分けてあるのは、setlocale だけ
 * 使う移植 (ls 等) の翻訳単位を膨らませない
 * ため (関数の署名上限)。
 *
 * 参照した仕様: ISO C の mbrtowc / wcrtomb /
 * isw* / tow*、POSIX の分類、RFC 3629。
 */
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include <errno.h>
#include <string.h>

#define CODEC_ASCII 0
#define CODEC_UTF8 1
#define CTYPE_ASCII 0
#define CTYPE_UTF8 1

int __locale_codec(void);
int __locale_ctype_kind(void);

/* --- 文字変換 ---
 * codec ごとの処理。足すときはここに1組足し、
 * decode_char / encode_char の分岐に加える */

/* 1文字の復号。戻り値は消費バイト数、0 は
 * ヌル文字、-1 は不正 (EILSEQ 設定済み)、
 * -2 は不完全 (状態に保持済み)。
 * ps は呼び出し側の状態 (NULL 不可、内部で用意) */
static int decode_ascii(wchar_t *pwc, char *s,
                        size_t n, mbstate_t *ps) {
    unsigned char c;
    if (n == 0)
        return -2;
    c = (unsigned char)s[0];
    if (c >= 128) {
        errno = EILSEQ;
        return -1;
    }
    if (pwc)
        *pwc = c;
    if (c == 0)
        return 0;
    return 1;
}

/* RFC 3629 の UTF-8。冗長符号化、サロゲート、
 * U+10FFFF 超え、継続バイト単独は不正。
 * 組み立ては局所変数で行い、状態へは不完全で
 * 戻るときだけ書き戻す */
static int decode_utf8(wchar_t *pwc, char *s,
                       size_t n, mbstate_t *ps) {
    size_t i = 0;
    int count = ps->count;
    int expected = ps->expected;
    int value = ps->value;
    int minimum = ps->minimum;
    if (count == 0) {
        unsigned char c;
        if (n == 0)
            return -2;
        c = (unsigned char)s[0];
        if (c < 128) {
            if (pwc)
                *pwc = c;
            if (c == 0)
                return 0;
            return 1;
        }
        if (c >= 0xC2 && c <= 0xDF) {
            expected = 2;
            value = c & 0x1F;
            minimum = 0x80;
        } else if (c >= 0xE0 && c <= 0xEF) {
            expected = 3;
            value = c & 0x0F;
            minimum = 0x800;
        } else if (c >= 0xF0 && c <= 0xF4) {
            expected = 4;
            value = c & 0x07;
            minimum = 0x10000;
        } else {
            errno = EILSEQ;
            return -1;
        }
        count = 1;
        i = 1;
    }
    while (count < expected) {
        unsigned char c;
        if (i >= n) {
            ps->count = count;
            ps->expected = expected;
            ps->value = value;
            ps->minimum = minimum;
            return -2;
        }
        c = (unsigned char)s[i];
        if (c < 0x80 || c > 0xBF) {
            ps->count = 0;
            errno = EILSEQ;
            return -1;
        }
        /* int の途中変数を介す: unsigned char との
         * 式を直接代入すると値が1バイトに切り詰め
         * られる形を実測したため (2026-12-21) */
        {
            int bits = c & 0x3F;
            value = (value << 6) | bits;
        }
        count++;
        i++;
    }
    ps->count = 0;
    ps->expected = 0;
    if (value < minimum || value > 0x10FFFF
        || (value >= 0xD800 && value <= 0xDFFF)) {
        errno = EILSEQ;
        return -1;
    }
    if (pwc)
        *pwc = value;
    return (int)i;
}

static int decode_char(wchar_t *pwc, char *s,
                       size_t n, mbstate_t *ps) {
    if (__locale_codec() == CODEC_UTF8)
        return decode_utf8(pwc, s, n, ps);
    return decode_ascii(pwc, s, n, ps);
}

static int encode_ascii(char *s, wchar_t wc) {
    if (wc < 0 || wc >= 128) {
        errno = EILSEQ;
        return -1;
    }
    s[0] = (char)wc;
    return 1;
}

static int encode_utf8(char *s, wchar_t wc) {
    if (wc < 0 || wc > 0x10FFFF
        || (wc >= 0xD800 && wc <= 0xDFFF)) {
        errno = EILSEQ;
        return -1;
    }
    if (wc < 0x80) {
        s[0] = (char)wc;
        return 1;
    }
    if (wc < 0x800) {
        s[0] = (char)(0xC0 | (wc >> 6));
        s[1] = (char)(0x80 | (wc & 0x3F));
        return 2;
    }
    if (wc < 0x10000) {
        s[0] = (char)(0xE0 | (wc >> 12));
        s[1] = (char)(0x80 | ((wc >> 6) & 0x3F));
        s[2] = (char)(0x80 | (wc & 0x3F));
        return 3;
    }
    s[0] = (char)(0xF0 | (wc >> 18));
    s[1] = (char)(0x80 | ((wc >> 12) & 0x3F));
    s[2] = (char)(0x80 | ((wc >> 6) & 0x3F));
    s[3] = (char)(0x80 | (wc & 0x3F));
    return 4;
}

static int encode_char(char *s, wchar_t wc) {
    if (__locale_codec() == CODEC_UTF8)
        return encode_utf8(s, wc);
    return encode_ascii(s, wc);
}

/* ISO C mbrtowc。不完全な列は (size_t)-2、
 * 不正な列は (size_t)-1 で errno=EILSEQ */
size_t mbrtowc(wchar_t *pwc, char *s, size_t n,
               mbstate_t *ps) {
    static mbstate_t internal;
    int r;
    if (!ps)
        ps = &internal;
    if (!s) {
        ps->count = 0;
        ps->expected = 0;
        return 0;
    }
    r = decode_char(pwc, s, n, ps);
    if (r < 0)
        return (size_t)r;
    return (size_t)r;
}

size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps) {
    static mbstate_t internal;
    char buf[4];
    int r;
    int i;
    if (!ps)
        ps = &internal;
    if (!s) {
        ps->count = 0;
        ps->expected = 0;
        return 1;
    }
    r = encode_char(buf, wc);
    if (r < 0)
        return (size_t)-1;
    for (i = 0; i < r; i++)
        s[i] = buf[i];
    return (size_t)r;
}

int mbsinit(mbstate_t *ps) {
    if (!ps)
        return 1;
    return ps->count == 0;
}

/* 状態なし版 (ISO C)。不完全な列は -1 */
int mbtowc(wchar_t *pwc, char *s, size_t n) {
    mbstate_t ps;
    int r;
    if (!s)
        return 0;
    ps.count = 0;
    ps.expected = 0;
    ps.value = 0;
    ps.minimum = 0;
    r = decode_char(pwc, s, n, &ps);
    if (r == -2) {
        errno = EILSEQ;
        return -1;
    }
    return r;
}

int mblen(char *s, size_t n) {
    return mbtowc(0, s, n);
}

int wctomb(char *s, wchar_t wc) {
    if (!s)
        return 0;
    return encode_char(s, wc);
}

size_t mbsrtowcs(wchar_t *dst, char **src,
                 size_t len, mbstate_t *ps) {
    static mbstate_t internal;
    size_t count = 0;
    char *p;
    if (!ps)
        ps = &internal;
    p = *src;
    while (!dst || count < len) {
        wchar_t wc;
        int r = decode_char(&wc, p, 4, ps);
        if (r < 0) {
            *src = p;
            return (size_t)-1;
        }
        if (dst)
            dst[count] = wc;
        count++;
        if (r == 0) {
            *src = 0;
            return count - 1;
        }
        p += r;
    }
    *src = p;
    return count;
}

size_t wcsrtombs(char *dst, wchar_t **src,
                 size_t len, mbstate_t *ps) {
    static mbstate_t internal;
    size_t count = 0;
    wchar_t *p;
    if (!ps)
        ps = &internal;
    p = *src;
    while (1) {
        char buf[4];
        int r = encode_char(buf, *p);
        int i;
        if (r < 0) {
            *src = p;
            return (size_t)-1;
        }
        if (dst && count + r > len) {
            *src = p;
            return count;
        }
        if (dst)
            for (i = 0; i < r; i++)
                dst[count + i] = buf[i];
        count += r;
        if (*p == 0) {
            *src = 0;
            return count - 1;
        }
        p++;
    }
}

size_t mbstowcs(wchar_t *dst, char *src, size_t n) {
    mbstate_t ps;
    char *p = src;
    ps.count = 0;
    ps.expected = 0;
    ps.value = 0;
    ps.minimum = 0;
    return mbsrtowcs(dst, &p, n, &ps);
}

size_t wcstombs(char *dst, wchar_t *src, size_t n) {
    mbstate_t ps;
    wchar_t *p = src;
    ps.count = 0;
    ps.expected = 0;
    ps.value = 0;
    ps.minimum = 0;
    if (!dst)
        n = (size_t)-1;
    return wcsrtombs(dst, &p, n, &ps);
}

/* --- 分類 ---
 * 範囲表で持つ。大きな配列初期化子は
 * .iwac.arrays を膨らませるため使わない。
 * 分類ビットの割り当ては自前判断 */
#define CL_ALPHA 1
#define CL_DIGIT 2
#define CL_SPACE 4
#define CL_LOWER 8
#define CL_UPPER 16
#define CL_XDIGIT 32

/* UTF-8 ロケールの分類範囲 (自前判断。
 * 根拠は設計メモ)。ASCII 部分は関数側で判定し、
 * ここは 128 以上だけを持つ。IwaC の制限で
 * 構造体配列の初期化子が書けないため、
 * 開始・終了・ビットの3本の配列で持つ */
static int range_lo[] = {
    0x00AA, 0x00B5, 0x00BA, 0x00C0, 0x00D8,
    0x00DF, 0x00F8, 0x0100, 0x0370, 0x0400,
    0x3040, 0x3400, 0x4E00, 0xAC00, 0xF900,
    0xFF10, 0xFF21, 0xFF41, 0xFF66, 0x20000
};
static int range_hi[] = {
    0x00AA, 0x00B5, 0x00BA, 0x00D6, 0x00DE,
    0x00F6, 0x00FF, 0x024F, 0x03FF, 0x04FF,
    0x30FF, 0x4DBF, 0x9FFF, 0xD7A3, 0xFAFF,
    0xFF19, 0xFF3A, 0xFF5A, 0xFF9D, 0x2FA1F
};
/* ビット値: ALPHA=1 DIGIT=2 SPACE=4 LOWER=8
 * UPPER=16 (初期化子に式が書けないため数値) */
static int range_bits[] = {
    1, 9, 1, 17, 17, 9, 9, 1, 1, 1,
    1, 1, 1, 1, 1, 2, 17, 9, 1, 1
};
#define N_UTF8_RANGES 20

/* Unicode White_Space のうち ASCII 以外 */
static int utf8_space_extra[] = {
    0x0085, 0x00A0, 0x1680, 0x2000, 0x2001,
    0x2002, 0x2003, 0x2004, 0x2005, 0x2006,
    0x2007, 0x2008, 0x2009, 0x200A, 0x2028,
    0x2029, 0x202F, 0x205F, 0x3000
};
#define N_SPACE_EXTRA 19

static int class_bits(wint_t wc) {
    int bits = 0;
    int i;
    if (wc < 0)
        return 0;
    if (wc < 128) {
        if (wc >= 'a' && wc <= 'z')
            bits |= CL_ALPHA | CL_LOWER;
        if (wc >= 'A' && wc <= 'Z')
            bits |= CL_ALPHA | CL_UPPER;
        if (wc >= '0' && wc <= '9')
            bits |= CL_DIGIT | CL_XDIGIT;
        if ((wc >= 'a' && wc <= 'f')
            || (wc >= 'A' && wc <= 'F'))
            bits |= CL_XDIGIT;
        if (wc == ' ' || (wc >= 9 && wc <= 13))
            bits |= CL_SPACE;
        return bits;
    }
    if (__locale_ctype_kind() != CTYPE_UTF8)
        return 0;
    for (i = 0; i < N_UTF8_RANGES; i++)
        if (wc >= range_lo[i] && wc <= range_hi[i])
            bits |= range_bits[i];
    for (i = 0; i < N_SPACE_EXTRA; i++)
        if (wc == utf8_space_extra[i])
            bits |= CL_SPACE;
    return bits;
}

int iswalpha(wint_t wc) {
    return (class_bits(wc) & CL_ALPHA) != 0;
}
int iswdigit(wint_t wc) {
    return (class_bits(wc) & CL_DIGIT) != 0;
}
int iswspace(wint_t wc) {
    return (class_bits(wc) & CL_SPACE) != 0;
}
int iswlower(wint_t wc) {
    return (class_bits(wc) & CL_LOWER) != 0;
}
int iswupper(wint_t wc) {
    return (class_bits(wc) & CL_UPPER) != 0;
}
int iswxdigit(wint_t wc) {
    return (class_bits(wc) & CL_XDIGIT) != 0;
}
int iswalnum(wint_t wc) {
    return (class_bits(wc) & (CL_ALPHA | CL_DIGIT)) != 0;
}
/* POSIX iswblank: 空白とタブだけ */
int iswblank(wint_t wc) {
    return wc == ' ' || wc == '\t';
}
int iswcntrl(wint_t wc) {
    if (wc < 0)
        return 0;
    if (wc < 32 || wc == 127)
        return 1;
    if (__locale_ctype_kind() == CTYPE_UTF8
        && wc >= 128 && wc <= 159)
        return 1;
    return 0;
}
int iswprint(wint_t wc) {
    if (wc < 32 || wc == 127)
        return 0;
    if (wc < 128)
        return 1;
    if (__locale_ctype_kind() != CTYPE_UTF8)
        return 0;
    if (wc <= 159 || wc > 0x10FFFF)
        return 0;
    if (wc >= 0xD800 && wc <= 0xDFFF)
        return 0;
    if (wc == 0x2028 || wc == 0x2029)
        return 0;
    return 1;
}
int iswgraph(wint_t wc) {
    return iswprint(wc) && !iswspace(wc);
}
int iswpunct(wint_t wc) {
    return iswgraph(wc) && !iswalnum(wc);
}

wint_t towlower(wint_t wc) {
    if (!iswupper(wc))
        return wc;
    if (wc >= 'A' && wc <= 'Z')
        return wc + 32;
    if (wc >= 0x00C0 && wc <= 0x00DE && wc != 0x00D7)
        return wc + 32;
    if (wc >= 0xFF21 && wc <= 0xFF3A)
        return wc + 32;
    return wc;
}

wint_t towupper(wint_t wc) {
    if (!iswlower(wc))
        return wc;
    if (wc >= 'a' && wc <= 'z')
        return wc - 32;
    if (wc >= 0x00E0 && wc <= 0x00FE && wc != 0x00F7)
        return wc - 32;
    if (wc >= 0xFF41 && wc <= 0xFF5A)
        return wc - 32;
    return wc;
}

/* wctype / wctrans の名前表。番号は自前判断 */
static char *wctype_name(int i) {
    switch (i) {
    case 0: return "alnum";
    case 1: return "alpha";
    case 2: return "blank";
    case 3: return "cntrl";
    case 4: return "digit";
    case 5: return "graph";
    case 6: return "lower";
    case 7: return "print";
    case 8: return "punct";
    case 9: return "space";
    case 10: return "upper";
    case 11: return "xdigit";
    }
    return "";
}
#define N_WCTYPE_NAMES 12

wctype_t wctype(char *name) {
    int i;
    for (i = 0; i < N_WCTYPE_NAMES; i++)
        if (strcmp(name, wctype_name(i)) == 0)
            return i + 1;
    return 0;
}

int iswctype(wint_t wc, wctype_t desc) {
    switch (desc) {
    case 1: return iswalnum(wc);
    case 2: return iswalpha(wc);
    case 3: return iswblank(wc);
    case 4: return iswcntrl(wc);
    case 5: return iswdigit(wc);
    case 6: return iswgraph(wc);
    case 7: return iswlower(wc);
    case 8: return iswprint(wc);
    case 9: return iswpunct(wc);
    case 10: return iswspace(wc);
    case 11: return iswupper(wc);
    case 12: return iswxdigit(wc);
    }
    return 0;
}

wctrans_t wctrans(char *name) {
    if (strcmp(name, "tolower") == 0)
        return 1;
    if (strcmp(name, "toupper") == 0)
        return 2;
    return 0;
}

wint_t towctrans(wint_t wc, wctrans_t desc) {
    if (desc == 1)
        return towlower(wc);
    if (desc == 2)
        return towupper(wc);
    return wc;
}
