/* bignum.c -- 符号付き多倍長整数の核 (下層)
 *
 * 参照仕様と約束は bignum.h を参照。算法は
 * 教科書的な筆算、正規化つき筆算除算、
 * Newton 法による平方根で、クリーンルームで
 * 自作した。既存実装のソースは参照していない。
 * 対応テスト: BN-01 から BN-24。
 */
#include <bignum.h>

static int
set_need(int *need, int v)
{
    if (need != NULL)
        *need = v;
    return BN_CAPACITY;
}

static void
normalize(struct bigint *a)
{
    while (a->len > 0 && a->limb[a->len - 1] == 0)
        a->len--;
    if (a->len == 0)
        a->sign = 0;
}

static int
valid(struct bigint *a)
{
    if (a == NULL)
        return 0;
    if (a->cap < 0 || a->len < 0 ||
        a->len > a->cap)
        return 0;
    if (a->cap > 0 && a->limb == NULL)
        return 0;
    if (a->sign < -1 || a->sign > 1)
        return 0;
    return 1;
}

int
bn_init(struct bigint *a, uint32_t *limb, int cap)
{
    if (a == NULL || cap < 0 ||
        (cap > 0 && limb == NULL))
        return BN_INVALID;
    a->sign = 0;
    a->len = 0;
    a->cap = cap;
    a->limb = limb;
    return BN_OK;
}

void
bn_zero(struct bigint *a)
{
    if (a != NULL) {
        a->sign = 0;
        a->len = 0;
    }
}

int
bn_is_zero(struct bigint *a)
{
    return a == NULL || a->len == 0;
}

int
bn_copy(struct bigint *dst, struct bigint *src,
    int *need)
{
    int i;
    uint32_t *dl;
    uint32_t *sl;
    if (!valid(dst) || !valid(src))
        return BN_INVALID;
    if (dst->cap < src->len)
        return set_need(need, src->len);
    dl = dst->limb;
    sl = src->limb;
    for (i = 0; i < src->len; i++)
        dl[i] = sl[i];
    dst->len = src->len;
    dst->sign = src->sign;
    normalize(dst);
    return BN_OK;
}

int
bn_set_long(struct bigint *dst, long v, int *need)
{
    unsigned long u;
    int len;
    int i;
    if (!valid(dst))
        return BN_INVALID;
    if (v == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    u = v < 0 ? (unsigned long)(-(v + 1)) + 1
              : (unsigned long)v;
    len = 0;
    while (u > 0) {
        len++;
        u = u / BN_BASE;
    }
    if (dst->cap < len)
        return set_need(need, len);
    u = v < 0 ? (unsigned long)(-(v + 1)) + 1
              : (unsigned long)v;
    {
        uint32_t *dl;
        dl = dst->limb;
        for (i = 0; i < len; i++) {
            dl[i] = (uint32_t)(u % BN_BASE);
            u = u / BN_BASE;
        }
    }
    dst->len = len;
    dst->sign = v < 0 ? -1 : 1;
    return BN_OK;
}

int
bn_to_long(struct bigint *a, long *out)
{
    unsigned long u;
    unsigned long limit;
    int i;
    if (!valid(a) || out == NULL)
        return BN_INVALID;
    limit = ((unsigned long)-1) / 2;
    if (a->sign < 0)
        limit = limit + 1;
    u = 0;
    for (i = a->len - 1; i >= 0; i--) {
        if (u > (limit - a->limb[i]) / BN_BASE)
            return BN_CAPACITY;
        u = u * BN_BASE + a->limb[i];
    }
    if (a->sign < 0) {
        if (u == limit)
            *out = -(long)(((unsigned long)-1) / 2) - 1;
        else
            *out = -(long)u;
    } else {
        *out = (long)u;
    }
    return BN_OK;
}

int
bn_cmp_abs(struct bigint *a, struct bigint *b)
{
    int i;
    if (a->len != b->len)
        return a->len > b->len ? 1 : -1;
    for (i = a->len - 1; i >= 0; i--) {
        if (a->limb[i] != b->limb[i])
            return a->limb[i] > b->limb[i] ? 1 : -1;
    }
    return 0;
}

int
bn_cmp(struct bigint *a, struct bigint *b)
{
    int c;
    if (a->sign != b->sign)
        return a->sign > b->sign ? 1 : -1;
    if (a->sign == 0)
        return 0;
    c = bn_cmp_abs(a, b);
    return a->sign > 0 ? c : -c;
}

int
bn_neg(struct bigint *dst, struct bigint *a,
    int *need)
{
    int r;
    r = bn_copy(dst, a, need);
    if (r == BN_OK)
        dst->sign = -dst->sign;
    return r;
}

int
bn_abs(struct bigint *dst, struct bigint *a,
    int *need)
{
    int r;
    r = bn_copy(dst, a, need);
    if (r == BN_OK && dst->sign < 0)
        dst->sign = 1;
    return r;
}

int
bn_digits10(struct bigint *a)
{
    uint32_t top;
    int d;
    if (a == NULL || a->len == 0)
        return 1;
    top = a->limb[a->len - 1];
    d = (a->len - 1) * 9;
    while (top > 0) {
        d++;
        top = top / 10;
    }
    return d;
}

/* 絶対値の加算結果のリム数 (書かずに数える)。
 * 容量確認を書き換え前に済ませるため。 */
static int
add_abs_len(struct bigint *a, struct bigint *b)
{
    int n;
    int i;
    unsigned long carry;
    n = a->len > b->len ? a->len : b->len;
    carry = 0;
    for (i = 0; i < n; i++) {
        unsigned long cur;
        cur = carry;
        if (i < a->len)
            cur += a->limb[i];
        if (i < b->len)
            cur += b->limb[i];
        carry = cur >= BN_BASE ? 1 : 0;
    }
    return n + (int)carry;
}

/* |a| >= |b| の絶対値の減算結果のリム数。 */
static int
sub_abs_len(struct bigint *a, struct bigint *b)
{
    int i;
    int len;
    long borrow;
    borrow = 0;
    len = 0;
    for (i = 0; i < a->len; i++) {
        long cur;
        cur = (long)a->limb[i] - borrow;
        if (i < b->len)
            cur -= (long)b->limb[i];
        if (cur < 0) {
            cur += BN_BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        if (cur != 0)
            len = i + 1;
    }
    return len;
}

/* 絶対値の加算。dst は a / b と重なってよい
 * (下位から読み、読んだ後に書くため)。 */
static void
add_abs(struct bigint *dst, struct bigint *a,
    struct bigint *b, int sign)
{
    int n;
    int i;
    unsigned long carry;
    uint32_t *dl;
    dl = dst->limb;
    n = a->len > b->len ? a->len : b->len;
    carry = 0;
    for (i = 0; i < n; i++) {
        unsigned long cur;
        cur = carry;
        if (i < a->len)
            cur += a->limb[i];
        if (i < b->len)
            cur += b->limb[i];
        if (cur >= BN_BASE) {
            cur -= BN_BASE;
            carry = 1;
        } else {
            carry = 0;
        }
        dl[i] = (uint32_t)cur;
    }
    if (carry != 0)
        dl[n++] = 1;
    dst->len = n;
    dst->sign = sign;
    normalize(dst);
}

/* |a| >= |b| の絶対値の減算。重なり可。 */
static void
sub_abs(struct bigint *dst, struct bigint *a,
    struct bigint *b, int sign)
{
    int i;
    long borrow;
    uint32_t *dl;
    dl = dst->limb;
    borrow = 0;
    for (i = 0; i < a->len; i++) {
        long cur;
        cur = (long)a->limb[i] - borrow;
        if (i < b->len)
            cur -= (long)b->limb[i];
        if (cur < 0) {
            cur += BN_BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        dl[i] = (uint32_t)cur;
    }
    dst->len = a->len;
    dst->sign = sign;
    normalize(dst);
}

int
bn_add(struct bigint *dst, struct bigint *a,
    struct bigint *b, int *need)
{
    int c;
    int len;
    if (!valid(dst) || !valid(a) || !valid(b))
        return BN_INVALID;
    if (a->sign == 0)
        return bn_copy(dst, b, need);
    if (b->sign == 0)
        return bn_copy(dst, a, need);
    if (a->sign == b->sign) {
        len = add_abs_len(a, b);
        if (dst->cap < len)
            return set_need(need, len);
        add_abs(dst, a, b, a->sign);
        return BN_OK;
    }
    c = bn_cmp_abs(a, b);
    if (c == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    if (c > 0) {
        len = sub_abs_len(a, b);
        if (dst->cap < len)
            return set_need(need, len);
        sub_abs(dst, a, b, a->sign);
    } else {
        len = sub_abs_len(b, a);
        if (dst->cap < len)
            return set_need(need, len);
        sub_abs(dst, b, a, b->sign);
    }
    return BN_OK;
}

int
bn_sub(struct bigint *dst, struct bigint *a,
    struct bigint *b, int *need)
{
    struct bigint nb;
    if (!valid(b))
        return BN_INVALID;
    nb.sign = -b->sign;
    nb.len = b->len;
    nb.cap = b->cap;
    nb.limb = b->limb;
    return bn_add(dst, a, &nb, need);
}

/* 筆算の乗算。area は a->len + b->len リム。
 * リム同士の積 (10^9-1)^2 に繰り上がりを
 * 足しても 64 ビットに収まる。積は先に
 * 計算してから足す (uint32 の項から始まる
 * 式に積を混ぜると iwac の生成コードで
 * 32ビットに落ちることを実測した)。 */
int
bn_mul(struct bigint *dst, struct bigint *a,
    struct bigint *b, uint32_t *area,
    int area_cap, int *need)
{
    struct bigint tmp;
    int n;
    int i;
    int j;
    if (!valid(dst) || !valid(a) || !valid(b))
        return BN_INVALID;
    if (a->len == 0 || b->len == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    n = a->len + b->len;
    if (area == NULL || area_cap < n)
        return set_need(need, n);
    for (i = 0; i < n; i++)
        area[i] = 0;
    for (i = 0; i < a->len; i++) {
        unsigned long mul_carry;
        mul_carry = 0;
        for (j = 0; j < b->len; j++) {
            unsigned long mul_cur;
            unsigned long mul_av;
            unsigned long mul_bv;
            mul_av = a->limb[i];
            mul_bv = b->limb[j];
            mul_cur = mul_av * mul_bv;
            mul_cur = mul_cur + area[i + j] +
                mul_carry;
            area[i + j] =
                (uint32_t)(mul_cur % BN_BASE);
            mul_carry = mul_cur / BN_BASE;
        }
        area[i + b->len] =
            (uint32_t)(area[i + b->len] + mul_carry);
    }
    tmp.sign = a->sign * b->sign;
    tmp.len = n;
    tmp.cap = n;
    tmp.limb = area;
    normalize(&tmp);
    return bn_copy(dst, &tmp, need);
}

int
bn_mul_small(struct bigint *dst, struct bigint *a,
    long m, int *need)
{
    unsigned long um;
    unsigned long carry;
    int i;
    int len;
    if (!valid(dst) || !valid(a))
        return BN_INVALID;
    if (m > BN_BASE || m < -BN_BASE)
        return BN_INVALID;
    if (a->len == 0 || m == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    um = m < 0 ? (unsigned long)(-m)
               : (unsigned long)m;
    /* 結果のリム数を書かずに数える */
    carry = 0;
    len = a->len;
    for (i = 0; i < a->len; i++) {
        unsigned long cur;
        cur = a->limb[i];
        cur = cur * um + carry;
        carry = cur / BN_BASE;
    }
    while (carry > 0) {
        len++;
        carry = carry / BN_BASE;
    }
    if (dst->cap < len)
        return set_need(need, len);
    carry = 0;
    {
        uint32_t *dl;
        dl = dst->limb;
        for (i = 0; i < a->len; i++) {
            unsigned long cur;
            cur = a->limb[i];
            cur = cur * um + carry;
            dl[i] = (uint32_t)(cur % BN_BASE);
            carry = cur / BN_BASE;
        }
        dst->len = a->len;
        while (carry > 0) {
            dl[dst->len] =
                (uint32_t)(carry % BN_BASE);
            dst->len++;
            carry = carry / BN_BASE;
        }
    }
    dst->sign = a->sign * (m < 0 ? -1 : 1);
    normalize(dst);
    return BN_OK;
}

int
bn_add_small(struct bigint *dst, struct bigint *a,
    long v, int *need)
{
    uint32_t limb[3];
    struct bigint t;
    int r;
    bn_init(&t, limb, 3);
    r = bn_set_long(&t, v, NULL);
    if (r != BN_OK)
        return r;
    return bn_add(dst, a, &t, need);
}

int
bn_divmod_small(struct bigint *q, struct bigint *a,
    long d, long *rem, int *need)
{
    unsigned long ud;
    unsigned long r;
    int i;
    int len;
    if (!valid(a) || (q != NULL && !valid(q)))
        return BN_INVALID;
    if (d == 0)
        return BN_DIV_ZERO;
    if (d > BN_BASE || d < -BN_BASE)
        return BN_INVALID;
    ud = d < 0 ? (unsigned long)(-d)
               : (unsigned long)d;
    /* 商のリム数を書かずに数える */
    r = 0;
    len = 0;
    for (i = a->len - 1; i >= 0; i--) {
        unsigned long cur;
        cur = r * BN_BASE + a->limb[i];
        if (cur / ud != 0 && len == 0)
            len = i + 1;
        r = cur % ud;
    }
    if (q != NULL && q->cap < len)
        return set_need(need, len);
    if (rem != NULL)
        *rem = a->sign < 0 ? -(long)r : (long)r;
    if (q == NULL)
        return BN_OK;
    r = 0;
    {
        uint32_t *ql;
        ql = q->limb;
        for (i = a->len - 1; i >= 0; i--) {
            unsigned long cur;
            cur = r * BN_BASE + a->limb[i];
            if (i < len)
                ql[i] = (uint32_t)(cur / ud);
            r = cur % ud;
        }
    }
    q->len = len;
    q->sign = len == 0 ? 0
        : a->sign * (d < 0 ? -1 : 1);
    normalize(q);
    return BN_OK;
}

static long
pow10_small(int k)
{
    long v;
    v = 1;
    while (k > 0) {
        v = v * 10;
        k--;
    }
    return v;
}

int
bn_shift10(struct bigint *dst, struct bigint *a,
    int k, int *need)
{
    int limbs;
    int i;
    int len;
    unsigned long carry;
    long mul;
    if (!valid(dst) || !valid(a) || k < 0)
        return BN_INVALID;
    if (a->len == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    limbs = k / 9;
    mul = pow10_small(k % 9);
    /* 結果のリム数を書かずに数える */
    carry = 0;
    len = a->len + limbs;
    for (i = 0; i < a->len; i++) {
        unsigned long cur;
        cur = a->limb[i];
        cur = cur * (unsigned long)mul + carry;
        carry = cur / BN_BASE;
    }
    if (carry > 0)
        len++;
    if (dst->cap < len)
        return set_need(need, len);
    /* リム移動は上位から書くので重なってもよい。
     * その後の小さい数との乗算は同じ位置の
     * 読み書きで済む。 */
    {
        uint32_t *dl;
        dl = dst->limb;
        for (i = a->len - 1; i >= 0; i--)
            dl[i + limbs] = a->limb[i];
        for (i = 0; i < limbs; i++)
            dl[i] = 0;
    }
    dst->len = a->len + limbs;
    dst->sign = a->sign;
    if (mul > 1)
        return bn_mul_small(dst, dst, mul, need);
    normalize(dst);
    return BN_OK;
}

int
bn_trunc10(struct bigint *dst, struct bigint *a,
    int k, int *need)
{
    int limbs;
    int i;
    long div;
    struct bigint tmp;
    if (!valid(dst) || !valid(a) || k < 0)
        return BN_INVALID;
    if (a->len == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    limbs = k / 9;
    if (limbs >= a->len) {
        bn_zero(dst);
        return BN_OK;
    }
    div = pow10_small(k % 9);
    tmp.sign = a->sign;
    tmp.len = a->len - limbs;
    tmp.cap = tmp.len;
    tmp.limb = a->limb + limbs;
    /* 容量は上限 (tmp.len) で確認する。実際の
     * 長さはこれより1小さいことがある。 */
    if (dst->cap < tmp.len)
        return set_need(need, tmp.len);
    {
        uint32_t *dl;
        dl = dst->limb;
        for (i = 0; i < tmp.len; i++)
            dl[i] = tmp.limb[i];
    }
    dst->len = tmp.len;
    dst->sign = a->sign;
    normalize(dst);
    if (div > 1)
        return bn_divmod_small(dst, dst, div,
            NULL, need);
    return BN_OK;
}

/* 正規化つき筆算除算 (絶対値)。除数の最上位
 * リムが基数の半分以上になるよう両辺へ小さい
 * 数 d を掛け、商リムを上位2リムから見積もって
 * 補正する古典的な形。area は u と v の置き場
 * (a->len + b->len + 3 リムあれば足りる)。 */
static int
divmod_abs(struct bigint *qt, struct bigint *rt,
    struct bigint *a, struct bigint *b,
    uint32_t *area, int area_cap)
{
    uint32_t *u;
    uint32_t *v;
    int n;
    int m;
    int i;
    int j;
    unsigned long d;
    struct bigint ua;
    struct bigint vb;
    struct bigint ut;
    struct bigint vt;
    uint32_t *ql;
    unsigned long qhat;
    unsigned long rhat;
    unsigned long num;
    unsigned long prod;
    unsigned long carry;
    unsigned long cur;
    long borrow;
    long t;
    n = b->len;
    m = a->len - n;
    if (area_cap < a->len + n + 3)
        return BN_CAPACITY;
    u = area;
    v = area + a->len + 2;
    d = BN_BASE / ((unsigned long)b->limb[n - 1] + 1);
    ua.sign = 1;
    ua.len = a->len;
    ua.cap = a->cap;
    ua.limb = a->limb;
    vb.sign = 1;
    vb.len = b->len;
    vb.cap = b->cap;
    vb.limb = b->limb;
    {
        bn_init(&ut, u, a->len + 2);
        bn_init(&vt, v, n + 1);
        bn_mul_small(&ut, &ua, (long)d, NULL);
        bn_mul_small(&vt, &vb, (long)d, NULL);
        /* ut.len は a->len か a->len+1。
         * 上位にゼロを置いて長さを揃える */
        for (i = ut.len; i < a->len + 1; i++)
            u[i] = 0;
    }
    {
        ql = qt->limb;
        for (i = 0; i <= m; i++)
            ql[i] = 0;
    }
    qt->len = m + 1;
    qt->sign = 1;
    for (j = m; j >= 0; j--) {
        num = u[j + n];
        num = num * BN_BASE + u[j + n - 1];
        qhat = num / v[n - 1];
        rhat = num % v[n - 1];
        while (qhat >= BN_BASE ||
            qhat * v[n - 2] >
                BN_BASE * rhat + u[j + n - 2]) {
            qhat--;
            rhat += v[n - 1];
            if (rhat >= BN_BASE)
                break;
        }
        /* u[j..j+n] から qhat * v を引く */
        {
            borrow = 0;
            for (i = 0; i < n; i++) {
                prod = qhat * v[i];
                t = (long)u[j + i] - borrow -
                    (long)(prod % BN_BASE);
                borrow = (long)(prod / BN_BASE);
                while (t < 0) {
                    t += BN_BASE;
                    borrow++;
                }
                u[j + i] = (uint32_t)t;
            }
            {
                t = (long)u[j + n] - borrow;
                if (t < 0) {
                    /* 見積もりが1大きかった。
                     * v を足し戻す */
                    qhat--;
                    carry = 0;
                    for (i = 0; i < n; i++) {
                        cur = u[j + i];
                        cur = cur +
                            v[i] + carry;
                        if (cur >= BN_BASE) {
                            cur -= BN_BASE;
                            carry = 1;
                        } else {
                            carry = 0;
                        }
                        u[j + i] = (uint32_t)cur;
                    }
                    u[j + n] = (uint32_t)
                        (t + BN_BASE + (long)carry);
                } else {
                    u[j + n] = (uint32_t)t;
                }
            }
        }
        ql = qt->limb;
        ql[j] = (uint32_t)qhat;
    }
    normalize(qt);
    /* 剰余は u の下位 n リムを d で割ったもの */
    {
        bn_init(&ut, u, n);
        ut.len = n;
        ut.sign = 1;
        normalize(&ut);
        bn_divmod_small(rt, &ut, (long)d, NULL,
            NULL);
        if (rt->len > 0)
            rt->sign = 1;
    }
    return BN_OK;
}

int
bn_divmod_work(int a_len, int b_len)
{
    /* u (a_len+2) + v (b_len+1) + 商 (a_len+1)
     * + 剰余 (b_len+1) の上限 */
    if (a_len < 0)
        a_len = 0;
    if (b_len < 0)
        b_len = 0;
    return 2 * a_len + 2 * b_len + 5;
}

/* 絶対値の除算。商と剰余を area の中の
 * 一時領域へ作り、最後に出力先へ写すので
 * 出力先と入力が重なってもよい。 */
int
bn_divmod(struct bigint *q, struct bigint *r,
    struct bigint *a, struct bigint *b,
    uint32_t *area, int area_cap, int *need)
{
    struct bigint qt;
    struct bigint rt;
    struct bigint aa;
    long rem;
    int rc;
    int need_work;
    if (!valid(a) || !valid(b) ||
        (q != NULL && !valid(q)) ||
        (r != NULL && !valid(r)) ||
        (q == NULL && r == NULL) || q == r)
        return BN_INVALID;
    if (b->len == 0)
        return BN_DIV_ZERO;
    need_work = bn_divmod_work(a->len, b->len);
    if (area == NULL || area_cap < need_work)
        return set_need(need, need_work);
    bn_init(&qt, area, a->len + 1);
    bn_init(&rt, area + a->len + 1, b->len + 1);
    if (bn_cmp_abs(a, b) < 0) {
        bn_zero(&qt);
        bn_copy(&rt, a, NULL);
        if (rt.sign != 0)
            rt.sign = a->sign;
    } else if (b->len == 1) {
        aa.sign = 1;
        aa.len = a->len;
        aa.cap = a->cap;
        aa.limb = a->limb;
        bn_divmod_small(&qt, &aa, (long)b->limb[0],
            &rem, NULL);
        bn_set_long(&rt, rem, NULL);
        if (qt.len > 0)
            qt.sign = a->sign * b->sign;
        if (rt.len > 0)
            rt.sign = a->sign;
    } else {
        rc = divmod_abs(&qt, &rt, a, b,
            area + a->len + b->len + 2,
            area_cap - a->len - b->len - 2);
        if (rc != BN_OK)
            return rc;
        if (qt.len > 0)
            qt.sign = a->sign * b->sign;
        if (rt.len > 0)
            rt.sign = a->sign;
    }
    if (q != NULL && q->cap < qt.len)
        return set_need(need, qt.len);
    if (r != NULL && r->cap < rt.len)
        return set_need(need, rt.len);
    if (q != NULL)
        bn_copy(q, &qt, NULL);
    if (r != NULL)
        bn_copy(r, &rt, NULL);
    return BN_OK;
}

int
bn_pow_work(int a_len, long exp)
{
    long bound;
    if (a_len <= 0 || exp <= 0)
        return 4;
    bound = exp * a_len + 1;
    if (bound > 100000000)
        return 400000000;
    return (int)(4 * bound + 8);
}

/* 二進法で繰り返し二乗する。作業領域は
 * 結果・底・乗算用の一時領域に分ける。 */
int
bn_pow(struct bigint *dst, struct bigint *a,
    long exp, uint32_t *area, int area_cap,
    int *need)
{
    struct bigint result;
    struct bigint base;
    struct bigint tmp;
    int bound;
    int need_work;
    long e;
    if (!valid(dst) || !valid(a))
        return BN_INVALID;
    if (exp < 0)
        return BN_INVALID;
    if (exp == 0)
        return bn_set_long(dst, 1, need);
    if (a->len == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    if (a->len == 1 && a->limb[0] == 1) {
        long v;
        v = (a->sign < 0 && (exp % 2) != 0)
            ? -1 : 1;
        return bn_set_long(dst, v, need);
    }
    if (exp > 100000000 / a->len)
        return set_need(need, 100000001);
    bound = (int)(exp * a->len + 1);
    need_work = 4 * bound + 8;
    if (area == NULL || area_cap < need_work)
        return set_need(need, need_work);
    bn_init(&result, area, bound);
    bn_init(&base, area + bound, bound);
    bn_init(&tmp, area + 2 * bound, bound);
    bn_set_long(&result, 1, NULL);
    bn_copy(&base, a, NULL);
    e = exp;
    while (e > 0) {
        if ((e % 2) != 0) {
            bn_mul(&tmp, &result, &base,
                area + 3 * bound, bound + 8, NULL);
            bn_copy(&result, &tmp, NULL);
        }
        e = e / 2;
        if (e > 0) {
            bn_mul(&tmp, &base, &base,
                area + 3 * bound, bound + 8, NULL);
            bn_copy(&base, &tmp, NULL);
        }
    }
    return bn_copy(dst, &result, need);
}

int
bn_sqrt_work(int a_len)
{
    if (a_len < 0)
        a_len = 0;
    return 6 * a_len + 32;
}

/* Newton 法: x' = (x + a/x) / 2 を、増えなく
 * なるまで繰り返す。初期値は桁数から決める
 * 10 の冪で、真の平方根以上に置く。 */
int
bn_sqrt(struct bigint *dst, struct bigint *a,
    uint32_t *area, int area_cap, int *need)
{
    struct bigint x;
    struct bigint y;
    struct bigint q;
    struct bigint sum;
    int s;
    int need_work;
    int digits;
    if (!valid(dst) || !valid(a))
        return BN_INVALID;
    if (a->sign < 0)
        return BN_NEGATIVE;
    if (a->len == 0) {
        bn_zero(dst);
        return BN_OK;
    }
    need_work = bn_sqrt_work(a->len);
    if (area == NULL || area_cap < need_work)
        return set_need(need, need_work);
    s = a->len / 2 + 2;
    bn_init(&x, area, s);
    bn_init(&y, area + s, s);
    bn_init(&q, area + 2 * s, a->len + 2);
    bn_init(&sum, area + 2 * s + a->len + 2, s + 1);
    digits = bn_digits10(a);
    bn_set_long(&x, 1, NULL);
    bn_shift10(&x, &x, (digits + 1) / 2, NULL);
    for (;;) {
        bn_divmod(&q, NULL, a, &x,
            area + 3 * s + a->len + 3,
            area_cap - 3 * s - a->len - 3, NULL);
        bn_add(&sum, &x, &q, NULL);
        bn_divmod_small(&y, &sum, 2, NULL, NULL);
        if (bn_cmp(&y, &x) >= 0)
            break;
        bn_copy(&x, &y, NULL);
    }
    return bn_copy(dst, &x, need);
}

static int
digit_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 10;
    return -1;
}

int
bn_from_string(struct bigint *dst, char *s,
    int base, int *used, int *need)
{
    int i;
    int sign;
    int digits;
    int bound;
    if (!valid(dst) || s == NULL ||
        base < 2 || base > 36)
        return BN_INVALID;
    i = 0;
    sign = 1;
    if (s[i] == '-' || s[i] == '+') {
        if (s[i] == '-')
            sign = -1;
        i++;
    }
    digits = 0;
    while (digit_value(s[i + digits]) >= 0 &&
        digit_value(s[i + digits]) < base)
        digits++;
    if (digits == 0)
        return BN_FORMAT;
    /* 36^4 < 10^9 なので4桁で1リムに収まる
     * 上限。実際の長さはこれより小さいことが
     * ある。 */
    bound = digits / 4 + 2;
    if (dst->cap < bound)
        return set_need(need, bound);
    bn_zero(dst);
    for (i = i; digits > 0; i++, digits--) {
        bn_mul_small(dst, dst, base, NULL);
        bn_add_small(dst, dst,
            digit_value(s[i]), NULL);
    }
    if (dst->len > 0)
        dst->sign = sign;
    if (used != NULL)
        *used = i;
    return BN_OK;
}

int
bn_to_string(struct bigint *a, char *buf,
    int cap, int base, uint32_t *area,
    int area_cap, int *need)
{
    struct bigint tmp;
    int bound;
    int n;
    int i;
    if (!valid(a) || buf == NULL ||
        base < 2 || base > 36)
        return BN_INVALID;
    if (a->len > 0 &&
        (area == NULL || area_cap < a->len))
        return set_need(need, a->len);
    /* 1リムは30ビット未満なので、2進でも
     * 30文字あれば足りる上限 */
    bound = a->len * 30 + 3;
    if (cap < bound)
        return set_need(need, bound);
    if (a->len == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return BN_OK;
    }
    bn_init(&tmp, area, a->len);
    bn_copy(&tmp, a, NULL);
    tmp.sign = 1;
    n = 0;
    while (tmp.len > 0) {
        long rem;
        bn_divmod_small(&tmp, &tmp, base, &rem,
            NULL);
        buf[n++] = (char)(rem < 10
            ? '0' + rem : 'A' + rem - 10);
    }
    if (a->sign < 0)
        buf[n++] = '-';
    buf[n] = 0;
    for (i = 0; i < n / 2; i++) {
        char t;
        t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    return BN_OK;
}
