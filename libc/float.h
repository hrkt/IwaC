/* float.h -- 浮動小数点型の特性 (設計は doc/math.md)
 *
 * 参照仕様:
 *   - ISO/IEC 9899:2018 (C17 最終ドラフト WG14 N2176) §5.2.4.2.2
 *   - IEEE 754-2019 §3.4〜§3.6 (binary32 / binary64)
 *
 * 自前判断:
 *   - IwaC の long double は double (binary64) と同一幅のため、
 *     LDBL_* はすべて DBL_* と同値とする。
 *   - IwaC は 16 進浮動小数点リテラル未対応のため、最大・最小・
 *     イプシロンは binary32 / binary64 へ正確に丸まる 10 進リテラルで書く。
 */
#ifndef FLOAT_H
#define FLOAT_H

/* C17 §5.2.4.2.2: 共通特性 */
#define FLT_RADIX       2
#define FLT_ROUNDS      1
#define FLT_EVAL_METHOD 0
#define DECIMAL_DIG     17

/* C17 §5.2.4.2.2: IEEE 754 binary32 (float) */
#define FLT_MANT_DIG    24
#define FLT_DECIMAL_DIG 9
#define FLT_DIG         6
#define FLT_MIN_EXP     (-125)
#define FLT_MIN_10_EXP  (-37)
#define FLT_MAX_EXP     128
#define FLT_MAX_10_EXP  38
#define FLT_MAX         3.40282346638528859812e+38f
#define FLT_EPSILON     1.1920928955078125e-07f
#define FLT_MIN         1.17549435082228750797e-38f
#define FLT_TRUE_MIN    1.40129846432481707092e-45f
#define FLT_HAS_SUBNORM 1

/* C17 §5.2.4.2.2: IEEE 754 binary64 (double) */
#define DBL_MANT_DIG    53
#define DBL_DECIMAL_DIG 17
#define DBL_DIG         15
#define DBL_MIN_EXP     (-1021)
#define DBL_MIN_10_EXP  (-307)
#define DBL_MAX_EXP     1024
#define DBL_MAX_10_EXP  308
#define DBL_MAX         1.79769313486231570815e+308
#define DBL_EPSILON     2.22044604925031308085e-16
#define DBL_MIN         2.22507385850720138309e-308
#define DBL_TRUE_MIN    4.94065645841246544177e-324
#define DBL_HAS_SUBNORM 1

/* C17 §5.2.4.2.2: long double (自前判断: IwaC では binary64 と同値) */
#define LDBL_MANT_DIG    DBL_MANT_DIG
#define LDBL_DECIMAL_DIG DBL_DECIMAL_DIG
#define LDBL_DIG         DBL_DIG
#define LDBL_MIN_EXP     DBL_MIN_EXP
#define LDBL_MIN_10_EXP  DBL_MIN_10_EXP
#define LDBL_MAX_EXP     DBL_MAX_EXP
#define LDBL_MAX_10_EXP  DBL_MAX_10_EXP
#define LDBL_MAX         DBL_MAX
#define LDBL_EPSILON     DBL_EPSILON
#define LDBL_MIN         DBL_MIN
#define LDBL_TRUE_MIN    DBL_TRUE_MIN
#define LDBL_HAS_SUBNORM DBL_HAS_SUBNORM

#endif
