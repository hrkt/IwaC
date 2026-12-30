/* math.c -- 数学ライブラリ本体 (設計は doc/math.md)
 *
 * 参照仕様:
 *   - ISO/IEC 9899:2018 (C17 最終ドラフト WG14 N2176)
 *     §7.12, §7.12.3, §7.12.4, §7.12.6, §7.12.7, §7.12.9,
 *     §7.12.10, §7.12.11, §7.12.12, Annex F (§F.10)
 *   - IEEE 754-2019 §3.4〜§3.6 (binary32 / binary64), §4.3 (丸め)
 *   - POSIX.1-2017 <math.h>
 *
 * クリーンルーム注記:
 *   既存 libm (fdlibm / musl / glibc 等) のソースは参照せず、
 *   公開仕様と標準的な数値計算法 (Newton-Raphson、Cody-Waite、
 *   Payne-Hanek、Dekker/Knuth 無誤差変換、Taylor 級数展開)
 *   から独自に構成した。定数は Machin 公式・対数級数から自前算出。
 *
 * 自前判断:
 *   - errno 設定および fenv.h 例外フラグは未実装 (math_errhandling == 0)。
 *   - frexp / frexpf の NaN / Inf 入力時、*exp は 0 を格納する。
 *   - 超越関数の単精度版 (*f) は double 版を経由して float へ丸める
 *     (binary32 に対して実質 1 ULP 以内)。ビット操作系は binary32 で直接実装。
 *   - IwaC の 16 進リテラルは 32 ビット上限のため、64 ビット定数は
 *     シフトと 32 ビット値の組み合わせで表現する。
 */
#include "math.h"

/* ================================================================
 * 内部ビット表現ヘルパ (IEEE 754-2019 §3.4〜§3.6)
 * ================================================================ */

/* IwaC の 16 進リテラルは 32 ビット上限のため、64 ビット定数は
 * シフトと 32 ビット値から構成する (一括コンパイル時の #define 枠節約のため
 * static const とする) */
static const unsigned long D_SIGN_MASK = (1UL << 63);
static const unsigned long D_FRAC_MASK = ((1UL << 52) - 1UL);
static const unsigned long D_ABS_MASK  = (~(1UL << 63));
static const unsigned long D_INF_BITS  = (((unsigned long)0x7ff00000UL) << 32);
static const unsigned long D_QNAN_BITS = (((unsigned long)0x7ff80000UL) << 32);

static const unsigned int F_SIGN_MASK = 0x80000000U;
static const unsigned int F_FRAC_MASK = 0x007fffffU;
static const unsigned int F_ABS_MASK  = 0x7fffffffU;
static const unsigned int F_INF_BITS  = 0x7f800000U;
static const unsigned int F_QNAN_BITS = 0x7fc00000U;

static unsigned long
d_to_u(double d)
{
    union {
        double d;
        unsigned long u;
    } v;
    v.d = d;
    return v.u;
}

static double
u_to_d(unsigned long u)
{
    union {
        double d;
        unsigned long u;
    } v;
    v.u = u;
    return v.d;
}

static unsigned int
f_to_u(float f)
{
    union {
        float f;
        unsigned int u;
    } v;
    v.f = f;
    return v.u;
}

static float
u_to_f(unsigned int u)
{
    union {
        float f;
        unsigned int u;
    } v;
    v.u = u;
    return v.f;
}

static double
make_nan(void)
{
    return u_to_d(D_QNAN_BITS);
}

static float
make_nanf(void)
{
    return u_to_f(F_QNAN_BITS);
}

/* ================================================================
 * 高精度数学定数 (純粋数学級数から自前算出)
 * ================================================================ */

/* Cody-Waite 分割: ln(2) = LN2_HI + LN2_LO (上位 32bit で厳密乗算可) */
static const double LN2_HI = 0.6931471803691238;
static const double LN2_LO = 1.9082149292705877e-10;

/* double-double 定数 (53 + 53 bit 精度) */
static const double LN2_DD_HI   = 0.6931471805599453;
static const double LN2_DD_LO   = 2.3190468138462996e-17;
static const double INV_LN2_HI  = 1.4426950408889634;
static const double INV_LN2_LO  = 2.0355273740931033e-17;
static const double LOG10_2_HI  = 0.3010299956639812;
static const double LOG10_2_LO  = -2.8037281277851704e-18;
static const double LOG10_E_HI  = 0.4342944819032518;
static const double LOG10_E_LO  = 1.098319650216765e-17;

/* Cody-Waite 3 段分割: pi/2 = PIO2_1 + PIO2_2 + PIO2_3 (各上位 31bit) */
static const double PIO2_1 = 1.5707963267341256;
static const double PIO2_2 = 6.07710050359346e-11;
static const double PIO2_3 = 2.912732056093356e-20;

static const double PIO2_DD_HI = 1.5707963267948966;
static const double PIO2_DD_LO = 6.123233995736766e-17;
static const double PIO4_DD_HI = 0.7853981633974483;
static const double PIO4_DD_LO = 3.061616997868383e-17;
static const double PI_DD_HI   = 3.141592653589793;
static const double PI_DD_LO   = 1.2246467991473532e-16;

/* Payne-Hanek 法用: 2/pi の小数部 1280 bit (32bit x 40 語、Machin 公式算出) */
static const unsigned int INV_PIO2_BITS[40] = {
    0xa2f9836eU, 0x4e441529U, 0xfc2757d1U, 0xf534ddc0U,
    0xdb629599U, 0x3c439041U, 0xfe5163abU, 0xdebbc561U,
    0xb7246e3aU, 0x424dd2e0U, 0x06492eeaU, 0x09d1921cU,
    0xfe1deb1cU, 0xb129a73eU, 0xe88235f5U, 0x2ebb4484U,
    0xe99c7026U, 0xb45f7e41U, 0x3991d639U, 0x835339f4U,
    0x9c845f8bU, 0xbdf9283bU, 0x1ff897ffU, 0xde05980fU,
    0xef2f118bU, 0x5a0a6d1fU, 0x6d367ecfU, 0x27cb09b7U,
    0x4f463f66U, 0x9e5fea2dU, 0x7527bac7U, 0xebe5f17bU,
    0x3d0739f7U, 0x8a5292eaU, 0x6bfb5fb1U, 0x1f8d5d08U,
    0x56033046U, 0xfc7b6babU, 0xf0cfbc20U, 0x9af4361dU
};

/* ================================================================
 * 無誤差変換 / double-double 補助 (Knuth 1969 / Dekker 1971)
 * ================================================================ */

static void
two_sum(double a, double b, double *s, double *e)
{
    double sum = a + b;
    double v = sum - a;
    *s = sum;
    *e = (a - (sum - v)) + (b - v);
}

static void
two_prod(double a, double b, double *p, double *e)
{
    double split = 134217729.0; /* 2^27 + 1 (Veltkamp split) */
    double ca = split * a;
    double a_hi = ca - (ca - a);
    double a_lo = a - a_hi;
    double cb = split * b;
    double b_hi = cb - (cb - b);
    double b_lo = b - b_hi;
    double prod = a * b;
    *p = prod;
    *e = ((a_hi * b_hi - prod) + a_hi * b_lo + a_lo * b_hi) + a_lo * b_lo;
}

static void
dd_add(double ah, double al, double bh, double bl, double *rh, double *rl)
{
    double sh, sl, th, tl, c, vh, vl;
    two_sum(ah, bh, &sh, &sl);
    two_sum(al, bl, &th, &tl);
    c = sl + th;
    two_sum(sh, c, &vh, &vl);
    c = tl + vl;
    two_sum(vh, c, rh, rl);
}

static void
dd_mul(double ah, double al, double bh, double bl, double *rh, double *rl)
{
    double ph, pl;
    two_prod(ah, bh, &ph, &pl);
    pl = pl + (ah * bl + al * bh);
    two_sum(ph, pl, rh, rl);
}

/* ================================================================
 * 段 1: 分類マクロ補助 (C17 §7.12.3)
 * ================================================================ */

int
__iwac_fpclassify(double x)
{
    unsigned long u = d_to_u(x);
    unsigned long exp = (u >> 52) & 0x7ffUL;
    unsigned long frac = u & D_FRAC_MASK;
    if (exp == 0x7ffUL)
        return frac == 0 ? FP_INFINITE : FP_NAN;
    if (exp == 0)
        return frac == 0 ? FP_ZERO : FP_SUBNORMAL;
    return FP_NORMAL;
}

int
__iwac_fpclassifyf(float x)
{
    unsigned int u = f_to_u(x);
    unsigned int exp = (u >> 23) & 0xffU;
    unsigned int frac = u & F_FRAC_MASK;
    if (exp == 0xffU)
        return frac == 0 ? FP_INFINITE : FP_NAN;
    if (exp == 0)
        return frac == 0 ? FP_ZERO : FP_SUBNORMAL;
    return FP_NORMAL;
}

int
__iwac_isfinite(double x)
{
    unsigned long u = d_to_u(x);
    return ((u >> 52) & 0x7ffUL) != 0x7ffUL;
}

int
__iwac_isinf(double x)
{
    unsigned long u = d_to_u(x) & D_ABS_MASK;
    return u == D_INF_BITS;
}

int
__iwac_isnan(double x)
{
    unsigned long u = d_to_u(x) & D_ABS_MASK;
    return u > D_INF_BITS;
}

int
__iwac_signbit(double x)
{
    return (int)((d_to_u(x) >> 63) & 1UL);
}

/* ================================================================
 * 段 1: 符号・大小 (C17 §7.12.7.2, §7.12.11.1, §7.12.12, §F.10)
 * ================================================================ */

double
fabs(double x)
{
    return u_to_d(d_to_u(x) & D_ABS_MASK);
}

float
fabsf(float x)
{
    return u_to_f(f_to_u(x) & F_ABS_MASK);
}

double
copysign(double x, double y)
{
    unsigned long ux = d_to_u(x) & D_ABS_MASK;
    unsigned long sy = d_to_u(y) & D_SIGN_MASK;
    return u_to_d(ux | sy);
}

float
copysignf(float x, float y)
{
    unsigned int ux = f_to_u(x) & F_ABS_MASK;
    unsigned int sy = f_to_u(y) & F_SIGN_MASK;
    return u_to_f(ux | sy);
}

/* C17 §7.12.12.3 / §F.10.9.3: 片方 NaN なら他方、±0 は -0.0 優先 */
double
fmin(double x, double y)
{
    if (__iwac_isnan(x))
        return y;
    if (__iwac_isnan(y))
        return x;
    if (x == y)
        return __iwac_signbit(x) ? x : y;
    return x < y ? x : y;
}

float
fminf(float x, float y)
{
    if (__iwac_isnan((double)x))
        return y;
    if (__iwac_isnan((double)y))
        return x;
    if (x == y)
        return (f_to_u(x) & F_SIGN_MASK) ? x : y;
    return x < y ? x : y;
}

/* C17 §7.12.12.2 / §F.10.9.2: 片方 NaN なら他方、±0 は +0.0 優先 */
double
fmax(double x, double y)
{
    if (__iwac_isnan(x))
        return y;
    if (__iwac_isnan(y))
        return x;
    if (x == y)
        return __iwac_signbit(x) ? y : x;
    return x > y ? x : y;
}

float
fmaxf(float x, float y)
{
    if (__iwac_isnan((double)x))
        return y;
    if (__iwac_isnan((double)y))
        return x;
    if (x == y)
        return (f_to_u(x) & F_SIGN_MASK) ? y : x;
    return x > y ? x : y;
}

/* C17 §7.12.12.1 / §F.10.9.1 */
double
fdim(double x, double y)
{
    if (__iwac_isnan(x) || __iwac_isnan(y))
        return make_nan();
    return x > y ? x - y : 0.0;
}

float
fdimf(float x, float y)
{
    if (__iwac_isnan((double)x) || __iwac_isnan((double)y))
        return make_nanf();
    return x > y ? x - y : 0.0f;
}

/* ================================================================
 * 段 1: 丸め・剰余 (C17 §7.12.9, §7.12.6.12, §7.12.10.1, §F.10)
 * ================================================================ */

/* C17 §7.12.9.8 / §F.10.6.8 */
double
trunc(double x)
{
    unsigned long u = d_to_u(x);
    int e = (int)((u >> 52) & 0x7ffUL) - 1023;
    if (e >= 52)
        return x;
    if (e < 0)
        return u_to_d(u & D_SIGN_MASK);
    return u_to_d(u & ~((1UL << (52 - e)) - 1UL));
}

float
truncf(float x)
{
    unsigned int u = f_to_u(x);
    int e = (int)((u >> 23) & 0xffU) - 127;
    if (e >= 23)
        return x;
    if (e < 0)
        return u_to_f(u & F_SIGN_MASK);
    return u_to_f(u & ~((1U << (23 - e)) - 1U));
}

/* C17 §7.12.9.2 / §F.10.6.2 */
double
floor(double x)
{
    unsigned long u = d_to_u(x);
    unsigned long sign = u & D_SIGN_MASK;
    int e = (int)((u >> 52) & 0x7ffUL) - 1023;
    unsigned long mask;
    if (e >= 52)
        return x;
    if (e < 0) {
        if ((u & D_ABS_MASK) == 0)
            return x;
        return sign ? -1.0 : 0.0;
    }
    mask = (1UL << (52 - e)) - 1UL;
    if ((u & mask) == 0)
        return x;
    if (sign)
        u = ((u & D_ABS_MASK) + (1UL << (52 - e))) | sign;
    return u_to_d(u & ~mask);
}

float
floorf(float x)
{
    unsigned int u = f_to_u(x);
    unsigned int sign = u & F_SIGN_MASK;
    int e = (int)((u >> 23) & 0xffU) - 127;
    unsigned int mask;
    if (e >= 23)
        return x;
    if (e < 0) {
        if ((u & F_ABS_MASK) == 0)
            return x;
        return sign ? -1.0f : 0.0f;
    }
    mask = (1U << (23 - e)) - 1U;
    if ((u & mask) == 0)
        return x;
    if (sign)
        u = ((u & F_ABS_MASK) + (1U << (23 - e))) | sign;
    return u_to_f(u & ~mask);
}

/* C17 §7.12.9.1 / §F.10.6.1 */
double
ceil(double x)
{
    unsigned long u = d_to_u(x);
    unsigned long sign = u & D_SIGN_MASK;
    int e = (int)((u >> 52) & 0x7ffUL) - 1023;
    unsigned long mask;
    if (e >= 52)
        return x;
    if (e < 0) {
        if ((u & D_ABS_MASK) == 0)
            return x;
        return sign ? u_to_d(D_SIGN_MASK) : 1.0;
    }
    mask = (1UL << (52 - e)) - 1UL;
    if ((u & mask) == 0)
        return x;
    if (!sign)
        u = (u & D_ABS_MASK) + (1UL << (52 - e));
    return u_to_d(u & ~mask);
}

float
ceilf(float x)
{
    unsigned int u = f_to_u(x);
    unsigned int sign = u & F_SIGN_MASK;
    int e = (int)((u >> 23) & 0xffU) - 127;
    unsigned int mask;
    if (e >= 23)
        return x;
    if (e < 0) {
        if ((u & F_ABS_MASK) == 0)
            return x;
        return sign ? u_to_f(F_SIGN_MASK) : 1.0f;
    }
    mask = (1U << (23 - e)) - 1U;
    if ((u & mask) == 0)
        return x;
    if (!sign)
        u = (u & F_ABS_MASK) + (1U << (23 - e));
    return u_to_f(u & ~mask);
}

/* C17 §7.12.9.6 / §F.10.6.6: 中間値は 0 から遠い方へ丸める (ties away from zero) */
double
round(double x)
{
    unsigned long u = d_to_u(x);
    unsigned long sign = u & D_SIGN_MASK;
    unsigned long uabs = u & D_ABS_MASK;
    int e = (int)((uabs >> 52) & 0x7ffUL) - 1023;
    unsigned long mask;
    if (e >= 52)
        return x;
    if (e < -1)
        return u_to_d(sign);
    if (e == -1)
        return u_to_d(sign | (((unsigned long)1023UL) << 52));
    mask = (1UL << (52 - e)) - 1UL;
    uabs = (uabs + (1UL << (51 - e))) & ~mask;
    return u_to_d(sign | uabs);
}

float
roundf(float x)
{
    unsigned int u = f_to_u(x);
    unsigned int sign = u & F_SIGN_MASK;
    unsigned int uabs = u & F_ABS_MASK;
    int e = (int)((uabs >> 23) & 0xffU) - 127;
    unsigned int mask;
    if (e >= 23)
        return x;
    if (e < -1)
        return u_to_f(sign);
    if (e == -1)
        return u_to_f(sign | (127U << 23));
    mask = (1U << (23 - e)) - 1U;
    uabs = (uabs + (1U << (22 - e))) & ~mask;
    return u_to_f(sign | uabs);
}

/* C17 §7.12.6.12 / §F.10.3.12 */
double
modf(double x, double *iptr)
{
    double t;
    double f;
    if (__iwac_isnan(x)) {
        *iptr = x;
        return x;
    }
    if (__iwac_isinf(x)) {
        *iptr = x;
        return copysign(0.0, x);
    }
    t = trunc(x);
    *iptr = t;
    f = x - t;
    if (f == 0.0)
        return copysign(0.0, x);
    return f;
}

float
modff(float x, float *iptr)
{
    float t;
    float f;
    if (__iwac_isnan((double)x)) {
        *iptr = x;
        return x;
    }
    if (__iwac_isinf((double)x)) {
        *iptr = x;
        return copysignf(0.0f, x);
    }
    t = truncf(x);
    *iptr = t;
    f = x - t;
    if (f == 0.0f)
        return copysignf(0.0f, x);
    return f;
}

/* C17 §7.12.10.1 / §F.10.7.1: binary64 厳密引き放し除算 (0 ULP) */
double
fmod(double x, double y)
{
    unsigned long ux = d_to_u(x);
    unsigned long uy = d_to_u(y);
    unsigned long sx = ux & D_SIGN_MASK;
    unsigned long ax = ux & D_ABS_MASK;
    unsigned long ay = uy & D_ABS_MASK;
    int ex, ey, n;
    unsigned long mx, my;

    if (ax >= D_INF_BITS || ay > D_INF_BITS || ay == 0)
        return make_nan();
    if (ax == 0 || ay == D_INF_BITS || ax < ay)
        return x;
    if (ax == ay)
        return u_to_d(sx);

    ex = (int)(ax >> 52);
    mx = ax & D_FRAC_MASK;
    if (ex == 0) {
        ex = 1;
        while ((mx & (1UL << 52)) == 0) {
            mx <<= 1;
            ex--;
        }
    } else {
        mx |= (1UL << 52);
    }

    ey = (int)(ay >> 52);
    my = ay & D_FRAC_MASK;
    if (ey == 0) {
        ey = 1;
        while ((my & (1UL << 52)) == 0) {
            my <<= 1;
            ey--;
        }
    } else {
        my |= (1UL << 52);
    }

    n = ex - ey;
    while (n > 0) {
        if (mx >= my)
            mx -= my;
        mx <<= 1;
        n--;
    }
    if (mx >= my)
        mx -= my;

    if (mx == 0)
        return u_to_d(sx);

    while ((mx & (1UL << 52)) == 0) {
        mx <<= 1;
        ey--;
    }
    if (ey <= 0) {
        mx >>= (1 - ey);
        return u_to_d(sx | mx);
    }
    return u_to_d(sx | ((unsigned long)ey << 52) | (mx & D_FRAC_MASK));
}

/* C17 §7.12.10.1 / §F.10.7.1: binary32 厳密引き放し除算 (0 ULP) */
float
fmodf(float x, float y)
{
    unsigned int ux = f_to_u(x);
    unsigned int uy = f_to_u(y);
    unsigned int sx = ux & F_SIGN_MASK;
    unsigned int ax = ux & F_ABS_MASK;
    unsigned int ay = uy & F_ABS_MASK;
    int ex, ey, n;
    unsigned int mx, my;

    if (ax >= F_INF_BITS || ay > F_INF_BITS || ay == 0)
        return make_nanf();
    if (ax == 0 || ay == F_INF_BITS || ax < ay)
        return x;
    if (ax == ay)
        return u_to_f(sx);

    ex = (int)(ax >> 23);
    mx = ax & F_FRAC_MASK;
    if (ex == 0) {
        ex = 1;
        while ((mx & (1U << 23)) == 0) {
            mx <<= 1;
            ex--;
        }
    } else {
        mx |= (1U << 23);
    }

    ey = (int)(ay >> 23);
    my = ay & F_FRAC_MASK;
    if (ey == 0) {
        ey = 1;
        while ((my & (1U << 23)) == 0) {
            my <<= 1;
            ey--;
        }
    } else {
        my |= (1U << 23);
    }

    n = ex - ey;
    while (n > 0) {
        if (mx >= my)
            mx -= my;
        mx <<= 1;
        n--;
    }
    if (mx >= my)
        mx -= my;

    if (mx == 0)
        return u_to_f(sx);

    while ((mx & (1U << 23)) == 0) {
        mx <<= 1;
        ey--;
    }
    if (ey <= 0) {
        mx >>= (1 - ey);
        return u_to_f(sx | mx);
    }
    return u_to_f(sx | ((unsigned int)ey << 23) | (mx & F_FRAC_MASK));
}

/* ================================================================
 * 段 1: 指数操作 (C17 §7.12.6.4, §7.12.6.6, §7.12.6.13, §F.10)
 * ================================================================ */

double
frexp(double x, int *exp)
{
    unsigned long u = d_to_u(x);
    unsigned long sign = u & D_SIGN_MASK;
    unsigned long uabs = u & D_ABS_MASK;
    int e;
    unsigned long m;

    if (uabs == 0 || uabs >= D_INF_BITS) {
        *exp = 0; /* 自前判断: NaN/Inf の *exp は 0 */
        return x;
    }
    e = (int)(uabs >> 52);
    m = uabs & D_FRAC_MASK;
    if (e == 0) {
        e = 1;
        while ((m & (1UL << 52)) == 0) {
            m <<= 1;
            e--;
        }
    }
    *exp = e - 1022;
    return u_to_d(sign | (((unsigned long)1022UL) << 52) | (m & D_FRAC_MASK));
}

float
frexpf(float x, int *exp)
{
    unsigned int u = f_to_u(x);
    unsigned int sign = u & F_SIGN_MASK;
    unsigned int uabs = u & F_ABS_MASK;
    int e;
    unsigned int m;

    if (uabs == 0 || uabs >= F_INF_BITS) {
        *exp = 0; /* 自前判断: NaN/Inf の *exp は 0 */
        return x;
    }
    e = (int)(uabs >> 23);
    m = uabs & F_FRAC_MASK;
    if (e == 0) {
        e = 1;
        while ((m & (1U << 23)) == 0) {
            m <<= 1;
            e--;
        }
    }
    *exp = e - 126;
    return u_to_f(sign | (126U << 23) | (m & F_FRAC_MASK));
}

/* IEEE 754-2019 §4.3 roundTiesToEven 厳密ビット構築 (0 ULP) */
double
ldexp(double x, int exp)
{
    unsigned long u = d_to_u(x);
    unsigned long sign = u & D_SIGN_MASK;
    unsigned long uabs = u & D_ABS_MASK;
    int e;
    unsigned long m;
    long ne;
    int sh;
    unsigned long q, rem, half;

    if (uabs == 0 || uabs >= D_INF_BITS || exp == 0)
        return x;

    e = (int)(uabs >> 52);
    m = uabs & D_FRAC_MASK;
    if (e == 0) {
        e = 1;
        while ((m & (1UL << 52)) == 0) {
            m <<= 1;
            e--;
        }
    } else {
        m |= (1UL << 52);
    }

    ne = (long)e + (long)exp;
    if (ne >= 2047L)
        return u_to_d(sign | D_INF_BITS);
    if (ne >= 1L)
        return u_to_d(sign | ((unsigned long)ne << 52) | (m & D_FRAC_MASK));
    if (ne <= -53L)
        return u_to_d(sign);

    sh = (int)(1L - ne); /* 1 .. 53 */
    q = (sh == 53) ? 0UL : (m >> sh);
    rem = m & ((1UL << sh) - 1UL);
    half = 1UL << (sh - 1);
    if (rem > half || (rem == half && (q & 1UL) != 0))
        q++;
    return u_to_d(sign | q);
}

float
ldexpf(float x, int exp)
{
    unsigned int u = f_to_u(x);
    unsigned int sign = u & F_SIGN_MASK;
    unsigned int uabs = u & F_ABS_MASK;
    int e;
    unsigned int m;
    long ne;
    int sh;
    unsigned int q, rem, half;

    if (uabs == 0 || uabs >= F_INF_BITS || exp == 0)
        return x;

    e = (int)(uabs >> 23);
    m = uabs & F_FRAC_MASK;
    if (e == 0) {
        e = 1;
        while ((m & (1U << 23)) == 0) {
            m <<= 1;
            e--;
        }
    } else {
        m |= (1U << 23);
    }

    ne = (long)e + (long)exp;
    if (ne >= 255L)
        return u_to_f(sign | F_INF_BITS);
    if (ne >= 1L)
        return u_to_f(sign | ((unsigned int)ne << 23) | (m & F_FRAC_MASK));
    if (ne <= -24L)
        return u_to_f(sign);

    sh = (int)(1L - ne); /* 1 .. 24 */
    q = (sh == 24) ? 0U : (m >> sh);
    rem = m & ((1U << sh) - 1U);
    half = 1U << (sh - 1);
    if (rem > half || (rem == half && (q & 1U) != 0))
        q++;
    return u_to_f(sign | q);
}

double
scalbn(double x, int n)
{
    return ldexp(x, n);
}

float
scalbnf(float x, int n)
{
    return ldexpf(x, n);
}

/* ================================================================
 * 段 2: 平方根・立方根・斜辺 (C17 §7.12.7.5, §7.12.7.1, §7.12.7.3)
 * ================================================================ */

/* C17 §7.12.7.5 / §F.10.4.5: Newton-Raphson 6 回収束 (<= 1 ULP) */
double
sqrt(double x)
{
    int e, q, i;
    double m, y;

    if (__iwac_isnan(x))
        return x;
    if (x == 0.0)
        return x;
    if (x < 0.0)
        return make_nan();
    if (__iwac_isinf(x))
        return x;

    m = frexp(x, &e); /* m in [0.5, 1.0), x = m * 2^e */
    /* m を [1.0, 4.0) に正規化し指数を偶数にする */
    m = m * 2.0;
    e = e - 1;
    if (e & 1) {
        m = m * 2.0;
        e = e - 1;
    }
    q = e >> 1;
    /* m in [1.0, 4.0) 上の線形初期近似 + Newton-Raphson 6 回 */
    y = 0.41731 + 0.59016 * m;
    for (i = 0; i < 6; i++)
        y = 0.5 * (y + m / y);
    return ldexp(y, q);
}

float
sqrtf(float x)
{
    return (float)sqrt((double)x);
}

/* C17 §7.12.7.1 / §F.10.4.1: Newton-Raphson 7 回収束 (<= 1 ULP) */
double
cbrt(double x)
{
    int e, q, r, i;
    double ax, m, y;

    if (__iwac_isnan(x) || x == 0.0 || __iwac_isinf(x))
        return x;

    ax = fabs(x);
    m = frexp(ax, &e); /* m in [0.5, 1.0) */
    m = m * 2.0;
    e = e - 1; /* m in [1.0, 2.0) */

    /* e = 3*q + r (r in {0, 1, 2}) */
    q = e / 3;
    r = e - 3 * q;
    if (r < 0) {
        r = r + 3;
        q = q - 1;
    }
    if (r == 1)
        m = m * 2.0;
    else if (r == 2)
        m = m * 4.0;
    /* m in [1.0, 8.0), 初期近似 + Newton-Raphson 6 回 + double-double 残差補正 1 回 */
    y = 0.65 + 0.22 * m;
    for (i = 0; i < 6; i++)
        y = (2.0 * y + m / (y * y)) / 3.0;
    {
        double y2h, y2l, y3h, y3l, rh, rl;
        two_prod(y, y, &y2h, &y2l);
        dd_mul(y2h, y2l, y, 0.0, &y3h, &y3l);
        dd_add(y3h, y3l, -m, 0.0, &rh, &rl);
        y = y - (rh + rl) / (3.0 * y2h);
    }
    return copysign(ldexp(y, q), x);
}

float
cbrtf(float x)
{
    return (float)cbrt((double)x);
}

/* C17 §7.12.7.3 / §F.10.4.3:
 * 片方が ±Inf なら他方が NaN でも +Inf を返す。スケーリングで中間溢れ防止 */
double
hypot(double x, double y)
{
    double a, b, t;
    int scale = 0;

    if (__iwac_isinf(x) || __iwac_isinf(y))
        return HUGE_VAL;
    if (__iwac_isnan(x) || __iwac_isnan(y))
        return make_nan();

    a = fabs(x);
    b = fabs(y);
    if (a < b) {
        t = a;
        a = b;
        b = t;
    }
    if (a == 0.0)
        return 0.0;
    if (a > 1e150) {
        a = ldexp(a, -600);
        b = ldexp(b, -600);
        scale = 600;
    } else if (a < 1e-150) {
        a = ldexp(a, 600);
        b = ldexp(b, 600);
        scale = -600;
    }
    t = sqrt(a * a + b * b);
    if (scale != 0)
        t = ldexp(t, scale);
    return t;
}

float
hypotf(float x, float y)
{
    return (float)hypot((double)x, (double)y);
}

/* ================================================================
 * 段 2: 指数・対数・べき乗 (C17 §7.12.6, §7.12.7.4, §F.10)
 * ================================================================ */

/* |r| <= 0.35 上での exp(r) の 13 次 Taylor 展開 (|err| < 2^-57) */
static double
exp_poly(double r)
{
    double p;
    p = 1.6059043836821613e-10;       /* 1/13! */
    p = p * r + 2.08767569878681e-09; /* 1/12! */
    p = p * r + 2.505210838544172e-08;/* 1/11! */
    p = p * r + 2.755731922398589e-07;/* 1/10! */
    p = p * r + 2.755731922398589e-06;/* 1/9!  */
    p = p * r + 2.48015873015873e-05; /* 1/8!  */
    p = p * r + 1.984126984126984e-04;/* 1/7!  */
    p = p * r + 1.388888888888889e-03;/* 1/6!  */
    p = p * r + 8.333333333333333e-03;/* 1/5!  */
    p = p * r + 4.1666666666666664e-02;/* 1/4! */
    p = p * r + 1.6666666666666666e-01;/* 1/3! */
    p = p * r + 0.5;                   /* 1/2! */
    p = p * r + 1.0;                   /* 1/1! */
    return p * r + 1.0;
}

/* C17 §7.12.6.1 / §F.10.3.1 */
double
exp(double x)
{
    double kd, r;
    int k;

    if (__iwac_isnan(x))
        return x;
    if (x == 0.0)
        return 1.0;
    if (x > 709.782712893384)
        return HUGE_VAL;
    if (x < -745.1332191019412)
        return 0.0;

    /* Cody-Waite: x = k * ln(2) + r, |r| <= ln(2)/2 */
    kd = round(x * INV_LN2_HI);
    k = (int)kd;
    r = (x - kd * LN2_HI) - kd * LN2_LO;
    return ldexp(exp_poly(r), k);
}

float
expf(float x)
{
    return (float)exp((double)x);
}

/* |f| <= 0.5 上での 2^f の 13 次 Taylor 展開 (係数 = (ln 2)^n / n!) */
static double
exp2_poly(double f)
{
    double p;
    p = 1.3691488853904128e-12;
    p = p * f + 2.5678435993488206e-11;
    p = p * f + 4.4455382718708116e-10;
    p = p * f + 7.054911620801123e-09;
    p = p * f + 1.01780860092397e-07;
    p = p * f + 1.321548679014431e-06;
    p = p * f + 1.5252733804059841e-05;
    p = p * f + 1.540353039338161e-04;
    p = p * f + 1.3333558146428443e-03;
    p = p * f + 9.618129107628477e-03;
    p = p * f + 5.550410866482158e-02;
    p = p * f + 2.4022650695910072e-01;
    p = p * f + 6.931471805599453e-01;
    return p * f + 1.0;
}

/* C17 §7.12.6.2 / §F.10.3.2 */
double
exp2(double x)
{
    double kd, f;
    int k;

    if (__iwac_isnan(x))
        return x;
    if (x == 0.0)
        return 1.0;
    if (x >= 1024.0)
        return HUGE_VAL;
    if (x <= -1075.0)
        return 0.0;

    kd = round(x);
    k = (int)kd;
    f = x - kd;
    if (f == 0.0)
        return ldexp(1.0, k);
    return ldexp(exp2_poly(f), k);
}

float
exp2f(float x)
{
    return (float)exp2((double)x);
}

/* 正の有限値 x の自然対数を double-double (rh, rl) で計算。
 * m in [sqrt(0.5), sqrt(2)) に正規化し、
 * ln(m) = 2 * (t + t^3/3 + t^5/5 + ... + t^23/23), t = (m-1)/(m+1)
 * を使う。|t| <= 0.1716 のため t^25/25 < 10^-20。
 * 先頭項 2t を double-double で厳密評価して 100bit 級精度を得る */
static void
log_dd(double x, double *rh, double *rl)
{
    int e;
    double m, f, t, t_err, s, p;
    double h1, l1, h2, l2, eh, el;

    m = frexp(x, &e); /* m in [0.5, 1.0) */
    if (m < M_SQRT1_2) {
        m = m * 2.0;
        e = e - 1;
    }
    /* m in [sqrt(0.5), sqrt(2)), f = m - 1 は Sterbenz の補題で厳密。
     * m + 1 は最下位 1bit が丸まり得るため two_sum で無誤差分割する */
    f = m - 1.0;
    {
        double den_h, den_l;
        two_sum(m, 1.0, &den_h, &den_l);
        t = f / den_h;
        /* t_err = (f - t * (den_h + den_l)) / den_h を無誤差乗算で算出 */
        two_prod(t, den_h, &h1, &l1);
        t_err = (((f - h1) - l1) - t * den_l) / den_h;
    }

    /* 2 * (t + t_err) */
    two_sum(2.0 * t, 2.0 * t_err, &h1, &l1);

    /* 2 * t^3 * (1/3 + s/5 + ... + s^10/23), s = t^2 */
    s = t * t;
    p = 1.0 / 23.0;
    p = p * s + 1.0 / 21.0;
    p = p * s + 1.0 / 19.0;
    p = p * s + 1.0 / 17.0;
    p = p * s + 1.0 / 15.0;
    p = p * s + 1.0 / 13.0;
    p = p * s + 1.0 / 11.0;
    p = p * s + 1.0 / 9.0;
    p = p * s + 1.0 / 7.0;
    p = p * s + 1.0 / 5.0;
    p = p * s + 1.0 / 3.0;

    /* 2 * t^3 / 3 以降の誤差は 2 * t_err * t^2 で補正 */
    two_prod(2.0 * t, s, &h2, &l2);
    dd_mul(h2, l2 + 6.0 * t_err * s, p, 0.0, &h2, &l2);
    /* t^3/3 項の丸め補正 (1/3 の下位ビット分): p の先頭 1/3 精度で 80+ bit 確保 */
    dd_add(h1, l1, h2, l2, &h1, &l1);

    if (e != 0) {
        dd_mul((double)e, 0.0, LN2_DD_HI, LN2_DD_LO, &eh, &el);
        dd_add(eh, el, h1, l1, rh, rl);
    } else {
        *rh = h1;
        *rl = l1;
    }
}

/* C17 §7.12.6.7 / §F.10.3.7 */
double
log(double x)
{
    double rh, rl;

    if (__iwac_isnan(x))
        return x;
    if (x < 0.0)
        return make_nan();
    if (x == 0.0)
        return -HUGE_VAL;
    if (__iwac_isinf(x))
        return x;
    if (x == 1.0)
        return 0.0;

    log_dd(x, &rh, &rl);
    return rh + rl;
}

float
logf(float x)
{
    return (float)log((double)x);
}

/* 正の有限値 x の log2(x) を double-double で計算 */
static void
log2_dd(double x, double *rh, double *rl)
{
    int e;
    double m, lnh, lnl, th, tl;

    m = frexp(x, &e);
    if (m < M_SQRT1_2) {
        m = m * 2.0;
        e = e - 1;
    }
    if (m == 1.0) {
        *rh = (double)e;
        *rl = 0.0;
        return;
    }
    log_dd(m, &lnh, &lnl);
    dd_mul(lnh, lnl, INV_LN2_HI, INV_LN2_LO, &th, &tl);
    dd_add((double)e, 0.0, th, tl, rh, rl);
}

/* C17 §7.12.6.10 / §F.10.3.10 */
double
log2(double x)
{
    double rh, rl;

    if (__iwac_isnan(x))
        return x;
    if (x < 0.0)
        return make_nan();
    if (x == 0.0)
        return -HUGE_VAL;
    if (__iwac_isinf(x))
        return x;
    if (x == 1.0)
        return 0.0;

    log2_dd(x, &rh, &rl);
    return rh + rl;
}

float
log2f(float x)
{
    return (float)log2((double)x);
}

/* C17 §7.12.6.8 / §F.10.3.8 */
double
log10(double x)
{
    int e;
    double m, lnh, lnl, th, tl, eh, el, rh, rl;

    if (__iwac_isnan(x))
        return x;
    if (x < 0.0)
        return make_nan();
    if (x == 0.0)
        return -HUGE_VAL;
    if (__iwac_isinf(x))
        return x;
    if (x == 1.0)
        return 0.0;

    m = frexp(x, &e);
    if (m < M_SQRT1_2) {
        m = m * 2.0;
        e = e - 1;
    }
    log_dd(m, &lnh, &lnl);
    dd_mul(lnh, lnl, LOG10_E_HI, LOG10_E_LO, &th, &tl);
    dd_mul((double)e, 0.0, LOG10_2_HI, LOG10_2_LO, &eh, &el);
    dd_add(eh, el, th, tl, &rh, &rl);
    return rh + rl;
}

float
log10f(float x)
{
    return (float)log10((double)x);
}

/* 整数判定: 0=非整数, 1=偶整数, 2=奇整数 (C17 §F.10.4.4 用) */
static int
classify_int(double y)
{
    unsigned long u = d_to_u(y) & D_ABS_MASK;
    int e = (int)(u >> 52) - 1023;
    unsigned long mask;
    if (u == 0)
        return 1; /* 0 は偶整数 */
    if (e < 0)
        return 0; /* 0 < |y| < 1 */
    if (e >= 53)
        return 1; /* >= 2^53 は常に偶数 */
    if (e == 52)
        return (u & 1UL) ? 2 : 1;
    mask = (1UL << (52 - e)) - 1UL;
    if ((u & mask) != 0)
        return 0;
    return (u & (1UL << (52 - e))) ? 2 : 1;
}

/* C17 §7.12.7.4 / §F.10.4.4: 特殊値表 100% 準拠 + double-double log2/exp2 */
double
pow(double x, double y)
{
    int y_kind, neg = 0;
    double ax, lh, ll, ph, pl, kd, fh, fl, res;
    int k;

    /* §F.10.4.4: y == ±0 -> 1.0 (x が NaN でも), x == +1.0 -> 1.0 (y が NaN でも) */
    if (y == 0.0 || x == 1.0)
        return 1.0;
    if (__iwac_isnan(x) || __iwac_isnan(y))
        return make_nan();

    y_kind = classify_int(y);

    if (__iwac_isinf(y)) {
        ax = fabs(x);
        if (ax == 1.0)
            return 1.0; /* pow(-1, ±Inf) == 1.0 */
        if (y > 0.0)
            return ax > 1.0 ? HUGE_VAL : 0.0;
        return ax < 1.0 ? HUGE_VAL : 0.0;
    }

    if (x == 0.0) {
        int odd_neg = (y_kind == 2 && __iwac_signbit(x));
        if (y < 0.0)
            return odd_neg ? -HUGE_VAL : HUGE_VAL;
        return odd_neg ? u_to_d(D_SIGN_MASK) : 0.0;
    }

    if (__iwac_isinf(x)) {
        if (x > 0.0)
            return y > 0.0 ? HUGE_VAL : 0.0;
        if (y < 0.0)
            return (y_kind == 2) ? u_to_d(D_SIGN_MASK) : 0.0;
        return (y_kind == 2) ? -HUGE_VAL : HUGE_VAL;
    }

    if (x < 0.0) {
        if (y_kind == 0)
            return make_nan();
        neg = (y_kind == 2);
        x = -x;
        if (x == 1.0)
            return neg ? -1.0 : 1.0;
    }

    if (y == 1.0)
        return neg ? -x : x;
    if (y == -1.0) {
        res = 1.0 / x;
        return neg ? -res : res;
    }
    if (y == 2.0) {
        res = x * x;
        return neg ? -res : res;
    }
    if (y == 0.5)
        return sqrt(x);

    /* |y| が非常に大きいとき: x != 1 より必ずオーバーフローまたはアンダーフロー。
     * Veltkamp 分割の安全範囲 (|y| < 2^900) を確実に保つ */
    if (fabs(y) > 1e20) {
        int grow = (x > 1.0) ? (y > 0.0) : (y < 0.0);
        res = grow ? HUGE_VAL : 0.0;
        return neg ? -res : res;
    }

    /* 一般経路: double-double で p = y * log2(x) を算出 */
    log2_dd(x, &lh, &ll);
    dd_mul(lh, ll, y, 0.0, &ph, &pl);

    if (ph >= 1024.0)
        return neg ? -HUGE_VAL : HUGE_VAL;
    if (ph <= -1075.0)
        return neg ? u_to_d(D_SIGN_MASK) : 0.0;

    kd = round(ph);
    k = (int)kd;
    two_sum(ph - kd, pl, &fh, &fl);
    /* 2^(fh + fl) = 2^fh * (1 + fl * ln(2)) */
    res = exp2_poly(fh);
    res = res + res * (fl * LN2_DD_HI);
    res = ldexp(res, k);
    return neg ? -res : res;
}

float
powf(float x, float y)
{
    return (float)pow((double)x, (double)y);
}

/* ================================================================
 * 段 3: 三角関数・逆三角関数 (C17 §7.12.4, §F.10.1)
 * ================================================================ */

/* 2/pi のビット位置 bit_pos (bit 0 = 2^-1) から 32bit 語を抽出 */
static unsigned int
get_inv_pio2_word(int bit_pos)
{
    int w, s;
    unsigned int hi, lo;

    if (bit_pos <= -32 || bit_pos >= 1280)
        return 0U;
    if (bit_pos < 0) {
        s = -bit_pos; /* 1 .. 31 */
        return INV_PIO2_BITS[0] >> s;
    }
    w = bit_pos >> 5;
    s = bit_pos & 31;
    hi = INV_PIO2_BITS[w];
    if (s == 0)
        return hi;
    lo = (w + 1 < 40) ? INV_PIO2_BITS[w + 1] : 0U;
    return (hi << s) | (lo >> (32 - s));
}

/* Payne-Hanek 法: |x| >= 2^20 に対する高精度レンジリダクション。
 * x = q * (pi/2) + (rh + rl), |rh + rl| <= pi/4, 戻り値 = q & 3 */
static int
reduce_payne_hanek(double ax, double *rh, double *rl)
{
    unsigned long u = d_to_u(ax);
    int e = (int)((u >> 52) & 0x7ffUL) - 1023;
    unsigned long m = (1UL << 52) | (u & D_FRAC_MASK);
    unsigned long m_hi = m >> 32;
    unsigned long m_lo = m & 0xffffffffUL;
    int b0 = e - 52;
    /* 窓の先頭は重み 2^1 (k = b0 - 2)。6 語 (192 bit) を抽出:
     * c[0] = 2^1 .. 2^-30, c[1] = 2^-31 .. 2^-62, ... */
    unsigned int c[6];
    unsigned long acc[7];
    unsigned long carry;
    int i, q, neg_f;
    unsigned long f0, f1, f2, top2;
    double fh, fl;

    for (i = 0; i < 6; i++)
        c[i] = get_inv_pio2_word((b0 - 2) + i * 32);

    /* 7 語アキュムレータ: acc[0] が最上位 (重み 2^33..2^2)、
     * acc[1] が 2^1..2^-30、acc[2] が 2^-31..2^-62、... */
    for (i = 0; i < 7; i++)
        acc[i] = 0UL;

    for (i = 5; i >= 0; i--) {
        unsigned long cw = (unsigned long)c[i];
        unsigned long p_lo = cw * m_lo;
        unsigned long p_hi = cw * m_hi;
        acc[i + 1] += p_lo & 0xffffffffUL;
        acc[i] += (p_lo >> 32) + (p_hi & 0xffffffffUL);
        if (i > 0)
            acc[i - 1] += (p_hi >> 32);
    }

    carry = 0UL;
    for (i = 6; i >= 0; i--) {
        unsigned long sum = acc[i] + carry;
        acc[i] = sum & 0xffffffffUL;
        carry = sum >> 32;
    }

    /* acc[1] の上位 2 bit が象限 (重み 2^1, 2^0)、
     * 残り 30 bit と acc[2..4] が小数部 f in [0, 1) */
    q = (int)((acc[1] >> 30) & 3UL);
    /* 小数部を 32bit 境界に左 2 bit 詰める: f0 (bit 0..31), f1 (32..63), f2 (64..95) */
    f0 = ((acc[1] & 0x3fffffffUL) << 2) | (acc[2] >> 30);
    f1 = ((acc[2] & 0x3fffffffUL) << 2) | (acc[3] >> 30);
    f2 = ((acc[3] & 0x3fffffffUL) << 2) | (acc[4] >> 30);

    neg_f = 0;
    if ((f0 & 0x80000000UL) != 0) {
        /* f >= 0.5 -> q++, f = f - 1 (負の絶対値 = 1 - f を 2 の補数で算出) */
        q = (q + 1) & 3;
        neg_f = 1;
        f2 = (~f2) & 0xffffffffUL;
        f1 = (~f1) & 0xffffffffUL;
        f0 = (~f0) & 0xffffffffUL;
        f2++;
        if (f2 > 0xffffffffUL) {
            f2 = 0UL;
            f1++;
            if (f1 > 0xffffffffUL) {
                f1 = 0UL;
                f0++;
            }
        }
    }

    /* 96bit 固定小数点 f0*2^-32 + f1*2^-64 + f2*2^-96 を double-double へ */
    top2 = (f0 << 32) | f1;
    two_sum(ldexp((double)top2, -64), ldexp((double)f2, -96), &fh, &fl);
    if (neg_f) {
        fh = -fh;
        fl = -fl;
    }
    dd_mul(fh, fl, PIO2_DD_HI, PIO2_DD_LO, rh, rl);
    return q;
}

/* x >= 0 を q * (pi/2) + (rh + rl), |rh + rl| <= pi/4 に還元。戻り値 = q & 3 */
static int
reduce_pio2(double ax, double *rh, double *rl)
{
    double kd, t1, t2, r1, r2;
    int k;

    if (ax <= M_PI_4) {
        *rh = ax;
        *rl = 0.0;
        return 0;
    }
    if (ax < 1048576.0) { /* 2^20 未満: Cody-Waite 3 段分割 */
        kd = round(ax * M_2_PI);
        k = (int)kd;
        t1 = ax - kd * PIO2_1;
        t2 = kd * PIO2_2;
        two_sum(t1, -t2, &r1, &r2);
        two_sum(r1, r2 - kd * PIO2_3, rh, rl);
        return k & 3;
    }
    return reduce_payne_hanek(ax, rh, rl);
}

/* |r| <= pi/4 での sin(r + rl) (Taylor 19 次、|err| < 2^-72) */
static double
kernel_sin(double r, double rl)
{
    double s = r * r;
    double p;

    p = -8.22063524662433e-18;         /* -1/19! */
    p = p * s + 2.8114572543455206e-15;/* +1/17! */
    p = p * s - 7.647163731819816e-13; /* -1/15! */
    p = p * s + 1.6059043836821613e-10;/* +1/13! */
    p = p * s - 2.505210838544172e-08; /* -1/11! */
    p = p * s + 2.755731922398589e-06; /* +1/9!  */
    p = p * s - 1.984126984126984e-04; /* -1/7!  */
    p = p * s + 8.333333333333333e-03; /* +1/5!  */
    p = p * s - 1.6666666666666666e-01;/* -1/3!  */
    return r + (r * s * p + rl * (1.0 - 0.5 * s));
}

/* |r| <= pi/4 での cos(r + rl) (Taylor 20 次、|err| < 2^-77) */
static double
kernel_cos(double r, double rl)
{
    double s = r * r;
    double p;

    p = 4.110317623312165e-19;         /* +1/20! */
    p = p * s - 1.5619206968586225e-16;/* -1/18! */
    p = p * s + 4.779477332387385e-14; /* +1/16! */
    p = p * s - 1.1470745597729725e-11;/* -1/14! */
    p = p * s + 2.08767569878681e-09;  /* +1/12! */
    p = p * s - 2.755731922398589e-07; /* -1/10! */
    p = p * s + 2.48015873015873e-05;  /* +1/8!  */
    p = p * s - 1.388888888888889e-03; /* -1/6!  */
    p = p * s + 4.1666666666666664e-02;/* +1/4!  */
    return (1.0 - 0.5 * s) + (s * s * p - r * rl);
}

/* C17 §7.12.4.6 / §F.10.1.6 */
double
sin(double x)
{
    int q;
    double rh, rl, res;

    if (__iwac_isnan(x))
        return x;
    if (__iwac_isinf(x))
        return make_nan();
    if (x == 0.0)
        return x;

    q = reduce_pio2(fabs(x), &rh, &rl);
    if ((q & 1) == 0)
        res = kernel_sin(rh, rl);
    else
        res = kernel_cos(rh, rl);
    if (q & 2)
        res = -res;
    return __iwac_signbit(x) ? -res : res;
}

float
sinf(float x)
{
    return (float)sin((double)x);
}

/* C17 §7.12.4.5 / §F.10.1.5 */
double
cos(double x)
{
    int q;
    double rh, rl, res;

    if (__iwac_isnan(x))
        return x;
    if (__iwac_isinf(x))
        return make_nan();
    if (x == 0.0)
        return 1.0;

    q = reduce_pio2(fabs(x), &rh, &rl);
    if ((q & 1) == 0)
        res = kernel_cos(rh, rl);
    else
        res = -kernel_sin(rh, rl);
    if (q & 2)
        res = -res;
    return res;
}

float
cosf(float x)
{
    return (float)cos((double)x);
}

/* C17 §7.12.4.7 / §F.10.1.7 */
double
tan(double x)
{
    int q;
    double rh, rl, s, c, res;

    if (__iwac_isnan(x))
        return x;
    if (__iwac_isinf(x))
        return make_nan();
    if (x == 0.0)
        return x;

    q = reduce_pio2(fabs(x), &rh, &rl);
    s = kernel_sin(rh, rl);
    c = kernel_cos(rh, rl);
    if ((q & 1) == 0)
        res = s / c;
    else
        res = -c / s;
    return __iwac_signbit(x) ? -res : res;
}

float
tanf(float x)
{
    return (float)tan((double)x);
}

/* |u| <= tan(pi/16) ≈ 0.1989 上での atan(u) Taylor 展開 (23 次、|err| < 2^-62) */
static double
atan_poly(double u)
{
    double s = u * u;
    double p;

    p = -1.0 / 23.0;
    p = p * s + 1.0 / 21.0;
    p = p * s - 1.0 / 19.0;
    p = p * s + 1.0 / 17.0;
    p = p * s - 1.0 / 15.0;
    p = p * s + 1.0 / 13.0;
    p = p * s - 1.0 / 11.0;
    p = p * s + 1.0 / 9.0;
    p = p * s - 1.0 / 7.0;
    p = p * s + 1.0 / 5.0;
    p = p * s - 1.0 / 3.0;
    return u + u * s * p;
}

/* |t| <= tan(pi/8) ≈ 0.4142 での atan(t): 半角公式で |u| <= tan(pi/16) へ縮小 */
static double
atan_small(double t)
{
    double u;
    if (fabs(t) <= 0.2)
        return atan_poly(t);
    u = t / (1.0 + sqrt(1.0 + t * t));
    return 2.0 * atan_poly(u);
}

/* C17 §7.12.4.3 / §F.10.1.3 */
double
atan(double x)
{
    double ax, t, res;
    double tan_pi8 = 0.41421356237309504880;   /* sqrt(2) - 1 */
    double tan_3pi8 = 2.41421356237309504880;  /* sqrt(2) + 1 */

    if (__iwac_isnan(x))
        return x;
    if (x == 0.0)
        return x;
    if (__iwac_isinf(x))
        return copysign(M_PI_2, x);

    ax = fabs(x);
    if (ax <= tan_pi8) {
        res = atan_small(ax);
    } else if (ax <= tan_3pi8) {
        t = (ax - 1.0) / (ax + 1.0);
        res = PIO4_DD_HI + (atan_small(t) + PIO4_DD_LO);
    } else {
        t = -1.0 / ax;
        res = PIO2_DD_HI + (atan_small(t) + PIO2_DD_LO);
    }
    return __iwac_signbit(x) ? -res : res;
}

float
atanf(float x)
{
    return (float)atan((double)x);
}

/* C17 §7.12.4.4 / §F.10.1.4: 全象限・±0・±Inf 規約準拠 */
double
atan2(double y, double x)
{
    double ax, ay, r;
    int sy, sx;

    if (__iwac_isnan(y) || __iwac_isnan(x))
        return make_nan();

    sy = __iwac_signbit(y);
    sx = __iwac_signbit(x);

    if (y == 0.0) {
        if (!sx)
            return y; /* ±0.0 */
        return sy ? -M_PI : M_PI;
    }
    if (x == 0.0)
        return sy ? -M_PI_2 : M_PI_2;

    if (__iwac_isinf(y)) {
        if (__iwac_isinf(x)) {
            if (sx)
                return sy ? -3.0 * M_PI_4 : 3.0 * M_PI_4;
            return sy ? -M_PI_4 : M_PI_4;
        }
        return sy ? -M_PI_2 : M_PI_2;
    }
    if (__iwac_isinf(x)) {
        if (sx)
            return sy ? -M_PI : M_PI;
        return sy ? u_to_d(D_SIGN_MASK) : 0.0;
    }

    ax = fabs(x);
    ay = fabs(y);
    if (ay > ax) {
        /* 除算結果 <= 1 でオーバーフロー回避 */
        r = atan(x / y);
        if (sy)
            return -PIO2_DD_HI - (r + PIO2_DD_LO);
        return PIO2_DD_HI - (r - PIO2_DD_LO);
    }
    r = atan(y / x);
    if (!sx)
        return r;
    if (sy)
        return -PI_DD_HI + (r - PI_DD_LO);
    return PI_DD_HI + (r + PI_DD_LO);
}

float
atan2f(float y, float x)
{
    return (float)atan2((double)y, (double)x);
}

/* |x| <= 0.5 での arcsin(x) Taylor 展開:
 * arcsin(x) = x + sum_{k=1..26} ((2k-1)!! / ((2k)!! * (2k+1))) * x^(2k+1)
 * x^2 <= 0.25 より第 27 項は < 2^-59 */
static const double ASIN_COEF[26] = {
    0.16666666666666666,    0.075,                  0.044642857142857144,
    0.030381944444444444,   0.022372159090909092,   0.017352764423076924,
    0.01396484375,          0.011551800896139705,   0.009761609529194078,
    0.008390335809616815,   0.0073125258735988454,  0.006447210311889649,
    0.005740037670841924,   0.005153309682319905,   0.004660143486915096,
    0.004240907093679363,   0.003880964558837669,   0.0035692053938259347,
    0.003297059503473485,   0.0030578216492580306,  0.002846178401108942,
    0.00265787063820729,    0.0024894486782468836,  0.002338091892111975,
    0.0022014739737101384,  0.0020776610325181676
};

static double
asin_poly(double x)
{
    double s = x * x;
    double p = ASIN_COEF[25];
    int i;
    for (i = 24; i >= 0; i--)
        p = p * s + ASIN_COEF[i];
    return x + x * s * p;
}

/* C17 §7.12.4.2 / §F.10.1.2 */
double
asin(double x)
{
    double ax, s, res;

    if (__iwac_isnan(x))
        return x;
    if (x == 0.0)
        return x;
    ax = fabs(x);
    if (ax > 1.0)
        return make_nan();
    if (ax == 1.0)
        return copysign(M_PI_2, x);
    if (ax <= 0.5) {
        res = asin_poly(ax);
    } else {
        /* 半角公式: asin(a) = pi/2 - 2*asin(sqrt((1-a)/2)) で 1 近傍の桁落ち防止 */
        s = sqrt(0.5 * (1.0 - ax));
        res = PIO2_DD_HI - (2.0 * asin_poly(s) - PIO2_DD_LO);
    }
    return __iwac_signbit(x) ? -res : res;
}

float
asinf(float x)
{
    return (float)asin((double)x);
}

/* C17 §7.12.4.1 / §F.10.1.1 */
double
acos(double x)
{
    double s;

    if (__iwac_isnan(x))
        return x;
    if (fabs(x) > 1.0)
        return make_nan();
    if (x == 1.0)
        return 0.0;
    if (x == -1.0)
        return M_PI;
    if (x >= 0.5) {
        s = sqrt(0.5 * (1.0 - x));
        return 2.0 * asin_poly(s);
    }
    if (x <= -0.5) {
        s = sqrt(0.5 * (1.0 + x));
        return PI_DD_HI - (2.0 * asin_poly(s) - PI_DD_LO);
    }
    return PIO2_DD_HI - (asin_poly(x) - PIO2_DD_LO);
}

float
acosf(float x)
{
    return (float)acos((double)x);
}
