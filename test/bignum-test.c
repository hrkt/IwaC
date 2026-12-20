/* bignum-test.c -- 多倍長核の単体テスト
 *
 * 主成果物である核 (libc/bignum.c と
 * libc/decnum.c) を直接叩く。コマンド経由の
 * テストとは分ける。根拠は POSIX bc
 * Operations の scale 規則と切り捨て規則、
 * 教科書的な算法の不変条件。ホストとの
 * 相互運用 (ランダムな大きな数) は
 * test/bignum-host.py が受け持つ。
 *
 * ケース ID と根拠:
 * BN-01 設定・複製・ゼロ・符号
 * BN-02 加算の桁上がり (リム境界)
 * BN-03 減算の借りと打ち消し
 * BN-04 乗算と符号・ゼロ
 * BN-05 除算の切り捨てと剰余の符号
 * BN-06 除数が大きい場合と 0 除算
 * BN-07 比較
 * BN-08 べき乗
 * BN-09 平方根
 * BN-10 小さい数との演算
 * BN-11 10の冪との乗除
 * BN-12 文字列変換 (基数2/10/16)
 * BN-13 容量不足で出力先が壊れない (加算)
 * BN-14 容量不足 (乗算・除算の作業領域)
 * BN-15 出力先と入力の重なり
 * BN-16 階乗 100! (既知の値)
 * BN-17 2^1000 (既知の桁数と両端)
 * BN-18 大きい数の乗除の往復
 * BN-19 平方根の二乗との往復
 * BN-20 10進桁数
 * BN-21 文字列変換の容量不足
 * BN-22 除算の片側だけの受け取り
 * BN-23 べき乗・平方根の容量不足
 * BN-24 正規化 (ゼロの符号・最上位リム)
 * DN-01 10進の読み書きと scale の保持
 * DN-02 加減算の scale
 * DN-03 乗算の scale
 * DN-04 除算の scale
 * DN-05 剰余の定義
 * DN-06 べき乗の scale
 * DN-07 平方根の scale
 * DN-08 scale を跨ぐ比較
 * DN-09 length と scale
 * DN-10 16進の読み取り
 * DN-11 基数変換の慣習 (数字の値)
 * DN-12 基数を変えた表示
 * DN-13 容量不足と伸ばして再試行
 * DN-14 出力先と入力の重なり
 * DN-15 rescale と整数化
 * DN-16 0 除算と負数の平方根
 * DN-17 355/113 (既知の桁)
 * DN-18 大きい数の乗除の往復
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <bignum.h>
#include <decnum.h>

static int checks;
static int fails;

static void
check(int cond, char *cid)
{
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", cid);
    }
}

static uint32_t la[256];
static uint32_t lb[256];
static uint32_t lr[512];
static uint32_t lq[512];
static uint32_t work[4096];
static char buf[4096];
static struct bigint a;
static struct bigint b;
static struct bigint r;
static struct bigint q;
static struct decnum da;
static struct decnum db;
static struct decnum dr;

static void
bn_setup(void)
{
    bn_init(&a, la, 256);
    bn_init(&b, lb, 256);
    bn_init(&r, lr, 512);
    bn_init(&q, lq, 512);
}

static void
bn_load(struct bigint *x, char *s)
{
    bn_from_string(x, s, 10, NULL, NULL);
}

static void
bn_expect(struct bigint *x, char *want, char *cid)
{
    bn_to_string(x, buf, 4096, 10, work, 4096,
        NULL);
    check(strcmp(buf, want) == 0, cid);
}

static void
dec_setup(void)
{
    dec_init(&da, la, 256, 0);
    dec_init(&db, lb, 256, 0);
    dec_init(&dr, lr, 512, 0);
}

static void
dec_load(struct decnum *x, char *s)
{
    dec_parse(x, s, 10, NULL, work, 4096, NULL);
}

static void
dec_expect(struct decnum *x, char *want, char *cid)
{
    dec_format(x, buf, 4096, 10, work, 4096,
        NULL);
    check(strcmp(buf, want) == 0, cid);
}

static long v;
static int need;
static int rc;
static int i;

static void
bn_part1(void)
{

    /* BN-01 */
    bn_setup();
    bn_load(&a, "-1234567890123");
    bn_expect(&a, "-1234567890123", "BN-01");
    check(bn_to_long(&a, &v) == BN_OK, "BN-01");
    bn_set_long(&b, v, NULL);
    check(bn_cmp(&a, &b) == 0, "BN-01");
    bn_copy(&r, &a, NULL);
    bn_expect(&r, "-1234567890123", "BN-01");
    bn_set_long(&a, 0, NULL);
    check(a.sign == 0 && a.len == 0, "BN-01");
    bn_expect(&a, "0", "BN-01");

    /* BN-02 リム境界 10^9 の前後 */
    bn_load(&a, "999999999");
    bn_load(&b, "1");
    bn_add(&r, &a, &b, NULL);
    bn_expect(&r, "1000000000", "BN-02");
    bn_load(&a, "999999999999999999");
    bn_add(&r, &a, &b, NULL);
    bn_expect(&r, "1000000000000000000", "BN-02");
    bn_load(&a, "-999999999");
    bn_load(&b, "-1");
    bn_add(&r, &a, &b, NULL);
    bn_expect(&r, "-1000000000", "BN-02");

    /* BN-03 */
    bn_load(&a, "1000000000");
    bn_load(&b, "1");
    bn_sub(&r, &a, &b, NULL);
    bn_expect(&r, "999999999", "BN-03");
    bn_sub(&r, &a, &a, NULL);
    bn_expect(&r, "0", "BN-03");
    check(r.sign == 0, "BN-03");
    bn_load(&a, "5");
    bn_load(&b, "9");
    bn_sub(&r, &a, &b, NULL);
    bn_expect(&r, "-4", "BN-03");

    /* BN-04 */
    bn_load(&a, "123456789");
    bn_load(&b, "987654321");
    bn_mul(&r, &a, &b, work, 4096, NULL);
    bn_expect(&r, "121932631112635269", "BN-04");
    bn_load(&a, "-123456789");
    bn_mul(&r, &a, &b, work, 4096, NULL);
    bn_expect(&r, "-121932631112635269", "BN-04");
    bn_set_long(&b, 0, NULL);
    bn_mul(&r, &a, &b, work, 4096, NULL);
    bn_expect(&r, "0", "BN-04");

    /* BN-05 切り捨てはゼロ方向、剰余は被除数の符号 */
    bn_load(&a, "7");
    bn_load(&b, "2");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "3", "BN-05");
    bn_expect(&r, "1", "BN-05");
    bn_load(&a, "-7");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "-3", "BN-05");
    bn_expect(&r, "-1", "BN-05");
    bn_load(&b, "-2");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "3", "BN-05");
    bn_expect(&r, "-1", "BN-05");
    bn_load(&a, "7");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "-3", "BN-05");
    bn_expect(&r, "1", "BN-05");
    bn_load(&a, "100000000000000000000");
    bn_load(&b, "999999999");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "100000000100", "BN-05");
    bn_expect(&r, "100", "BN-05");

    /* BN-06 */
    bn_load(&a, "5");
    bn_load(&b, "9");
    bn_divmod(&q, &r, &a, &b, work, 4096, NULL);
    bn_expect(&q, "0", "BN-06");
    bn_expect(&r, "5", "BN-06");
    bn_set_long(&b, 0, NULL);
    bn_set_long(&q, 42, NULL);
    rc = bn_divmod(&q, &r, &a, &b, work, 4096,
        NULL);
    check(rc == BN_DIV_ZERO, "BN-06");
    bn_expect(&q, "42", "BN-06");

    /* BN-07 */
    bn_load(&a, "-1000000000");
    bn_load(&b, "999999999");
    check(bn_cmp(&a, &b) == -1, "BN-07");
    check(bn_cmp_abs(&a, &b) == 1, "BN-07");
    check(bn_cmp(&a, &a) == 0, "BN-07");
    bn_set_long(&b, 0, NULL);
    check(bn_cmp(&b, &a) == 1, "BN-07");

    /* BN-08 */
    bn_set_long(&a, 2, NULL);
    bn_pow(&r, &a, 100, work, 4096, NULL);
    bn_expect(&r,
        "1267650600228229401496703205376", "BN-08");
    bn_set_long(&a, 0, NULL);
    bn_pow(&r, &a, 0, work, 4096, NULL);
    bn_expect(&r, "1", "BN-08");
    bn_set_long(&a, -2, NULL);
    bn_pow(&r, &a, 3, work, 4096, NULL);
    bn_expect(&r, "-8", "BN-08");
    bn_set_long(&a, -1, NULL);
    bn_pow(&r, &a, 999999, work, 4096, NULL);
    bn_expect(&r, "-1", "BN-08");
    check(bn_pow(&r, &a, -1, work, 4096,
        NULL) == BN_INVALID, "BN-08");

    /* BN-09 */
    bn_load(&a, "15241578750190521");
    bn_sqrt(&r, &a, work, 4096, NULL);
    bn_expect(&r, "123456789", "BN-09");
    bn_load(&a, "15241578750190520");
    bn_sqrt(&r, &a, work, 4096, NULL);
    bn_expect(&r, "123456788", "BN-09");
    bn_set_long(&a, 2, NULL);
    bn_sqrt(&r, &a, work, 4096, NULL);
    bn_expect(&r, "1", "BN-09");
    bn_set_long(&a, -4, NULL);
    check(bn_sqrt(&r, &a, work, 4096,
        NULL) == BN_NEGATIVE, "BN-09");

    /* BN-10 */
    bn_load(&a, "999999999");
    bn_mul_small(&r, &a, 999999999, NULL);
    bn_expect(&r, "999999998000000001", "BN-10");
    bn_add_small(&r, &a, -999999999, NULL);
    bn_expect(&r, "0", "BN-10");
    bn_load(&a, "-1000000001");
    bn_divmod_small(&q, &a, 1000000000, &v, NULL);
    bn_expect(&q, "-1", "BN-10");
    check(v == -1, "BN-10");
    check(bn_divmod_small(&q, &a, 0, &v,
        NULL) == BN_DIV_ZERO, "BN-10");

    /* BN-11 */
    bn_load(&a, "12345");
    bn_shift10(&r, &a, 20, NULL);
    bn_expect(&r, "1234500000000000000000000",
        "BN-11");
    bn_trunc10(&r, &r, 20, NULL);
    bn_expect(&r, "12345", "BN-11");
    bn_load(&a, "-12345");
    bn_trunc10(&r, &a, 2, NULL);
    bn_expect(&r, "-123", "BN-11");
    bn_shift10(&a, &a, 9, NULL);
    bn_expect(&a, "-12345000000000", "BN-11");

    /* BN-12 */
    bn_from_string(&a, "FF", 16, &i, NULL);
    check(i == 2, "BN-12");
    bn_expect(&a, "255", "BN-12");
    bn_to_string(&a, buf, 4096, 16, work, 4096,
        NULL);
    check(strcmp(buf, "FF") == 0, "BN-12");
    bn_from_string(&a, "1010", 2, NULL, NULL);
    bn_expect(&a, "10", "BN-12");
    bn_to_string(&a, buf, 4096, 2, work, 4096,
        NULL);
    check(strcmp(buf, "1010") == 0, "BN-12");
    bn_set_long(&a, 42, NULL);
    check(bn_from_string(&a, "xyz", 10, NULL,
        NULL) == BN_FORMAT, "BN-12");
    bn_expect(&a, "42", "BN-12");
    bn_from_string(&a, "-123abc", 10, &i, NULL);
    check(i == 4, "BN-12");
    bn_expect(&a, "-123", "BN-12");

}

static void
bn_part2(void)
{
    /* BN-13 容量不足で出力先が壊れない */
    {
        uint32_t small[1];
        struct bigint dst;
        bn_init(&dst, small, 1);
        bn_set_long(&dst, 42, NULL);
        bn_load(&a, "999999999999999999");
        bn_load(&b, "1");
        need = 0;
        rc = bn_add(&dst, &a, &b, &need);
        check(rc == BN_CAPACITY && need >= 2,
            "BN-13");
        bn_expect(&dst, "42", "BN-13");
    }

    /* BN-14 */
    {
        uint32_t small[2];
        struct bigint dst;
        bn_init(&dst, small, 2);
        bn_set_long(&dst, 42, NULL);
        bn_load(&a, "123456789123456789");
        bn_load(&b, "987654321987654321");
        need = 0;
        rc = bn_mul(&dst, &a, &b, work, 4096,
            &need);
        check(rc == BN_CAPACITY && need > 2,
            "BN-14");
        bn_expect(&dst, "42", "BN-14");
        rc = bn_mul(&r, &a, &b, work, 2, &need);
        check(rc == BN_CAPACITY && need > 2,
            "BN-14");
        rc = bn_divmod(&q, &r, &a, &b, work, 2,
            &need);
        check(rc == BN_CAPACITY && need > 2,
            "BN-14");
    }

    /* BN-15 重なり */
    bn_load(&a, "999999999");
    bn_load(&b, "1");
    bn_add(&a, &a, &b, NULL);
    bn_expect(&a, "1000000000", "BN-15");
    bn_mul(&a, &a, &a, work, 4096, NULL);
    bn_expect(&a, "1000000000000000000", "BN-15");
    bn_load(&b, "1000000000");
    bn_divmod(&a, NULL, &a, &b, work, 4096, NULL);
    bn_expect(&a, "1000000000", "BN-15");
    bn_sub(&a, &a, &a, NULL);
    bn_expect(&a, "0", "BN-15");

    /* BN-16 100! は既知の値 */
    bn_set_long(&a, 1, NULL);
    for (i = 2; i <= 100; i++)
        bn_mul_small(&a, &a, i, NULL);
    bn_expect(&a,
        "93326215443944152681699238856266700490715968264381621468592963895217599993229915608941463976156518286253697920827223758251185210916864000000000000000000000000",
        "BN-16");

    /* BN-17 */
    bn_set_long(&a, 2, NULL);
    bn_pow(&r, &a, 1000, work, 4096, NULL);
    check(bn_digits10(&r) == 302, "BN-17");
    bn_to_string(&r, buf, 4096, 10, work, 4096,
        NULL);
    check(strncmp(buf, "10715086071862673209",
        20) == 0, "BN-17");
    check(strcmp(buf + strlen(buf) - 20,
        "24386837205668069376") == 0, "BN-17");

    /* BN-18 パターンで作る大きい数の往復 */
    {
        char sa[256];
        char sb[256];
        for (i = 0; i < 200; i++)
            sa[i] = (char)('1' + i % 9);
        sa[200] = 0;
        for (i = 0; i < 150; i++)
            sb[i] = (char)('9' - i % 9);
        sb[150] = 0;
        bn_load(&a, sa);
        bn_load(&b, sb);
        bn_mul(&r, &a, &b, work, 4096, NULL);
        bn_divmod(&q, NULL, &r, &b, work, 4096,
            NULL);
        check(bn_cmp(&q, &a) == 0, "BN-18");
        bn_divmod(NULL, &q, &r, &b, work, 4096,
            NULL);
        check(q.len == 0, "BN-18");
    }

    /* BN-19 */
    bn_load(&a, "123456789123456789");
    bn_mul(&r, &a, &a, work, 4096, NULL);
    bn_sqrt(&q, &r, work, 4096, NULL);
    check(bn_cmp(&q, &a) == 0, "BN-19");
    bn_add_small(&r, &r, -1, NULL);
    bn_sqrt(&q, &r, work, 4096, NULL);
    bn_add_small(&a, &a, -1, NULL);
    check(bn_cmp(&q, &a) == 0, "BN-19");

    /* BN-20 */
    bn_set_long(&a, 0, NULL);
    check(bn_digits10(&a) == 1, "BN-20");
    bn_load(&a, "999999999");
    check(bn_digits10(&a) == 9, "BN-20");
    bn_load(&a, "1000000000");
    check(bn_digits10(&a) == 10, "BN-20");
    bn_load(&a, "-1000000000000000000");
    check(bn_digits10(&a) == 19, "BN-20");

    /* BN-21 */
    {
        uint32_t small[1];
        struct bigint dst;
        char tiny[4];
        bn_init(&dst, small, 1);
        bn_set_long(&dst, 42, NULL);
        need = 0;
        rc = bn_from_string(&dst,
            "123456789123456789123456789", 10,
            NULL, &need);
        check(rc == BN_CAPACITY && need > 1,
            "BN-21");
        bn_expect(&dst, "42", "BN-21");
        strcpy(tiny, "abc");
        bn_load(&a, "123456789");
        rc = bn_to_string(&a, tiny, 4, 10, work,
            4096, &need);
        check(rc == BN_CAPACITY && need > 4,
            "BN-21");
        check(strcmp(tiny, "abc") == 0, "BN-21");
    }

    /* BN-22 */
    bn_load(&a, "100");
    bn_load(&b, "7");
    bn_divmod(&q, NULL, &a, &b, work, 4096, NULL);
    bn_expect(&q, "14", "BN-22");
    bn_divmod(NULL, &r, &a, &b, work, 4096, NULL);
    bn_expect(&r, "2", "BN-22");
    check(bn_divmod(NULL, NULL, &a, &b, work,
        4096, NULL) == BN_INVALID, "BN-22");

    /* BN-23 */
    bn_set_long(&a, 12345, NULL);
    need = 0;
    rc = bn_pow(&r, &a, 100, work, 4, &need);
    check(rc == BN_CAPACITY && need > 4, "BN-23");
    bn_load(&a, "123456789123456789");
    rc = bn_sqrt(&r, &a, work, 4, &need);
    check(rc == BN_CAPACITY && need > 4, "BN-23");

    /* BN-24 */
    bn_load(&a, "-0");
    check(a.sign == 0 && a.len == 0, "BN-24");
    bn_load(&a, "1000000000");
    bn_load(&b, "1000000000");
    bn_sub(&r, &a, &b, NULL);
    check(r.sign == 0 && r.len == 0, "BN-24");
    bn_load(&a, "000123");
    bn_expect(&a, "123", "BN-24");
    check(a.len == 1, "BN-24");

}

static void
dn_part(void)
{
    /* DN-01 */
    dec_setup();
    dec_load(&da, "1.50");
    check(da.scale == 2, "DN-01");
    dec_expect(&da, "1.50", "DN-01");
    dec_load(&da, ".5");
    dec_expect(&da, ".5", "DN-01");
    dec_load(&da, "_2.5");
    dec_expect(&da, "-2.5", "DN-01");
    dec_load(&da, "0.00");
    dec_expect(&da, ".00", "DN-01");

    /* DN-02 scale は大きい方 */
    dec_load(&da, "1.5");
    dec_load(&db, "2.25");
    dec_add(&dr, &da, &db, work, 4096, NULL);
    dec_expect(&dr, "3.75", "DN-02");
    check(dr.scale == 2, "DN-02");
    dec_sub(&dr, &da, &db, work, 4096, NULL);
    dec_expect(&dr, "-.75", "DN-02");

    /* DN-03 min(a+b, max(scale, a, b)) */
    dec_load(&da, "1.50");
    dec_load(&db, "2.00");
    dec_mul(&dr, &da, &db, 0, work, 4096, NULL);
    dec_expect(&dr, "3.00", "DN-03");
    dec_mul(&dr, &da, &db, 10, work, 4096, NULL);
    dec_expect(&dr, "3.0000", "DN-03");
    dec_load(&da, "1.234");
    dec_load(&db, "5.678");
    dec_mul(&dr, &da, &db, 2, work, 4096, NULL);
    dec_expect(&dr, "7.006", "DN-03");

    /* DN-04 */
    dec_load(&da, "1");
    dec_load(&db, "3");
    dec_div(&dr, &da, &db, 0, work, 4096, NULL);
    dec_expect(&dr, "0", "DN-04");
    dec_div(&dr, &da, &db, 5, work, 4096, NULL);
    dec_expect(&dr, ".33333", "DN-04");
    dec_load(&da, "_1");
    dec_div(&dr, &da, &db, 2, work, 4096, NULL);
    dec_expect(&dr, "-.33", "DN-04");

    /* DN-05 a - (a/b)*b の定義 */
    dec_load(&da, "5.5");
    dec_load(&db, "2");
    dec_mod(&dr, &da, &db, 0, work, 4096, NULL);
    dec_expect(&dr, "1.5", "DN-05");
    dec_mod(&dr, &da, &db, 2, work, 4096, NULL);
    dec_expect(&dr, ".00", "DN-05");
    dec_load(&da, "_5");
    dec_load(&db, "3");
    dec_mod(&dr, &da, &db, 0, work, 4096, NULL);
    dec_expect(&dr, "-2", "DN-05");

    /* DN-06 */
    dec_load(&da, "1.5");
    dec_pow(&dr, &da, 3, 0, work, 4096, NULL);
    dec_expect(&dr, "3.3", "DN-06");
    dec_pow(&dr, &da, 3, 10, work, 4096, NULL);
    dec_expect(&dr, "3.375", "DN-06");
    dec_set_long(&da, 2, NULL);
    dec_pow(&dr, &da, -2, 5, work, 4096, NULL);
    dec_expect(&dr, ".25000", "DN-06");
    dec_pow(&dr, &da, 0, 5, work, 4096, NULL);
    dec_expect(&dr, "1", "DN-06");
    check(dr.scale == 0, "DN-06");

    /* DN-07 max(a, scale) */
    dec_set_long(&da, 2, NULL);
    dec_sqrt(&dr, &da, 0, work, 4096, NULL);
    dec_expect(&dr, "1", "DN-07");
    dec_sqrt(&dr, &da, 10, work, 4096, NULL);
    dec_expect(&dr, "1.4142135623", "DN-07");
    dec_load(&da, "2.00");
    dec_sqrt(&dr, &da, 0, work, 4096, NULL);
    dec_expect(&dr, "1.41", "DN-07");

    /* DN-08 */
    dec_load(&da, "1.5");
    dec_load(&db, "1.50");
    check(dec_cmp(&da, &db) == 0, "DN-08");
    dec_load(&db, "1.51");
    check(dec_cmp(&da, &db) == -1, "DN-08");
    dec_load(&da, "_1.5");
    dec_load(&db, "_1.51");
    check(dec_cmp(&da, &db) == 1, "DN-08");
    dec_load(&da, ".001");
    dec_load(&db, "0");
    check(dec_cmp(&da, &db) == 1, "DN-08");

    /* DN-09 */
    dec_load(&da, "1.2300");
    check(dec_length(&da) == 5, "DN-09");
    check(da.scale == 4, "DN-09");
    dec_load(&da, ".001");
    check(dec_length(&da) == 1, "DN-09");
    dec_set_long(&da, 0, NULL);
    check(dec_length(&da) == 1, "DN-09");

    /* DN-10 */
    dec_parse(&da, "FF", 16, NULL, work, 4096,
        NULL);
    dec_expect(&da, "255", "DN-10");
    dec_parse(&da, ".8", 16, NULL, work, 4096,
        NULL);
    dec_expect(&da, ".5000", "DN-10");
    dec_parse(&da, "A", 16, NULL, work, 4096,
        NULL);
    dec_expect(&da, "10", "DN-10");

    /* DN-11 数字の値は基数以上でもそのまま */
    dec_parse(&da, "101.1", 2, NULL, work, 4096,
        NULL);
    dec_expect(&da, "5.5000", "DN-11");
    dec_parse(&da, "19", 8, NULL, work, 4096,
        NULL);
    dec_expect(&da, "17", "DN-11");
    dec_parse(&da, "A", 10, NULL, work, 4096,
        NULL);
    dec_expect(&da, "10", "DN-11");

    /* DN-12 */
    dec_set_long(&da, 255, NULL);
    dec_format(&da, buf, 4096, 16, work, 4096,
        NULL);
    check(strcmp(buf, "FF") == 0, "DN-12");
    dec_load(&da, ".5");
    dec_format(&da, buf, 4096, 16, work, 4096,
        NULL);
    check(strcmp(buf, ".8") == 0, "DN-12");
    dec_set_long(&da, 12345, NULL);
    dec_format(&da, buf, 4096, 99, work, 4096,
        NULL);
    check(strcmp(buf, "1 25 69") == 0, "DN-12");
    dec_set_long(&da, 10, NULL);
    dec_format(&da, buf, 4096, 2, work, 4096,
        NULL);
    check(strcmp(buf, "1010") == 0, "DN-12");

    /* DN-13 容量不足で壊れず、伸ばせば通る */
    {
        uint32_t small[1];
        struct decnum dst;
        dec_init(&dst, small, 1, 0);
        dec_set_long(&dst, 42, NULL);
        dec_load(&da, "123456789123456789");
        dec_load(&db, "987654321987654321");
        need = 0;
        rc = dec_mul(&dst, &da, &db, 0, work,
            4096, &need);
        check(rc == BN_CAPACITY && need > 1,
            "DN-13");
        dec_expect(&dst, "42", "DN-13");
        rc = dec_div(&dr, &da, &db, 0, work, 2,
            &need);
        check(rc == BN_CAPACITY && need > 2,
            "DN-13");
        dec_mul(&dr, &da, &db, 0, work, 4096,
            NULL);
        dec_div(&dr, &dr, &db, 0, work, 4096,
            NULL);
        check(dec_cmp(&dr, &da) == 0, "DN-13");
    }

    /* DN-14 重なり */
    dec_load(&da, "1.5");
    dec_mul(&da, &da, &da, 10, work, 4096, NULL);
    dec_expect(&da, "2.25", "DN-14");
    dec_load(&db, "1.5");
    dec_div(&da, &da, &db, 10, work, 4096, NULL);
    dec_expect(&da, "1.5000000000", "DN-14");
    dec_add(&da, &da, &da, work, 4096, NULL);
    dec_expect(&da, "3.0000000000", "DN-14");

    /* DN-15 */
    dec_load(&da, "1.5");
    dec_rescale(&dr, &da, 4, work, 4096, NULL);
    dec_expect(&dr, "1.5000", "DN-15");
    dec_load(&da, "1.567");
    dec_rescale(&dr, &da, 2, work, 4096, NULL);
    dec_expect(&dr, "1.56", "DN-15");
    dec_load(&da, "_1.9");
    dec_to_long(&da, &v, work, 4096, NULL);
    check(v == -1, "DN-15");

    /* DN-16 */
    dec_set_long(&da, 1, NULL);
    dec_set_long(&db, 0, NULL);
    check(dec_div(&dr, &da, &db, 0, work, 4096,
        NULL) == BN_DIV_ZERO, "DN-16");
    check(dec_mod(&dr, &da, &db, 0, work, 4096,
        NULL) == BN_DIV_ZERO, "DN-16");
    dec_set_long(&da, -4, NULL);
    check(dec_sqrt(&dr, &da, 0, work, 4096,
        NULL) == BN_NEGATIVE, "DN-16");

    /* DN-17 */
    dec_set_long(&da, 355, NULL);
    dec_set_long(&db, 113, NULL);
    dec_div(&dr, &da, &db, 20, work, 4096, NULL);
    dec_expect(&dr, "3.14159292035398230088",
        "DN-17");

    /* DN-18 */
    {
        char sa[256];
        char sb[256];
        for (i = 0; i < 180; i++)
            sa[i] = (char)('1' + i % 9);
        sa[180] = 0;
        for (i = 0; i < 120; i++)
            sb[i] = (char)('9' - i % 9);
        sb[120] = 0;
        dec_load(&da, sa);
        dec_load(&db, sb);
        dec_mul(&dr, &da, &db, 0, work, 4096,
            NULL);
        dec_div(&dr, &dr, &db, 0, work, 4096,
            NULL);
        check(dec_cmp(&dr, &da) == 0, "DN-18");
    }

}

int
main(void)
{
    bn_part1();
    bn_part2();
    dn_part();
    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("FAILURES %d of %d\n", fails,
            checks);
    return fails == 0 ? 0 : 1;
}
