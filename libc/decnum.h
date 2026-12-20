/* decnum.h -- 10進小数層 (上層)
 *
 * 多倍長計算の核の上層。値は「符号付き多倍長
 * 整数 v と scale (小数点以下の桁数)」で、
 * 実際の値は v / 10^scale。POSIX bc の scale
 * 伝播規則をここに一度だけ書き、bc (段1) と
 * dc はこの層の利用者になる。下層は bignum.h。
 * 主成果物は核であり、コマンドは副産物
 * (doc/bignum-inventory.md)。
 *
 * 参照仕様: POSIX bc ユーティリティ仕様
 * (Open Group Base Specifications Issue 8)
 * Operations。scale 規則は次のとおり。
 *   加減算: max(a, b)。切り捨てなし
 *   乗算:   min(a+b, max(scale, a, b))
 *   除算:   scale
 *   剰余:   a/b を scale で計算し、
 *           a - (a/b)*b を
 *           max(scale+b, a) の scale で計算
 *   べき乗: 指数が非負なら
 *           min(a*指数, max(scale, a))、
 *           負なら scale。指数は整数
 *   平方根: max(a, scale)
 * ここで a、b は両辺の scale、scale は
 * scale レジスタの値。正確でない結果は
 * ゼロ方向へ切り捨てる。dc には POSIX 仕様が
 * 無く、BSD 系 dc の man が bc 仕様に準じると
 * する形に合わせる。
 * クリーンルームで自作した。既存実装の
 * ソースは参照していない。
 * 対応テスト: DN-01 から DN-18
 * (test/bignum-test.c)、相互運用は
 * test/bignum-host.py。
 *
 * 約束は下層と同じ (自前判断): FILE、malloc、
 * errno、グローバルな可変状態に依存せず、
 * 置き場と作業領域は呼び出し側供給。容量不足
 * は BN_CAPACITY を返し、need へ「出力先と
 * 作業領域のどちらにも使える上限のリム数」を
 * 書き戻して、出力先を壊さない。出力先は
 * 入力と同じ構造体でよい。
 * scale は保持する (1.50 の scale は2で、
 * 末尾のゼロも桁として残る)。ゼロも scale を
 * 持ちうる。
 */
#ifndef DECNUM_H
#define DECNUM_H

#include <bignum.h>

struct decnum {
    struct bigint v;
    int scale;
};

int dec_init(struct decnum *d, uint32_t *limb,
    int cap, int scale);
int dec_copy(struct decnum *dst, struct decnum *src,
    int *need);
int dec_set_long(struct decnum *dst, long v,
    int *need);
int dec_is_zero(struct decnum *a);
/* -1 / 0 / +1。作業領域は要らない。 */
int dec_cmp(struct decnum *a, struct decnum *b);
/* 有効10進桁数 (POSIX bc の length)。
 * ゼロは1、0.001 は1、1.2300 は5。 */
int dec_length(struct decnum *a);

int dec_neg(struct decnum *dst, struct decnum *a,
    int *need);
int dec_add(struct decnum *dst, struct decnum *a,
    struct decnum *b, uint32_t *area,
    int area_cap, int *need);
int dec_sub(struct decnum *dst, struct decnum *a,
    struct decnum *b, uint32_t *area,
    int area_cap, int *need);
int dec_mul(struct decnum *dst, struct decnum *a,
    struct decnum *b, int scale_reg,
    uint32_t *area, int area_cap, int *need);
int dec_div(struct decnum *dst, struct decnum *a,
    struct decnum *b, int scale_reg,
    uint32_t *area, int area_cap, int *need);
int dec_mod(struct decnum *dst, struct decnum *a,
    struct decnum *b, int scale_reg,
    uint32_t *area, int area_cap, int *need);
/* dc の ~ 用。商と剰余を一度に返す。
 * q と r は互いに重なってはならない。 */
int dec_divmod(struct decnum *q, struct decnum *r,
    struct decnum *a, struct decnum *b,
    int scale_reg, uint32_t *area,
    int area_cap, int *need);
int dec_pow(struct decnum *dst, struct decnum *a,
    long exp, int scale_reg, uint32_t *area,
    int area_cap, int *need);
int dec_sqrt(struct decnum *dst, struct decnum *a,
    int scale_reg, uint32_t *area,
    int area_cap, int *need);

/* scale を new_scale へ合わせる。増やす場合は
 * ゼロを足し、減らす場合は切り捨てる。 */
int dec_rescale(struct decnum *dst,
    struct decnum *a, int new_scale,
    uint32_t *area, int area_cap, int *need);
/* 整数部を long へ (切り捨て)。収まらなければ
 * BN_CAPACITY。レジスタ設定の部品。 */
int dec_to_long(struct decnum *a, long *out,
    uint32_t *area, int area_cap, int *need);

/* 文字列から読む。形は [_-]? 数字列 [. 数字列]
 * で、数字は 0-9 と A-F (値は10-15)。基数
 * base は 2..16。数字の値は基数以上でも
 * そのまま使う (dc の慣習。自前判断として
 * 切り詰めはしない。1文字の数字が常にその
 * 値になることもこの形で満たす)。
 * 基数10では scale は小数部の桁数そのもの。
 * 基数が10以外では、小数部を10進へ直した
 * 値の scale を小数部桁数の4倍とし、そこで
 * 切り捨てる (自前判断。2/4/8/16進では
 * 正確に表せる)。読んだ文字数を used へ書く。 */
int dec_parse(struct decnum *dst, char *s,
    int base, int *used, uint32_t *area,
    int area_cap, int *need);

/* 文字列へ書く。基数 base は 2..99。
 * 整数部がゼロで scale が正なら先頭のゼロは
 * 出さない (.5 の形)。小数部は scale 桁を
 * その基数で出し、足りない分はゼロで埋め、
 * 余りは切り捨てる。基数が17以上では各桁を
 * 10進で書き、空白で区切る (自前判断)。
 * 容量不足では need へ文字数の上限を書き、
 * buf を壊さない。作業領域も不足しうるため、
 * need は文字数とリム数の大きい方を書く。 */
int dec_format(struct decnum *a, char *buf,
    int cap, int base, uint32_t *area,
    int area_cap, int *need);

#endif
