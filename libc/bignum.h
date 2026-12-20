/* bignum.h -- 符号付き多倍長整数の核 (下層)
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、OS 層でも使える形を設計条件に
 * する。10進小数層は decnum.h、dc コマンドは
 * 核の利用者であり副産物 (doc/bignum-inventory.md)。
 *
 * 参照仕様: POSIX bc ユーティリティ仕様
 * (Open Group Base Specifications Issue 8)
 * Operations の切り捨て規則 (正確でない結果は
 * ゼロ方向へ切り捨てる) を除算・剰余の符号規則
 * の正本とする。算法は教科書的な筆算と、
 * 除数の最上位リムを基数の半分以上へ寄せる
 * 正規化つき筆算除算、Newton 法による平方根。
 * クリーンルームで自作した。OpenSSL/BIGNUM、
 * GMP、BSD 系 bc/dc 等の実装ソースや内部構造
 * の解説は参照していない。
 * 対応テスト: BN-01 から BN-24
 * (test/bignum-test.c)、相互運用は
 * test/bignum-host.py。
 *
 * 表現 (自前判断): 基数 10^9 のリム (limb) を
 * リトルエンディアンに並べ、符号 (-1/0/+1) を
 * 別に持つ符号・絶対値形式。正規化の不変条件は
 * 「最上位リムは非ゼロ、ゼロは len 0 で sign 0」。
 * 基数 10^9 は、リム同士の積に繰り上がりを
 * 足しても 64 ビットに収まり、10進変換と
 * scale 調整がリム単位で済むための選択
 * (libc/fmt_float.c と同じ基数)。
 *
 * 依存関係 (自前判断): 核は FILE、malloc、
 * errno、グローバルな可変状態に依存しない。
 * bignum.c はこのヘッダだけを取り込み、libc の
 * 他の関数も呼ばない。リム列と作業領域は
 * 呼び出し側が用意する。
 *
 * 容量の約束 (自前判断): 出力先の容量が不足
 * する場合は BN_CAPACITY を返し、need が
 * NULL でなければ「確保すれば足りるリム数」を
 * 書き戻す。出力先は壊さない (sign / len /
 * リム列とも変更しない) ので、呼び手は伸ばして
 * 再試行できる。作業領域が不足する場合も同じ
 * 戻り値で、need には出力先と作業領域の
 * どちらにも使える上限を書く。need は一部の
 * 演算 (文字列変換・べき乗の作業量) では
 * 必要量そのものではなく十分な上限である。
 *
 * 重なりの約束 (自前判断): 出力先は入力と
 * 同じ構造体でよい (a = a + b の形)。リム列が
 * 部分的にだけ重なる形は約束しない。
 */
#ifndef BIGNUM_H
#define BIGNUM_H

#include <stddef.h>
#include <stdint.h>

#define BN_BASE 1000000000

/* 戻り値の列挙 (自前判断)。errno には寄せない。
 * CAPACITY: 出力先か作業領域の容量不足。
 * INVALID: 呼び出し側の約束違反。
 * DIV_ZERO: 0 での除算・剰余。
 * NEGATIVE: 負数の平方根。
 * FORMAT: 文字列が数として読めない。 */
#define BN_OK 0
#define BN_CAPACITY (-1)
#define BN_INVALID (-2)
#define BN_DIV_ZERO (-3)
#define BN_NEGATIVE (-4)
#define BN_FORMAT (-5)

/* 値の型。limb は呼び出し側の配列 (cap リム)
 * を指し、核は確保も解放もしない。 */
struct bigint {
    int sign;
    int len;
    int cap;
    uint32_t *limb;
};

/* 初期化してゼロにする。limb は cap リムの
 * 配列。cap 0 なら limb は NULL でよい。 */
int bn_init(struct bigint *a, uint32_t *limb,
    int cap);
void bn_zero(struct bigint *a);
int bn_copy(struct bigint *dst, struct bigint *src,
    int *need);
int bn_set_long(struct bigint *dst, long v,
    int *need);
/* long に収まらなければ BN_CAPACITY。 */
int bn_to_long(struct bigint *a, long *out);
int bn_is_zero(struct bigint *a);
/* -1 / 0 / +1 を返す。 */
int bn_cmp(struct bigint *a, struct bigint *b);
int bn_cmp_abs(struct bigint *a, struct bigint *b);
int bn_neg(struct bigint *dst, struct bigint *a,
    int *need);
int bn_abs(struct bigint *dst, struct bigint *a,
    int *need);
/* 絶対値の10進桁数。ゼロは1。 */
int bn_digits10(struct bigint *a);

int bn_add(struct bigint *dst, struct bigint *a,
    struct bigint *b, int *need);
int bn_sub(struct bigint *dst, struct bigint *a,
    struct bigint *b, int *need);
/* 筆算。Karatsuba 法は段2候補。area は
 * a->len + b->len リムあれば足りる。 */
int bn_mul(struct bigint *dst, struct bigint *a,
    struct bigint *b, uint32_t *area,
    int area_cap, int *need);

/* 商はゼロ方向へ切り捨て、剰余の符号は
 * 被除数に従う (C の / と %、POSIX bc の
 * 切り捨て規則と同じ)。q / r のどちらかは
 * NULL でよいが、両方 NULL は不可。q と r は
 * 互いに重なってはならない。作業量の上限は
 * bn_divmod_work で得られる。 */
int bn_divmod_work(int a_len, int b_len);
int bn_divmod(struct bigint *q, struct bigint *r,
    struct bigint *a, struct bigint *b,
    uint32_t *area, int area_cap, int *need);
/* 指数は非負。負なら BN_INVALID (10進小数層が
 * 除算へ落とす)。作業量の上限は bn_pow_work。 */
int bn_pow_work(int a_len, long exp);
int bn_pow(struct bigint *dst, struct bigint *a,
    long exp, uint32_t *area, int area_cap,
    int *need);
/* 整数平方根 (切り捨て)。負数は BN_NEGATIVE。
 * 作業量の上限は bn_sqrt_work。 */
int bn_sqrt_work(int a_len);
int bn_sqrt(struct bigint *dst, struct bigint *a,
    uint32_t *area, int area_cap, int *need);

/* 小さい数との演算。基数変換と scale 調整の
 * 部品。m / d は絶対値 10^9 以下。 */
int bn_mul_small(struct bigint *dst,
    struct bigint *a, long m, int *need);
int bn_add_small(struct bigint *dst,
    struct bigint *a, long v, int *need);
/* q は NULL でよい。rem が NULL でなければ
 * 剰余 (符号は被除数に従う) を書く。 */
int bn_divmod_small(struct bigint *q,
    struct bigint *a, long d, long *rem,
    int *need);

/* 10^k 倍と、10^k での切り捨て (ゼロ方向)。
 * k は非負。scale 調整の部品。 */
int bn_shift10(struct bigint *dst,
    struct bigint *a, int k, int *need);
int bn_trunc10(struct bigint *dst,
    struct bigint *a, int k, int *need);

/* 文字列との相互変換。基数は 2..36、数字は
 * 0-9 と A-Z (小文字も読む)。bn_from_string は
 * 先頭の '-' / '+' を受け、読んだ文字数を
 * used へ書く (used は NULL 可)。数字が1つも
 * 無ければ BN_FORMAT で出力先は壊さない。
 * bn_to_string は作業領域 (a->len リム) を使い、
 * NUL 終端まで含めて cap に
 * 収まる場合だけ書き、不足時は need へ
 * 十分な文字数の上限を書いて buf を壊さない。
 * ゼロは "0"。 */
int bn_from_string(struct bigint *dst, char *s,
    int base, int *used, int *need);
int bn_to_string(struct bigint *a, char *buf,
    int cap, int base, uint32_t *area,
    int area_cap, int *need);

#endif
