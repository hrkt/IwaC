/* fmt_float.c -- printf の浮動小数点変換の核
 * (設計は doc/printf-float.md)
 *
 * double の正確な10進展開の桁列を作る。
 * 値は仮数 m と指数 e2 で m * 2^e2 と書ける。
 * e2 >= 0 なら m に 2^e2 を掛けた整数が
 * そのまま10進展開で、e2 < 0 なら
 * m * 5^(-e2) を作って 10^(-e2) で割る形に
 * 直す。どちらも固定長多倍長 (基数 10^9) に
 * 小さい数を掛けるだけで済み、除算は要らない。
 * 展開は必ず終わるので、桁列は正確で、
 * 丸めは呼び側が桁列に対して行う。
 *
 * 出力の約束 (10進):
 *   digs[0] '.' digs[1..] * 10^exp10 が値。
 *   先頭と末尾の 0 は取り除いてある。
 *   ゼロは digs="0", ndig=1, exp10=0。
 * 出力の約束 (16進):
 *   digs[0] '.' digs[1..] * 2^exp2 が値。
 *   digs は小文字の16進数字。非正規数は
 *   digs[0]='0'、exp2=-1022。
 * 戻り値: 0 有限、1 無限大、2 非数。
 * sign には符号ビット (0/1) が入る。
 *
 * 例: 0.1 は m = 7205759403792794、e2 = -56。
 * m * 5^56 の桁列は
 * 10000000000000000555111512312578270211...625
 * で exp10 = -1。呼び側が精度に合わせて
 * この桁列を丸める (最近接偶数) ので、
 * %.20f は 0.10000000000000000555 になる。
 *
 * 多倍長の大きさ: e2 最大で整数は309桁、
 * e2 最小で m * 5^1074 は約767桁。
 * limb 128個は1152桁分で足りる。
 * 基数 10^9 は、10進桁列への展開が
 * limb ごとに9桁出すだけで済み、
 * limb * 5^12 + 繰り上がりが64ビットに
 * 収まるための選択。
 */

#define NLIMB 128
#define LIMB_BASE 1000000000

static unsigned int limbs[NLIMB];
static int nlimb;

/* 多倍長に小さい数を掛ける */
static void
limb_mul(unsigned long mul)
{
    unsigned long carry;
    int i;
    carry = 0;
    for (i = 0; i < nlimb; i++) {
        unsigned long cur;
        cur = limbs[i] * mul + carry;
        limbs[i] = cur % LIMB_BASE;
        carry = cur / LIMB_BASE;
    }
    while (carry > 0) {
        limbs[nlimb] = carry % LIMB_BASE;
        nlimb = nlimb + 1;
        carry = carry / LIMB_BASE;
    }
}

/* 多倍長を10進の桁列へ。戻り値は桁数 */
static int
limb_digits(char *digs)
{
    int n;
    int i;
    int j;
    char rev[800];
    int rn;
    rn = 0;
    for (i = 0; i < nlimb; i++) {
        unsigned int v;
        v = limbs[i];
        for (j = 0; j < 9; j++) {
            rev[rn] = '0' + (v % 10);
            rn = rn + 1;
            v = v / 10;
        }
    }
    while (rn > 1 && rev[rn - 1] == '0')
        rn = rn - 1;
    n = 0;
    while (rn > 0) {
        rn = rn - 1;
        digs[n] = rev[rn];
        n = n + 1;
    }
    digs[n] = 0;
    return n;
}

/* ビット列を取り出す。符号・指数部・仮数部 */
static int
split_bits(double v, int *sign, int *efield,
           unsigned long *frac)
{
    unsigned long bits;
    bits = *(unsigned long *)&v;
    *sign = (bits >> 63) & 1;
    *efield = (bits >> 52) & 0x7ff;
    *frac = (bits << 12) >> 12;
    if (*efield == 0x7ff) {
        if (*frac == 0)
            return 1;
        return 2;
    }
    return 0;
}

int
__fmt_float_decimal(double v, char *digs, int *ndig,
                    int *exp10, int *sign)
{
    int efield;
    unsigned long frac;
    unsigned long m;
    int e2;
    int cls;
    int n;
    cls = split_bits(v, sign, &efield, &frac);
    if (cls != 0)
        return cls;
    if (efield == 0 && frac == 0) {
        digs[0] = '0';
        digs[1] = 0;
        *ndig = 1;
        *exp10 = 0;
        return 0;
    }
    if (efield == 0) {
        /* 非正規数: 暗黙の1が無い */
        m = frac;
        e2 = -1074;
    } else {
        m = frac | ((unsigned long)1 << 52);
        e2 = efield - 1075;
    }
    /* m (53ビット) を多倍長へ */
    limbs[0] = m % LIMB_BASE;
    limbs[1] = (m / LIMB_BASE) % LIMB_BASE;
    limbs[2] = m / LIMB_BASE / LIMB_BASE;
    nlimb = 3;
    while (nlimb > 1 && limbs[nlimb - 1] == 0)
        nlimb = nlimb - 1;
    if (e2 >= 0) {
        while (e2 >= 29) {
            limb_mul(536870912); /* 2^29 */
            e2 = e2 - 29;
        }
        if (e2 > 0)
            limb_mul(1 << e2);
        n = limb_digits(digs);
        *exp10 = n - 1;
    } else {
        int k;
        k = -e2;
        while (k >= 12) {
            limb_mul(244140625); /* 5^12 */
            k = k - 12;
        }
        while (k > 0) {
            limb_mul(5);
            k = k - 1;
        }
        n = limb_digits(digs);
        *exp10 = n - 1 + e2;
    }
    /* 末尾の 0 を取り除く (正確な展開なので
     * 以降の桁は全部 0) */
    while (n > 1 && digs[n - 1] == '0') {
        n = n - 1;
        digs[n] = 0;
    }
    *ndig = n;
    return 0;
}

int
__fmt_float_hex(double v, char *digs, int *ndig,
                int *exp2, int *sign)
{
    int efield;
    unsigned long frac;
    int cls;
    int n;
    int i;
    cls = split_bits(v, sign, &efield, &frac);
    if (cls != 0)
        return cls;
    if (efield == 0 && frac == 0) {
        digs[0] = '0';
        digs[1] = 0;
        *ndig = 1;
        *exp2 = 0;
        return 0;
    }
    if (efield == 0) {
        digs[0] = '0';
        *exp2 = -1022;
    } else {
        digs[0] = '1';
        *exp2 = efield - 1023;
    }
    /* 仮数部52ビット = 16進13桁 */
    for (i = 0; i < 13; i++) {
        int d;
        d = (frac >> (48 - 4 * i)) & 15;
        if (d < 10)
            digs[1 + i] = '0' + d;
        else
            digs[1 + i] = 'a' + d - 10;
    }
    n = 14;
    digs[n] = 0;
    while (n > 1 && digs[n - 1] == '0') {
        n = n - 1;
        digs[n] = 0;
    }
    *ndig = n;
    return 0;
}
