/* math.h -- 数学ライブラリ (設計は doc/math.md)
 *
 * 参照仕様:
 *   - ISO/IEC 9899:2018 (C17 最終ドラフト WG14 N2176) §7.12, Annex F (§F.10)
 *   - IEEE 754-2019 (binary32 / binary64)
 *   - POSIX.1-2017 <math.h> (XSI 数学定数 M_*)
 *
 * 自前判断:
 *   - IwaC は C11 _Generic 未対応のため、分類マクロは
 *     IEEE 754 の float→double 変換が符号・0・Inf・NaN を
 *     厳密保存する性質を利用して double 受けの補助関数へ渡す。
 *     subnormal 判定を伴う fpclassify / isnormal は sizeof(x) == 4
 *     で float 版と double 版を分岐する。
 *   - 初期実装では errno 設定と浮動小数点例外フラグ (fenv.h) は
 *     対象外とし、math_errhandling は 0 とする。
 *   - INFINITY / HUGE_VAL / HUGE_VALF は IEEE 754 オーバーフローする
 *     10 進リテラル (1e500f / 1e500) とし、NAN は (0.0f / 0.0f) とする。
 */
#ifndef MATH_H
#define MATH_H

/* C17 §7.12: 型・定数マクロ */
typedef float float_t;
typedef double double_t;

#define HUGE_VAL  1e500
#define HUGE_VALF 1e500f
#define HUGE_VALL 1e500
#define INFINITY  1e500f
#define NAN       (0.0f / 0.0f)

/* C17 §7.12: エラー処理 (自前判断: 値返却のみ) */
#define MATH_ERRNO       1
#define MATH_ERREXCEPT   2
#define math_errhandling 0

/* C17 §7.12: 浮動小数点分類の返り値 (自前判断: 0〜4 を割り当て) */
#define FP_NAN       0
#define FP_INFINITE  1
#define FP_ZERO      2
#define FP_SUBNORMAL 3
#define FP_NORMAL    4

/* POSIX.1-2017 <math.h> XSI 数学定数 (binary64 へ正確に丸まる桁数) */
#define M_E        2.71828182845904523536
#define M_LOG2E    1.44269504088896340736
#define M_LOG10E   0.43429448190325182765
#define M_LN2      0.69314718055994530942
#define M_LN10     2.30258509299404568402
#define M_PI       3.14159265358979323846
#define M_PI_2     1.57079632679489661923
#define M_PI_4     0.78539816339744830962
#define M_1_PI     0.31830988618379067154
#define M_2_PI     0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2    1.41421356237309504880
#define M_SQRT1_2  0.70710678118654752440

/* C17 §7.12.3: 分類マクロの内部補助関数 */
int __iwac_fpclassify(double x);
int __iwac_fpclassifyf(float x);
int __iwac_isfinite(double x);
int __iwac_isinf(double x);
int __iwac_isnan(double x);
int __iwac_signbit(double x);

/* C17 §7.12.3: 分類マクロ
 * sizeof(x) は未評価オペランドのため x の副作用評価は 1 回のみ */
#define fpclassify(x) \
    (sizeof(x) == 4 ? __iwac_fpclassifyf((float)(x)) \
                    : __iwac_fpclassify((double)(x)))
#define isfinite(x) __iwac_isfinite((double)(x))
#define isinf(x)    __iwac_isinf((double)(x))
#define isnan(x)    __iwac_isnan((double)(x))
#define isnormal(x) (fpclassify(x) == FP_NORMAL)
#define signbit(x)  __iwac_signbit((double)(x))

/* C17 §7.12.7.2 / §7.12.11.1 / §7.12.12: 符号・大小 */
double fabs(double x);
float fabsf(float x);
double copysign(double x, double y);
float copysignf(float x, float y);
double fmin(double x, double y);
float fminf(float x, float y);
double fmax(double x, double y);
float fmaxf(float x, float y);
double fdim(double x, double y);
float fdimf(float x, float y);

/* C17 §7.12.9 / §7.12.6.12 / §7.12.10.1: 丸め・剰余 */
double trunc(double x);
float truncf(float x);
double floor(double x);
float floorf(float x);
double ceil(double x);
float ceilf(float x);
double round(double x);
float roundf(float x);
double modf(double x, double *iptr);
float modff(float x, float *iptr);
double fmod(double x, double y);
float fmodf(float x, float y);

/* C17 §7.12.6.4 / §7.12.6.6 / §7.12.6.13: 指数操作 */
double frexp(double x, int *exp);
float frexpf(float x, int *exp);
double ldexp(double x, int exp);
float ldexpf(float x, int exp);
double scalbn(double x, int n);
float scalbnf(float x, int n);

/* C17 §7.12.7 / §7.12.6: 平方根・指数・対数・べき乗・立方根・斜辺 */
double sqrt(double x);
float sqrtf(float x);
double cbrt(double x);
float cbrtf(float x);
double hypot(double x, double y);
float hypotf(float x, float y);
double exp(double x);
float expf(float x);
double exp2(double x);
float exp2f(float x);
double log(double x);
float logf(float x);
double log2(double x);
float log2f(float x);
double log10(double x);
float log10f(float x);
double pow(double x, double y);
float powf(float x, float y);

/* C17 §7.12.4: 三角関数・逆三角関数 */
double sin(double x);
float sinf(float x);
double cos(double x);
float cosf(float x);
double tan(double x);
float tanf(float x);
double atan(double x);
float atanf(float x);
double atan2(double y, double x);
float atan2f(float y, float x);
double asin(double x);
float asinf(float x);
double acos(double x);
float acosf(float x);

#endif
