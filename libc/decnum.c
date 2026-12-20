/* decnum.c -- 10進小数層 (上層)
 *
 * 参照仕様 (POSIX bc Operations の scale 規則)
 * と約束は decnum.h を参照。クリーンルームで
 * 自作した。既存実装のソースは参照していない。
 * 対応テスト: DN-01 から DN-18。
 */
#include <decnum.h>

static int
dec_set_need(int *need, int v)
{
    if (need != NULL)
        *need = v;
    return BN_CAPACITY;
}

static int
dec_valid(struct decnum *dec_d)
{
    if (dec_d == NULL || dec_d->scale < 0)
        return 0;
    if (dec_d->v.cap < 0 || dec_d->v.len < 0 ||
        dec_d->v.len > dec_d->v.cap)
        return 0;
    if (dec_d->v.cap > 0 && dec_d->v.limb == NULL)
        return 0;
    return 1;
}

static int
imax(int dec_a, int dec_b)
{
    return dec_a > dec_b ? dec_a : dec_b;
}

static int
imin(int dec_a, int dec_b)
{
    return dec_a < dec_b ? dec_a : dec_b;
}

int
dec_init(struct decnum *dec_d, uint32_t *limb,
    int cap, int scale)
{
    if (dec_d == NULL || scale < 0)
        return BN_INVALID;
    dec_d->scale = scale;
    return bn_init(&dec_d->v, limb, cap);
}

int
dec_copy(struct decnum *dec_dst, struct decnum *dec_src,
    int *need)
{
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_src))
        return BN_INVALID;
    dec_r = bn_copy(&dec_dst->v, &dec_src->v, need);
    if (dec_r == BN_OK)
        dec_dst->scale = dec_src->scale;
    return dec_r;
}

int
dec_set_long(struct decnum *dec_dst, long v, int *need)
{
    int dec_r;
    if (!dec_valid(dec_dst))
        return BN_INVALID;
    dec_r = bn_set_long(&dec_dst->v, v, need);
    if (dec_r == BN_OK)
        dec_dst->scale = 0;
    return dec_r;
}

int
dec_is_zero(struct decnum *dec_a)
{
    return dec_a == NULL || dec_a->v.len == 0;
}

int
dec_length(struct decnum *dec_a)
{
    if (dec_a == NULL || dec_a->v.len == 0)
        return 1;
    return bn_digits10(&dec_a->v);
}

/* 10進の位 pos (10^pos の位) の数字。
 * 値の scale を加えた位置を多倍長から読む。 */
static int
digit_at(struct decnum *dec_a, int position)
{
    int power;
    int limb_index;
    int i;
    uint32_t limb_value;
    power = position + dec_a->scale;
    if (power < 0)
        return 0;
    limb_index = power / 9;
    if (limb_index >= dec_a->v.len)
        return 0;
    limb_value = dec_a->v.limb[limb_index];
    for (i = 0; i < power % 9; i++)
        limb_value = limb_value / 10;
    return (int)(limb_value % 10);
}

int
dec_cmp(struct decnum *dec_a, struct decnum *dec_b)
{
    int exp_a;
    int exp_b;
    int position;
    int low_pos;
    if (dec_a->v.sign != dec_b->v.sign)
        return dec_a->v.sign > dec_b->v.sign ? 1 : -1;
    if (dec_a->v.sign == 0)
        return 0;
    /* 最上位の位の位置+1 */
    exp_a = dec_length(dec_a) - dec_a->scale;
    exp_b = dec_length(dec_b) - dec_b->scale;
    if (exp_a != exp_b)
        return (exp_a > exp_b ? 1 : -1) * dec_a->v.sign;
    low_pos = -imax(dec_a->scale, dec_b->scale);
    for (position = exp_a - 1; position >= low_pos; position--) {
        int digit_a;
        int digit_b;
        digit_a = digit_at(dec_a, position);
        digit_b = digit_at(dec_b, position);
        if (digit_a != digit_b)
            return (digit_a > digit_b ? 1 : -1) * dec_a->v.sign;
    }
    return 0;
}

int
dec_neg(struct decnum *dec_dst, struct decnum *dec_a,
    int *need)
{
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a))
        return BN_INVALID;
    dec_r = bn_neg(&dec_dst->v, &dec_a->v, need);
    if (dec_r == BN_OK)
        dec_dst->scale = dec_a->scale;
    return dec_r;
}

/* 加減算: scale は大きい方 (POSIX bc
 * Operations)。小さい方を10の冪倍して揃える。 */
int
dec_add(struct decnum *dec_dst, struct decnum *dec_a,
    struct decnum *dec_b, uint32_t *area,
    int area_cap, int *need)
{
    struct bigint dec_tmp;
    struct bigint *dec_pa;
    struct bigint *dec_pb;
    int rs;
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || !dec_valid(dec_b))
        return BN_INVALID;
    rs = imax(dec_a->scale, dec_b->scale);
    dec_pa = &dec_a->v;
    dec_pb = &dec_b->v;
    if (dec_a->scale != dec_b->scale) {
        struct decnum *dec_small;
        int dec_diff;
        int cap;
        dec_small = dec_a->scale < dec_b->scale ? dec_a : dec_b;
        dec_diff = rs - dec_small->scale;
        cap = dec_small->v.len + dec_diff / 9 + 2;
        if (area == NULL || area_cap < cap)
            return dec_set_need(need, cap);
        bn_init(&dec_tmp, area, cap);
        bn_shift10(&dec_tmp, &dec_small->v, dec_diff, NULL);
        if (dec_small == dec_a)
            dec_pa = &dec_tmp;
        else
            dec_pb = &dec_tmp;
    }
    dec_r = bn_add(&dec_dst->v, dec_pa, dec_pb, need);
    if (dec_r == BN_OK)
        dec_dst->scale = rs;
    return dec_r;
}

int
dec_sub(struct decnum *dec_dst, struct decnum *dec_a,
    struct decnum *dec_b, uint32_t *area,
    int area_cap, int *need)
{
    struct decnum nb;
    if (!dec_valid(dec_b))
        return BN_INVALID;
    nb.v.sign = -dec_b->v.sign;
    nb.v.len = dec_b->v.len;
    nb.v.cap = dec_b->v.cap;
    nb.v.limb = dec_b->v.limb;
    nb.scale = dec_b->scale;
    return dec_add(dec_dst, dec_a, &nb, area, area_cap,
        need);
}

/* 乗算: scale は min(dec_a+dec_b, max(scale, dec_a, dec_b))
 * (POSIX bc Operations)。正確な積を作って
 * 余分な桁を切り捨てる。 */
int
dec_mul(struct decnum *dec_dst, struct decnum *dec_a,
    struct decnum *dec_b, int scale_reg,
    uint32_t *area, int area_cap, int *need)
{
    struct bigint dec_prod;
    int rs;
    int cap;
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || !dec_valid(dec_b) ||
        scale_reg < 0)
        return BN_INVALID;
    rs = imin(dec_a->scale + dec_b->scale,
        imax(scale_reg, imax(dec_a->scale, dec_b->scale)));
    cap = dec_a->v.len + dec_b->v.len + 1;
    if (area == NULL || area_cap < 2 * cap)
        return dec_set_need(need, 2 * cap);
    bn_init(&dec_prod, area, cap);
    bn_mul(&dec_prod, &dec_a->v, &dec_b->v, area + cap, cap,
        NULL);
    dec_r = bn_trunc10(&dec_dst->v, &dec_prod,
        dec_a->scale + dec_b->scale - rs, need);
    if (dec_r == BN_OK)
        dec_dst->scale = rs;
    return dec_r;
}

/* 除算: scale は scale レジスタの値
 * (POSIX bc Operations)。商の多倍長は
 * trunc(dec_a.v * 10^(dec_b.scale+scale) /
 *       (dec_b.v * 10^dec_a.scale)) で得る。 */
int
dec_div(struct decnum *dec_dst, struct decnum *dec_a,
    struct decnum *dec_b, int scale_reg,
    uint32_t *area, int area_cap, int *need)
{
    struct bigint dec_num;
    struct bigint dec_den;
    struct bigint dec_qt;
    int e;
    int ncap;
    int dcap;
    int qcap;
    int total;
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || !dec_valid(dec_b) ||
        scale_reg < 0)
        return BN_INVALID;
    if (dec_b->v.len == 0)
        return BN_DIV_ZERO;
    e = dec_b->scale + scale_reg - dec_a->scale;
    ncap = dec_a->v.len + (e > 0 ? e / 9 + 2 : 1);
    dcap = dec_b->v.len + (e < 0 ? (-e) / 9 + 2 : 1);
    qcap = ncap + 2;
    total = ncap + dcap + qcap +
        bn_divmod_work(ncap, dcap);
    if (area == NULL || area_cap < total)
        return dec_set_need(need, total);
    bn_init(&dec_num, area, ncap);
    bn_init(&dec_den, area + ncap, dcap);
    bn_init(&dec_qt, area + ncap + dcap, qcap);
    if (e >= 0) {
        bn_shift10(&dec_num, &dec_a->v, e, NULL);
        bn_copy(&dec_den, &dec_b->v, NULL);
    } else {
        bn_copy(&dec_num, &dec_a->v, NULL);
        bn_shift10(&dec_den, &dec_b->v, -e, NULL);
    }
    bn_divmod(&dec_qt, NULL, &dec_num, &dec_den,
        area + ncap + dcap + qcap,
        area_cap - ncap - dcap - qcap, NULL);
    dec_r = bn_copy(&dec_dst->v, &dec_qt, need);
    if (dec_r == BN_OK)
        dec_dst->scale = scale_reg;
    return dec_r;
}

/* 剰余: dec_a/dec_b を scale で計算し、dec_a - (dec_a/dec_b)*dec_b を
 * max(scale+dec_b, dec_a) の scale で計算する
 * (POSIX bc Operations)。 */
int
dec_mod(struct decnum *dec_dst, struct decnum *dec_a,
    struct decnum *dec_b, int scale_reg,
    uint32_t *area, int area_cap, int *need)
{
    struct decnum dec_qt;
    struct decnum dec_prod;
    int qcap;
    int pcap;
    int rest;
    int dec_r;
    int inner;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || !dec_valid(dec_b) ||
        scale_reg < 0)
        return BN_INVALID;
    if (dec_b->v.len == 0)
        return BN_DIV_ZERO;
    qcap = dec_a->v.len + dec_b->v.len +
        (scale_reg + dec_a->scale + dec_b->scale) / 9 + 4;
    pcap = qcap + dec_b->v.len + 2;
    rest = 4 * (dec_a->v.len + dec_b->v.len) +
        (scale_reg + dec_a->scale + dec_b->scale) / 9 * 4 +
        64;
    if (area == NULL ||
        area_cap < qcap + pcap + rest)
        return dec_set_need(need, qcap + pcap + rest);
    dec_init(&dec_qt, area, qcap, 0);
    dec_init(&dec_prod, area + qcap, pcap, 0);
    inner = 0;
    dec_r = dec_div(&dec_qt, dec_a, dec_b, scale_reg,
        area + qcap + pcap, rest, &inner);
    if (dec_r == BN_CAPACITY)
        return dec_set_need(need, qcap + pcap + inner);
    if (dec_r != BN_OK)
        return dec_r;
    dec_r = dec_mul(&dec_prod, &dec_qt, dec_b,
        imax(scale_reg + dec_b->scale, dec_a->scale),
        area + qcap + pcap, rest, &inner);
    if (dec_r == BN_CAPACITY)
        return dec_set_need(need, qcap + pcap + inner);
    if (dec_r != BN_OK)
        return dec_r;
    dec_r = dec_sub(dec_dst, dec_a, &dec_prod,
        area + qcap + pcap, rest, &inner);
    if (dec_r == BN_CAPACITY && inner > rest)
        return dec_set_need(need, qcap + pcap + inner);
    return dec_r;
}

int
dec_divmod(struct decnum *dec_q, struct decnum *dec_r,
    struct decnum *dec_a, struct decnum *dec_b,
    int scale_reg, uint32_t *area,
    int area_cap, int *need)
{
    struct decnum dec_qt;
    struct decnum dec_rt;
    int cap;
    int rest;
    int rc;
    int inner;
    if (!dec_valid(dec_q) || !dec_valid(dec_r) || dec_q == dec_r)
        return BN_INVALID;
    cap = dec_a->v.len + dec_b->v.len +
        (scale_reg + dec_a->scale + dec_b->scale) / 9 + 6;
    rest = 6 * (dec_a->v.len + dec_b->v.len) +
        (scale_reg + dec_a->scale + dec_b->scale) / 9 * 6 +
        96;
    if (area == NULL || area_cap < 2 * cap + rest)
        return dec_set_need(need, 2 * cap + rest);
    dec_init(&dec_qt, area, cap, 0);
    dec_init(&dec_rt, area + cap, cap, 0);
    inner = 0;
    rc = dec_div(&dec_qt, dec_a, dec_b, scale_reg,
        area + 2 * cap, rest, &inner);
    if (rc == BN_CAPACITY)
        return dec_set_need(need, 2 * cap + inner);
    if (rc != BN_OK)
        return rc;
    rc = dec_mod(&dec_rt, dec_a, dec_b, scale_reg,
        area + 2 * cap, rest, &inner);
    if (rc == BN_CAPACITY)
        return dec_set_need(need, 2 * cap + inner);
    if (rc != BN_OK)
        return rc;
    if (dec_q->v.cap < dec_qt.v.len)
        return dec_set_need(need, dec_qt.v.len);
    if (dec_r->v.cap < dec_rt.v.len)
        return dec_set_need(need, dec_rt.v.len);
    dec_copy(dec_q, &dec_qt, NULL);
    dec_copy(dec_r, &dec_rt, NULL);
    return BN_OK;
}

/* べき乗: 指数が非負なら scale は
 * min(dec_a*指数, max(scale, dec_a))、負なら scale
 * (POSIX bc Operations)。負の指数は
 * 正のべき乗の逆数を除算で得る。 */
int
dec_pow(struct decnum *dec_dst, struct decnum *dec_a,
    long exp, int scale_reg, uint32_t *area,
    int area_cap, int *need)
{
    struct decnum p;
    struct decnum dec_one;
    uint32_t one_limb[2];
    long e;
    int rs;
    int pcap;
    int rest;
    int dec_r;
    int inner;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || scale_reg < 0)
        return BN_INVALID;
    if (exp == 0)
        return dec_set_long(dec_dst, 1, need);
    e = exp < 0 ? -exp : exp;
    if (dec_a->scale > 0 && e > 100000000 / dec_a->scale)
        return dec_set_need(need, 100000001);
    if (dec_a->v.len > 0 && e > 100000000 / dec_a->v.len)
        return dec_set_need(need, 100000001);
    pcap = (int)(e * (dec_a->v.len + 1)) + 2;
    rest = bn_pow_work(dec_a->v.len, e);
    if (rest < 6 * pcap + 96)
        rest = 6 * pcap + 96;
    if (area == NULL || area_cap < pcap + rest)
        return dec_set_need(need, pcap + rest);
    dec_init(&p, area, pcap, 0);
    dec_r = bn_pow(&p.v, &dec_a->v, e, area + pcap, rest,
        &inner);
    if (dec_r != BN_OK)
        return dec_r;
    p.scale = (int)(dec_a->scale * e);
    if (exp > 0) {
        rs = imin(p.scale,
            imax(scale_reg, dec_a->scale));
        dec_r = bn_trunc10(&dec_dst->v, &p.v,
            p.scale - rs, need);
        if (dec_r == BN_OK)
            dec_dst->scale = rs;
        return dec_r;
    }
    dec_init(&dec_one, one_limb, 2, 0);
    dec_set_long(&dec_one, 1, NULL);
    dec_r = dec_div(dec_dst, &dec_one, &p, scale_reg,
        area + pcap, rest, &inner);
    if (dec_r == BN_CAPACITY && inner > rest)
        return dec_set_need(need, pcap + inner);
    return dec_r;
}

/* 平方根: scale は max(dec_a, scale)
 * (POSIX bc Operations)。整数平方根へ落とす:
 * sqrt(dec_a) の scale 桁は
 * isqrt(dec_a.v * 10^(2*scale-dec_a.scale))。 */
int
dec_sqrt(struct decnum *dec_dst, struct decnum *dec_a,
    int scale_reg, uint32_t *area,
    int area_cap, int *need)
{
    struct bigint dec_shifted;
    struct bigint dec_root;
    int rs;
    int e;
    int scap;
    int rcap;
    int rest;
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || scale_reg < 0)
        return BN_INVALID;
    if (dec_a->v.sign < 0)
        return BN_NEGATIVE;
    rs = imax(dec_a->scale, scale_reg);
    e = 2 * rs - dec_a->scale;
    scap = dec_a->v.len + e / 9 + 2;
    rcap = scap / 2 + 2;
    rest = bn_sqrt_work(scap);
    if (area == NULL ||
        area_cap < scap + rcap + rest)
        return dec_set_need(need, scap + rcap + rest);
    bn_init(&dec_shifted, area, scap);
    bn_init(&dec_root, area + scap, rcap);
    bn_shift10(&dec_shifted, &dec_a->v, e, NULL);
    bn_sqrt(&dec_root, &dec_shifted, area + scap + rcap,
        rest, NULL);
    dec_r = bn_copy(&dec_dst->v, &dec_root, need);
    if (dec_r == BN_OK)
        dec_dst->scale = rs;
    return dec_r;
}

int
dec_rescale(struct decnum *dec_dst, struct decnum *dec_a,
    int new_scale, uint32_t *area,
    int area_cap, int *need)
{
    int dec_r;
    if (!dec_valid(dec_dst) || !dec_valid(dec_a) || new_scale < 0)
        return BN_INVALID;
    /* 作業領域は使わないが、形は他の演算と
     * 揃える。矛盾した指定だけ弾く */
    if (area_cap < 0 || (area == NULL && area_cap > 0))
        return BN_INVALID;
    if (new_scale >= dec_a->scale)
        dec_r = bn_shift10(&dec_dst->v, &dec_a->v,
            new_scale - dec_a->scale, need);
    else
        dec_r = bn_trunc10(&dec_dst->v, &dec_a->v,
            dec_a->scale - new_scale, need);
    if (dec_r == BN_OK)
        dec_dst->scale = new_scale;
    return dec_r;
}

int
dec_to_long(struct decnum *dec_a, long *out,
    uint32_t *area, int area_cap, int *need)
{
    struct bigint dec_tmp;
    int cap;
    if (!dec_valid(dec_a) || out == NULL)
        return BN_INVALID;
    cap = dec_a->v.len + 1;
    if (area == NULL || area_cap < cap)
        return dec_set_need(need, cap);
    bn_init(&dec_tmp, area, cap);
    bn_trunc10(&dec_tmp, &dec_a->v, dec_a->scale, NULL);
    return bn_to_long(&dec_tmp, out);
}

static int
dec_digit_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* 数字列を基数 base の整数として読む。
 * 数字の値は基数以上でもそのまま使う。 */
static void
parse_digits(struct bigint *dec_dst, char *s,
    int start, int count, int base)
{
    int i;
    bn_zero(dec_dst);
    for (i = 0; i < count; i++) {
        bn_mul_small(dec_dst, dec_dst, base, NULL);
        bn_add_small(dec_dst, dec_dst,
            dec_digit_value(s[start + i]), NULL);
    }
}

/* 基数が10以外の読み取り (自前判断は
 * decnum.h)。整数部 I と小数部 F / base^k を
 * scale = 4k の10進小数へ直す。 */
/* info は sign / int_start / int_digits /
 * frac_start / frac_digits / base の順。
 * 引数の上限 (8個) に当たらないための形。 */
static int
parse_base(struct decnum *dec_dst, char *s, int *info,
    uint32_t *area, int area_cap, int *need)
{
    int sign;
    int int_start;
    int int_digits;
    int frac_start;
    int frac_digits;
    int base;
    sign = info[0];
    int_start = info[1];
    int_digits = info[2];
    frac_start = info[3];
    frac_digits = info[4];
    base = info[5];
    struct bigint dec_ipart;
    struct bigint dec_fpart;
    struct bigint dec_denom;
    struct bigint dec_tmp;
    struct bigint dec_result;
    int rs;
    int cap;
    int total;
    int i;
    int dec_r;
    rs = 4 * frac_digits;
    cap = int_digits + frac_digits + rs / 9 + 4;
    total = 10 * cap + 64;
    if (area == NULL || area_cap < total)
        return dec_set_need(need, total);
    bn_init(&dec_ipart, area, cap);
    bn_init(&dec_fpart, area + cap, cap);
    bn_init(&dec_denom, area + 2 * cap, cap);
    bn_init(&dec_tmp, area + 3 * cap, cap);
    bn_init(&dec_result, area + 4 * cap, cap);
    parse_digits(&dec_ipart, s, int_start, int_digits,
        base);
    parse_digits(&dec_fpart, s, frac_start,
        frac_digits, base);
    bn_set_long(&dec_denom, 1, NULL);
    for (i = 0; i < frac_digits; i++)
        bn_mul_small(&dec_denom, &dec_denom, base, NULL);
    /* dec_tmp = floor(F * 10^rs / base^k) */
    bn_shift10(&dec_tmp, &dec_fpart, rs, NULL);
    bn_divmod(&dec_tmp, NULL, &dec_tmp, &dec_denom,
        area + 5 * cap, area_cap - 5 * cap, NULL);
    bn_shift10(&dec_result, &dec_ipart, rs, NULL);
    bn_add(&dec_result, &dec_result, &dec_tmp, NULL);
    if (dec_result.len > 0)
        dec_result.sign = sign;
    dec_r = bn_copy(&dec_dst->v, &dec_result, need);
    if (dec_r == BN_OK)
        dec_dst->scale = rs;
    return dec_r;
}

int
dec_parse(struct decnum *dec_dst, char *s, int base,
    int *used, uint32_t *area, int area_cap,
    int *need)
{
    int i;
    int sign;
    int int_start;
    int int_digits;
    int frac_start;
    int frac_digits;
    if (!dec_valid(dec_dst) || s == NULL ||
        base < 2 || base > 16)
        return BN_INVALID;
    i = 0;
    sign = 1;
    if (s[i] == '_' || s[i] == '-') {
        sign = -1;
        i++;
    }
    int_start = i;
    while (dec_digit_value(s[i]) >= 0)
        i++;
    int_digits = i - int_start;
    frac_start = i;
    frac_digits = 0;
    if (s[i] == '.') {
        i++;
        frac_start = i;
        while (dec_digit_value(s[i]) >= 0)
            i++;
        frac_digits = i - frac_start;
    }
    if (int_digits + frac_digits == 0)
        return BN_FORMAT;
    if (used != NULL)
        *used = i;
    if (base == 10) {
        int bound;
        int total;
        total = int_digits + frac_digits;
        bound = total / 4 + 2;
        if (dec_dst->v.cap < bound)
            return dec_set_need(need, bound);
        bn_zero(&dec_dst->v);
        parse_digits(&dec_dst->v, s, int_start,
            int_digits, 10);
        if (frac_digits > 0) {
            int j;
            /* 小数部を続けて読む */
            for (j = 0; j < frac_digits; j++) {
                bn_mul_small(&dec_dst->v, &dec_dst->v,
                    10, NULL);
                bn_add_small(&dec_dst->v, &dec_dst->v,
                    dec_digit_value(
                        s[frac_start + j]), NULL);
            }
        }
        if (dec_dst->v.len > 0)
            dec_dst->v.sign = sign;
        dec_dst->scale = frac_digits;
        return BN_OK;
    }
    {
        int info[6];
        info[0] = sign;
        info[1] = int_start;
        info[2] = int_digits;
        info[3] = frac_start;
        info[4] = frac_digits;
        info[5] = base;
        return parse_base(dec_dst, s, info, area,
            area_cap, need);
    }
}

/* 桁の値を buf へ書く。基数17以上は10進の
 * グループ、それ以外は1文字。書いた文字数を
 * 返す。 */
static int
format_digit(char *buf, int pos, int digit,
    int base)
{
    if (base <= 16) {
        buf[pos] = (char)(digit < 10
            ? '0' + digit : 'A' + digit - 10);
        return pos + 1;
    }
    if (digit >= 10)
        buf[pos++] = (char)('0' + digit / 10);
    buf[pos++] = (char)('0' + digit % 10);
    return pos;
}

int
dec_format(struct decnum *dec_a, char *buf, int cap,
    int base, uint32_t *area, int area_cap,
    int *need)
{
    struct bigint dec_intpart;
    struct bigint dec_frac;
    struct bigint dec_denom;
    struct bigint dec_tmp;
    uint32_t *digits;
    int bound;
    int tcap;
    int total;
    int ndig;
    int nfrac;
    int i;
    int pos;
    if (!dec_valid(dec_a) || buf == NULL ||
        base < 2 || base > 99)
        return BN_INVALID;
    bound = (bn_digits10(&dec_a->v) + dec_a->scale + 2) *
        4 + 8;
    if (cap < bound)
        return dec_set_need(need, bound);
    tcap = dec_a->v.len + dec_a->scale / 9 + 4;
    total = 4 * tcap + 2 * bound + 16;
    if (area == NULL || area_cap < total)
        return dec_set_need(need, total);
    bn_init(&dec_intpart, area, tcap);
    bn_init(&dec_frac, area + tcap, tcap);
    bn_init(&dec_denom, area + 2 * tcap, tcap);
    bn_init(&dec_tmp, area + 3 * tcap, tcap);
    digits = area + 4 * tcap;
    bn_trunc10(&dec_intpart, &dec_a->v, dec_a->scale, NULL);
    if (dec_intpart.sign < 0)
        dec_intpart.sign = 1;
    bn_set_long(&dec_denom, 1, NULL);
    bn_shift10(&dec_denom, &dec_denom, dec_a->scale, NULL);
    bn_mul(&dec_tmp, &dec_intpart, &dec_denom, digits,
        bound, NULL);
    bn_copy(&dec_frac, &dec_a->v, NULL);
    if (dec_frac.sign < 0)
        dec_frac.sign = 1;
    bn_sub(&dec_frac, &dec_frac, &dec_tmp, NULL);
    /* 整数部の桁を下位から集める */
    ndig = 0;
    while (dec_intpart.len > 0) {
        long rem;
        bn_divmod_small(&dec_intpart, &dec_intpart, base,
            &rem, NULL);
        digits[ndig++] = (uint32_t)rem;
    }
    /* 小数部の桁を上位から集める */
    nfrac = 0;
    for (i = 0; i < dec_a->scale; i++) {
        long digit;
        bn_mul_small(&dec_frac, &dec_frac, base, NULL);
        bn_trunc10(&dec_tmp, &dec_frac, dec_a->scale, NULL);
        bn_to_long(&dec_tmp, &digit);
        bn_mul_small(&dec_tmp, &dec_denom, digit, NULL);
        bn_sub(&dec_frac, &dec_frac, &dec_tmp, NULL);
        digits[bound + nfrac++] =
            (uint32_t)digit;
    }
    pos = 0;
    if (dec_a->v.sign < 0)
        buf[pos++] = '-';
    if (ndig == 0 && dec_a->scale == 0) {
        buf[pos++] = '0';
    }
    for (i = ndig - 1; i >= 0; i--) {
        if (base > 16 && i != ndig - 1)
            buf[pos++] = ' ';
        pos = format_digit(buf, pos,
            (int)digits[i], base);
    }
    if (dec_a->scale > 0) {
        buf[pos++] = '.';
        for (i = 0; i < nfrac; i++) {
            if (base > 16 && i != 0)
                buf[pos++] = ' ';
            pos = format_digit(buf, pos,
                (int)digits[bound + i], base);
        }
    }
    buf[pos] = 0;
    return BN_OK;
}
