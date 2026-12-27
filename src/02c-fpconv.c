#include "iwac.h"

/* ================================================================
 * 02c-fpconv.c -- 浮動小数点リテラルの変換器 (v46)
 *
 * 10進リテラルを double のビットパターンへ、整数演算
 * だけで正確に (最近接偶数) 変換する部分。設計と作法は
 * src/02-parse.c の fp_bits の節のコメントと
 * doc/float.md にある。
 *
 * なぜ別断片か: v46 で 02-parse.c が大きくなり、その
 * 翻訳単位 (decls.c + 02-parse.c) が断片プロファイル
 * (kosaba/build-frag.sh) の変数・ノード上限に触れた
 * ため、v37 で宣言まわりを 02b-decl.c へ分けた前例に
 * 倣って変換器の関数だけをここへ出した。ビットの
 * 置き場 (fp_bits) と作業場 (fp_bn_a/b/c)、取り込みの
 * 控え (fp_pend / fp_folded) は 02-parse.c に残して
 * あり、名前の登録順は変えていない (02-parse.c 側に
 * 前方宣言が元の位置にある)。
 * ================================================================ */

void bn_clear(long *w) {
    for (int i = 0; i < 128; i++)
        w[i] = 0;
}

int bn_is_zero(long *w) {
    for (int i = 0; i < 128; i++)
        if (w[i] != 0)
            return 0;
    return 1;
}

/* ビット長 (最上位の 1 の位置 + 1)。0 なら 0 */
int bn_bitlen(long *w) {
    for (int i = 127; i >= 0; i--) {
        if (w[i] != 0) {
            int b = 0;
            long v = w[i];
            while (v != 0) {
                b++;
                v = v >> 1;
            }
            return i * 32 + b;
        }
    }
    return 0;
}

/* w = w * m (m は小さい正の数)。128語に収まらなければ
 * 0 を返す (成功は 1) */
int bn_mul_small(long *w, long m) {
    long carry = 0;
    for (int i = 0; i < 128; i++) {
        long cur = w[i] * m + carry;
        w[i] = cur & 0xFFFFFFFFL;
        carry = cur >> 32;
    }
    return carry == 0;
}

/* w = w + v (v は小さい正の数) */
void bn_add_small(long *w, long v) {
    long carry = v;
    for (int i = 0; i < 128; i++) {
        if (carry == 0)
            return;
        long cur = w[i] + carry;
        w[i] = cur & 0xFFFFFFFFL;
        carry = cur >> 32;
    }
}

/* dst = src << sh (sh >= 0)。落ちるビットがあれば 0 を
 * 返す。dst と src が同じでもよい (上位の語から書く) */
int bn_shl(long *dst, long *src, int sh) {
    int words = sh / 32;
    int bits = sh % 32;
    if (words >= 128)
        return bn_is_zero(src);
    for (int j = 128 - words; j < 128; j++)
        if (src[j] != 0)
            return 0;
    if (bits != 0 && (src[127 - words] >> (32 - bits)) != 0)
        return 0;
    for (int i = 127; i >= 0; i--) {
        long v = 0;
        int j = i - words;
        if (j >= 0) {
            v = (src[j] << bits) & 0xFFFFFFFFL;
            if (bits != 0 && j >= 1)
                v = v | (src[j - 1] >> (32 - bits));
        }
        dst[i] = v;
    }
    return 1;
}

void bn_copy(long *dst, long *src) {
    for (int i = 0; i < 128; i++)
        dst[i] = src[i];
}

/* a と b の大小: 大きければ 1、小さければ -1、等しければ 0 */
int bn_cmp(long *a, long *b) {
    for (int i = 127; i >= 0; i--) {
        if (a[i] != b[i])
            return a[i] > b[i] ? 1 : -1;
    }
    return 0;
}

/* a = a - b (a >= b の前提) */
void bn_sub(long *a, long *b) {
    long borrow = 0;
    for (int i = 0; i < 128; i++) {
        long cur = a[i] - b[i] - borrow;
        if (cur < 0) {
            cur = cur + (1L << 32);  /* 2^32 */
            borrow = 1;
        } else
            borrow = 0;
        a[i] = cur;
    }
}

int fp_feed(int d) {
    if (d == 0) {
        fp_pend++;
        return 1;
    }
    while (fp_pend > 0) {
        if (!bn_mul_small(fp_bn_a, 10))
            return 0;
        fp_pend--;
        fp_folded++;
    }
    if (!bn_mul_small(fp_bn_a, 10))
        return 0;
    bn_add_small(fp_bn_a, d);
    fp_folded++;
    return 1;
}

/* 10進リテラル (s の先頭 len 文字) を IEEE 754 ビットパターン
 * (is_f32=0: double 64bit、is_f32=1: float 32bit) へ直接丸め
 * (最近接偶数、二重丸めなし) で変換する。成功したら 1、失敗は 0 */
static int fp_parse_bits_prec(char *s, int len, int is_f32, long *out) {
    int mbits = is_f32 ? 23 : 52;
    int ebias = is_f32 ? 127 : 1023;
    int emin = is_f32 ? -126 : -1022;
    int emax = is_f32 ? 127 : 1023;
    long dec_max = is_f32 ? 39L : 309L;
    long dec_min = is_f32 ? -46L : -324L;
    long inf_bits = is_f32 ? (255L << 23) : (2047L << 52);
    int i = 0;
    int started = 0;  /* 有意な数字が始まったか */
    long k = 0;       /* 値 = M × 10^k の k */
    bn_clear(fp_bn_a);
    fp_pend = 0;
    fp_folded = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        int d = s[i] - '0';
        if (d != 0 || started) {
            started = 1;
            if (!fp_feed(d)) {
                errmsg = "浮動小数点リテラルが長すぎます";
                return 0;
            }
        }
        i++;
    }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            int d = s[i] - '0';
            k--;
            if (d != 0 || started) {
                started = 1;
                if (!fp_feed(d)) {
                    errmsg = "浮動小数点リテラルが長すぎます";
                    return 0;
                }
            }
            i++;
        }
    }
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        int neg = 0;
        if (i < len && (s[i] == '+' || s[i] == '-')) {
            neg = s[i] == '-';
            i++;
        }
        long e = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            e = e * 10 + (s[i] - '0');
            if (e > 100000)
                e = 100000;  /* 飽和 (範囲外は下で Inf / 0) */
            i++;
        }
        if (neg)
            k = k - e;
        else
            k = k + e;
    }
    if (!started) {
        *out = 0;  /* 全部 0 のリテラルは +0.0 */
        return 1;
    }
    {
        long dec_exp = (long)(fp_folded + fp_pend - 1) + k;
        if (dec_exp > dec_max) {
            *out = inf_bits;
            return 1;
        }
        if (dec_exp < dec_min) {
            *out = 0;
            return 1;
        }
    }
    while (fp_pend > 0) {
        if (!bn_mul_small(fp_bn_a, 10)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
        fp_pend--;
        fp_folded++;
    }
    bn_clear(fp_bn_b);
    fp_bn_b[0] = 1;
    if (k >= 0) {
        for (long j = 0; j < k; j++)
            if (!bn_mul_small(fp_bn_a, 10)) {
                errmsg = "浮動小数点リテラルが長すぎます";
                return 0;
            }
    } else {
        for (long j = 0; j < -k; j++)
            if (!bn_mul_small(fp_bn_b, 10)) {
                errmsg = "浮動小数点リテラルが長すぎます";
                return 0;
            }
    }
    int e = bn_bitlen(fp_bn_a) - bn_bitlen(fp_bn_b);
    if (e >= 0) {
        if (!bn_shl(fp_bn_c, fp_bn_b, e)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
        if (bn_cmp(fp_bn_a, fp_bn_c) < 0)
            e--;
    } else {
        if (!bn_shl(fp_bn_c, fp_bn_a, -e)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
        if (bn_cmp(fp_bn_c, fp_bn_b) < 0)
            e--;
    }
    int et = e < emin ? emin : e;
    if (et >= 0) {
        if (!bn_shl(fp_bn_c, fp_bn_b, et)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
    } else {
        if (!bn_shl(fp_bn_a, fp_bn_a, -et)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
        bn_copy(fp_bn_c, fp_bn_b);
    }
    long mant = 0;
    if (bn_cmp(fp_bn_a, fp_bn_c) >= 0) {
        mant = 1;
        bn_sub(fp_bn_a, fp_bn_c);
    }
    for (int j = 0; j < mbits; j++) {
        if (!bn_shl(fp_bn_a, fp_bn_a, 1)) {
            errmsg = "浮動小数点リテラルが長すぎます";
            return 0;
        }
        mant = mant << 1;
        if (bn_cmp(fp_bn_a, fp_bn_c) >= 0) {
            mant = mant + 1;
            bn_sub(fp_bn_a, fp_bn_c);
        }
    }
    if (!bn_shl(fp_bn_a, fp_bn_a, 1)) {
        errmsg = "浮動小数点リテラルが長すぎます";
        return 0;
    }
    int guard = 0;
    if (bn_cmp(fp_bn_a, fp_bn_c) >= 0) {
        guard = 1;
        bn_sub(fp_bn_a, fp_bn_c);
    }
    long top_bit = 1L << mbits;
    long carry_bit = 1L << (mbits + 1);
    if (guard && (!bn_is_zero(fp_bn_a) || (mant & 1) != 0)) {
        mant++;
        if (mant == carry_bit) {
            mant = mant >> 1;
            et++;
        }
    }
    if (et > emax) {
        *out = inf_bits;
        return 1;
    }
    if (mant >= top_bit) {
        *out = ((long)(et + ebias) << mbits) | (mant - top_bit);
        return 1;
    }
    *out = mant;
    return 1;
}

int fp_parse_bits(char *s, int len, long *out) {
    return fp_parse_bits_prec(s, len, 0, out);
}

int fp_parse_bits_f32(char *s, int len, long *out) {
    return fp_parse_bits_prec(s, len, 1, out);
}

/* 整数 (long) の値を double のビットパターンにする */
long fp_bits_from_long(long v) {
    if (v == 0)
        return 0;
    unsigned long u;
    long sign = 0;
    if (v < 0) {
        sign = 1;
        u = (unsigned long)(-(v + 1)) + 1;
    } else
        u = (unsigned long)v;
    if ((u & (1UL << 63)) != 0) {
        return (long)((unsigned long)sign << 63) | (1086L << 52);
    }
    int e = 62;
    while (e > 0 && (u & (1UL << e)) == 0)
        e--;
    unsigned long s;
    if (e <= 52) {
        s = u << (52 - e);
    } else {
        int sh = e - 52;
        s = u >> sh;
        unsigned long rem = u & ((1UL << sh) - 1);
        unsigned long half = 1UL << (sh - 1);
        if (rem > half || (rem == half && (s & 1) != 0)) {
            s = s + 1;
            if (s == (1UL << 53)) {
                s = s >> 1;
                e++;
            }
        }
    }
    return (long)((unsigned long)sign << 63) |
           ((long)(e + 1023) << 52) |
           (long)(s - (1UL << 52));
}

/* 整数 (long) の値を float (binary32) のビットパターンにする */
long fp_f32_bits_from_long(long v) {
    if (v == 0)
        return 0;
    unsigned long u;
    unsigned long sign = 0;
    if (v < 0) {
        sign = 1;
        u = (unsigned long)(-(v + 1)) + 1;
    } else
        u = (unsigned long)v;
    if ((u & (1UL << 63)) != 0)
        return (long)((sign << 31) | ((63UL + 127UL) << 23));
    int e = 62;
    while (e > 0 && (u & (1UL << e)) == 0)
        e--;
    unsigned long s;
    if (e <= 23) {
        s = u << (23 - e);
    } else {
        int sh = e - 23;
        s = u >> sh;
        unsigned long rem = u & ((1UL << sh) - 1);
        unsigned long half = 1UL << (sh - 1);
        if (rem > half || (rem == half && (s & 1) != 0)) {
            s = s + 1;
            if (s == (1UL << 24)) {
                s = s >> 1;
                e++;
            }
        }
    }
    return (long)((sign << 31) |
                  ((unsigned long)(e + 127) << 23) |
                  (s - (1UL << 23)));
}

/* IEEE 754 binary64 ビット → binary32 ビット (最近接偶数丸め) */
long fp_f32_bits_from_f64_bits(long d) {
    unsigned long ud = (unsigned long)d;
    unsigned long sign = (ud >> 63) & 1UL;
    int exp = (int)((ud >> 52) & 0x7FFUL);
    unsigned long frac = ud & ((1UL << 52) - 1UL);
    if (exp == 0x7FF) {
        if (frac == 0)
            return (long)((sign << 31) | (255UL << 23));
        return (long)((sign << 31) | (255UL << 23) |
                      (1UL << 22) | (frac >> 29));
    }
    if (exp == 0)
        return (long)(sign << 31);
    int e = exp - 1023;
    unsigned long m = (1UL << 52) | frac;
    if (e > 127)
        return (long)((sign << 31) | (255UL << 23));
    if (e >= -126) {
        unsigned long q = m >> 29;
        unsigned long rem = m & ((1UL << 29) - 1UL);
        unsigned long half = 1UL << 28;
        if (rem > half || (rem == half && (q & 1UL) != 0)) {
            q = q + 1;
            if (q == (1UL << 24)) {
                q = q >> 1;
                e++;
            }
        }
        if (e > 127)
            return (long)((sign << 31) | (255UL << 23));
        return (long)((sign << 31) |
                      ((unsigned long)(e + 127) << 23) |
                      (q - (1UL << 23)));
    }
    int sh = 29 + (-126 - e);
    if (sh > 53)
        return (long)(sign << 31);
    unsigned long q = m >> sh;
    unsigned long rem = m & ((1UL << sh) - 1UL);
    unsigned long half = 1UL << (sh - 1);
    if (rem > half || (rem == half && (q & 1UL) != 0))
        q = q + 1;
    if (q >= (1UL << 23))
        return (long)((sign << 31) | (1UL << 23));
    return (long)((sign << 31) | q);
}

/* IEEE 754 binary32 ビット → binary64 ビット (正確変換) */
long fp_f64_bits_from_f32_bits(long f) {
    unsigned long uf = (unsigned long)f & 0xFFFFFFFFUL;
    unsigned long sign = (uf >> 31) & 1UL;
    int exp = (int)((uf >> 23) & 0xFFUL);
    unsigned long frac = uf & 0x7FFFFFUL;
    if (exp == 0xFF) {
        if (frac == 0)
            return (long)((sign << 63) | (2047UL << 52));
        return (long)((sign << 63) | (2047UL << 52) |
                      (1UL << 51) | (frac << 29));
    }
    if (exp == 0) {
        if (frac == 0)
            return (long)(sign << 63);
        int e = -126;
        while ((frac & (1UL << 23)) == 0) {
            frac = frac << 1;
            e--;
        }
        return (long)((sign << 63) |
                      ((unsigned long)(e + 1023) << 52) |
                      ((frac - (1UL << 23)) << 29));
    }
    return (long)((sign << 63) |
                  ((unsigned long)(exp - 127 + 1023) << 52) |
                  (frac << 29));
}
