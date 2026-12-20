/* diffseq-test.c -- 差分の核の単体テスト
 *
 * 主成果物である核 (libc/diffseq.c) を直接叩く。
 * コマンド経由のテストとは分ける。ケース ID と
 * 根拠は doc/diff-inventory.md の DS-01 から
 * DS-14 に対応する。最小性は小さい入力で
 * 総当たりの LCS と比べて確かめる。ホスト diff
 * との相互運用は test/diff-host.py が受け持つ。
 */
#include <stdio.h>
#include <string.h>
#include <diffseq.h>

static int fails;
static int checks;
static uint32_t buf_a[20000];
static uint32_t buf_b[20000];
static struct diffseq_op ops[40001];
static struct diffseq_op ops2[40001];
static uint64_t work[90000];
static struct diffseq_job job;

static void
set_job(struct diffseq_op *o, size_t cap,
    size_t work_words)
{
    job.ops = o;
    job.ops_cap = cap;
    job.ops_len = 0;
    job.work = work;
    job.work_words = work_words;
}

static void
check(int cond, char *id)
{
    checks++;
    if (!cond) {
        printf("FAIL %s\n", id);
        fails++;
    }
}

/* 編集列を適用すると b になることと、編集数を
 * 確かめる。expect_edits が負なら最小性の
 * 総当たり比較に任せる。 */
static long
verify(uint32_t *a, size_t na, uint32_t *b, size_t nb,
    struct diffseq_op *o, size_t nops, char *id)
{
    size_t i;
    size_t ai;
    size_t bi;
    long edits;
    int ok;

    ai = 0;
    bi = 0;
    edits = 0;
    ok = 1;
    for (i = 0; i < nops; i++) {
        if (o[i].a_pos != ai || o[i].b_pos != bi)
            ok = 0;
        if (o[i].kind == DIFFSEQ_EQUAL) {
            size_t k;

            if (o[i].a_len != o[i].b_len)
                ok = 0;
            for (k = 0; k < o[i].a_len; k++) {
                if (ai + k >= na || bi + k >= nb ||
                    a[ai + k] != b[bi + k])
                    ok = 0;
            }
            ai += o[i].a_len;
            bi += o[i].b_len;
        } else if (o[i].kind == DIFFSEQ_DELETE) {
            if (o[i].b_len != 0)
                ok = 0;
            ai += o[i].a_len;
            edits += o[i].a_len;
        } else if (o[i].kind == DIFFSEQ_INSERT) {
            if (o[i].a_len != 0)
                ok = 0;
            bi += o[i].b_len;
            edits += o[i].b_len;
        } else {
            ok = 0;
        }
    }
    if (ai != na || bi != nb)
        ok = 0;
    check(ok, id);
    return edits;
}

static long
run_case(uint32_t *a, size_t na, uint32_t *b,
    size_t nb, char *id)
{
    size_t nops;
    int r;

    set_job(ops, 40001, 90000);
    r = diffseq(a, na, b, nb, &job);
    nops = job.ops_len;
    check(r == DIFFSEQ_OK, id);
    if (r != DIFFSEQ_OK)
        return -1;
    return verify(a, na, b, nb, ops, nops, id);
}

/* 文字列を ID 列として使う小さいケース */
static long
run_str(char *sa, char *sb, char *id)
{
    size_t na;
    size_t nb;
    size_t i;

    na = strlen(sa);
    nb = strlen(sb);
    for (i = 0; i < na; i++)
        buf_a[i] = (unsigned char)sa[i];
    for (i = 0; i < nb; i++)
        buf_b[i] = (unsigned char)sb[i];
    return run_case(buf_a, na, buf_b, nb, id);
}

/* 総当たりの最小編集数 (LCS の DP)。
 * 小さい入力専用で、核の最小性の物差し。 */
static long
brute_edits(uint32_t *a, size_t na, uint32_t *b,
    size_t nb)
{
    static int dp[64][64];
    size_t i;
    size_t j;

    for (i = 0; i <= na; i++)
        dp[i][0] = 0;
    for (j = 0; j <= nb; j++)
        dp[0][j] = 0;
    for (i = 0; i < na; i++) {
        for (j = 0; j < nb; j++) {
            if (a[i] == b[j])
                dp[i + 1][j + 1] = dp[i][j] + 1;
            else if (dp[i][j + 1] > dp[i + 1][j])
                dp[i + 1][j + 1] = dp[i][j + 1];
            else
                dp[i + 1][j + 1] = dp[i + 1][j];
        }
    }
    return (long)(na + nb) - 2L * dp[na][nb];
}

static uint32_t rng_state;

static uint32_t
rng(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 16;
}

int
main(void)
{
    long e;
    size_t i;
    size_t nops;
    size_t nops2;
    int r;
    int t;

    /* DS-01: 空と空、片方空 */
    check(run_str("", "", "DS-01") == 0, "DS-01");
    check(run_str("", "abc", "DS-01") == 3, "DS-01");
    check(run_str("abc", "", "DS-01") == 3, "DS-01");
    /* DS-02: 同一列 */
    check(run_str("abcabc", "abcabc", "DS-02") == 0,
        "DS-02");
    /* DS-03: 先頭・中間・末尾の挿入と削除 */
    check(run_str("bc", "abc", "DS-03") == 1, "DS-03");
    check(run_str("ac", "abc", "DS-03") == 1, "DS-03");
    check(run_str("ab", "abc", "DS-03") == 1, "DS-03");
    check(run_str("abc", "bc", "DS-03") == 1, "DS-03");
    check(run_str("abc", "ac", "DS-03") == 1, "DS-03");
    check(run_str("abc", "ab", "DS-03") == 1, "DS-03");
    /* DS-04: 置換と論文の例の形 */
    check(run_str("abc", "axc", "DS-04") == 2, "DS-04");
    check(run_str("abcabba", "cbabac", "DS-04") == 5,
        "DS-04");
    check(run_str("kitten", "sitting", "DS-04") == 5,
        "DS-04");
    /* DS-05: 全要素が違う、逆順 */
    check(run_str("abcd", "wxyz", "DS-05") == 8,
        "DS-05");
    e = run_str("abcde", "edcba", "DS-05");
    check(e == brute_edits(buf_a, 5, buf_b, 5),
        "DS-05");
    /* DS-06: 繰り返し要素と決定的であること */
    e = run_str("aaaaabaaaaa", "aaaaacaaaaa",
        "DS-06");
    check(e == 2, "DS-06");
    set_job(ops, 40001, 90000);
    r = diffseq(buf_a, 11, buf_b, 11, &job);
    nops = job.ops_len;
    check(r == DIFFSEQ_OK, "DS-06");
    set_job(ops2, 40001, 90000);
    r = diffseq(buf_a, 11, buf_b, 11, &job);
    nops2 = job.ops_len;
    check(r == DIFFSEQ_OK && nops == nops2, "DS-06");
    check(memcmp(ops, ops2,
        nops * sizeof(struct diffseq_op)) == 0,
        "DS-06");
    /* DS-07: 小さい乱数入力で総当たりと比較。
     * 適用結果と最小性の両方を見る。 */
    rng_state = 12345;
    for (t = 0; t < 300; t++) {
        size_t na;
        size_t nb;
        uint32_t alpha;

        na = rng() % 25;
        nb = rng() % 25;
        alpha = 1 + rng() % 4;
        for (i = 0; i < na; i++)
            buf_a[i] = rng() % alpha;
        for (i = 0; i < nb; i++)
            buf_b[i] = rng() % alpha;
        e = run_case(buf_a, na, buf_b, nb, "DS-07");
        check(e == brute_edits(buf_a, na, buf_b, nb),
            "DS-07");
    }
    /* DS-08: 変異させた列 (少しだけ違う) */
    rng_state = 777;
    for (t = 0; t < 100; t++) {
        size_t na;
        size_t nb;
        size_t pos;

        na = 10 + rng() % 30;
        for (i = 0; i < na; i++)
            buf_a[i] = rng() % 6;
        nb = na;
        for (i = 0; i < nb; i++)
            buf_b[i] = buf_a[i];
        for (i = 0; i < 5; i++) {
            pos = rng() % nb;
            buf_b[pos] = rng() % 6;
        }
        e = run_case(buf_a, na, buf_b, nb, "DS-08");
        check(e == brute_edits(buf_a, na, buf_b, nb),
            "DS-08");
    }
    /* DS-09: 大きな列で少しだけ違う。
     * 共通接頭辞・接尾辞の切り落としと
     * 線形空間の確認を兼ねる。 */
    for (i = 0; i < 10000; i++) {
        buf_a[i] = (uint32_t)i + 1;
        buf_b[i] = (uint32_t)i + 1;
    }
    for (i = 0; i < 10000; i += 100)
        buf_b[i] = 1000000 + (uint32_t)i;
    e = run_case(buf_a, 10000, buf_b, 10000, "DS-09");
    check(e == 200, "DS-09");
    /* DS-10: 大きな同一列と片方空 */
    e = run_case(buf_a, 10000, buf_a, 10000, "DS-10");
    check(e == 0, "DS-10");
    e = run_case(buf_a, 10000, buf_b, 0, "DS-10");
    check(e == 10000, "DS-10");
    /* DS-11: 編集列の置き場不足。必要件数を
     * 返し、その件数で再実行できること。 */
    {
        char *sa;
        char *sb;

        sa = "abcde";
        sb = "axcye";
        for (i = 0; i < 5; i++) {
            buf_a[i] = (unsigned char)sa[i];
            buf_b[i] = (unsigned char)sb[i];
        }
    }
    set_job(ops, 1, 90000);
    r = diffseq(buf_a, 5, buf_b, 5, &job);
    nops = job.ops_len;
    check(r == DIFFSEQ_BUFFER_TOO_SMALL, "DS-11");
    check(nops > 1, "DS-11");
    set_job(ops, nops, 90000);
    r = diffseq(buf_a, 5, buf_b, 5, &job);
    nops2 = job.ops_len;
    check(r == DIFFSEQ_OK && nops2 == nops, "DS-11");
    /* DS-12: 作業領域不足と不正引数 */
    set_job(ops, 40001, 10);
    r = diffseq(buf_a, 5, buf_b, 5, &job);
    check(r == DIFFSEQ_WORK_TOO_SMALL, "DS-12");
    check(diffseq_work_words(5, 5) > 10, "DS-12");
    set_job(ops, 40001, 90000);
    r = diffseq(NULL, 5, buf_b, 5, &job);
    check(r == DIFFSEQ_INVALID_ARGUMENT, "DS-12");
    r = diffseq(buf_a, 5, buf_b, 5, NULL);
    check(r == DIFFSEQ_INVALID_ARGUMENT, "DS-12");
    /* DS-13: 作業領域の必要量が入力長に比例
     * すること (線形空間)。 */
    check(diffseq_work_words(10000, 10000) <
        diffseq_work_words(20000, 20000), "DS-13");
    check(diffseq_work_words(20000, 20000) <
        2 * diffseq_work_words(10000, 10000) + 1000,
        "DS-13");
    /* DS-14: 共通要素が無い中規模入力 */
    for (i = 0; i < 500; i++) {
        buf_a[i] = (uint32_t)i + 1;
        buf_b[i] = (uint32_t)i + 100001;
    }
    e = run_case(buf_a, 500, buf_b, 500, "DS-14");
    check(e == 1000, "DS-14");

    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("%d FAILS\n", fails);
    return fails;
}
