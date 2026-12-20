/* patchcore-test.c -- patch 核の単体テスト
 *
 * ケース ID と根拠:
 * PC-01 unified 基本 (POSIX patch: unified 形式)
 * PC-02 normal 基本 (POSIX patch: normal 形式)
 * PC-03 offset 走査 (POSIX: 前後を走査する)
 * PC-04 fuzz (POSIX: 文脈の両端を落とす)
 * PC-05 逆適用 (POSIX: -R)
 * PC-06 作成・削除判定 (/dev/null と git ヘッダ)
 * PC-07 末尾改行なし (unified 形式の印)
 * PC-08 壊れたパッチ (解析エラー)
 * PC-09 未対応の明示 (rename / binary / 引用パス)
 * PC-10 置き場不足と件数の事前取得 (自前判断)
 * PC-11 reject (合わない hunk、他は適用)
 * PC-12 複数ファイルとごみの読み飛ばし
 * 入力はすべてこのファイル内の文字列で作る。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <patchcore.h>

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

static struct patch_file files[8];
static struct patch_hunk hunks[16];
static struct patch_line plines[256];
static struct patch_line target[256];
static struct patch_line out[512];
static char outbuf[8192];

static int
parse(char *text, struct patch_parse_job *job)
{
    job->files = files;
    job->files_cap = 8;
    job->hunks = hunks;
    job->hunks_cap = 16;
    job->lines = plines;
    job->lines_cap = 256;
    return patch_parse((unsigned char *)text,
        strlen(text), job);
}

static size_t
split_target(char *text)
{
    size_t n;
    size_t start;
    size_t i;
    size_t len;

    len = strlen(text);
    n = 0;
    start = 0;
    for (i = 0; i < len; i++) {
        if (text[i] == '\n') {
            target[n].text.ptr =
                (unsigned char *)text + start;
            target[n].text.len = i - start;
            target[n].has_newline = 1;
            target[n].kind = PATCH_LINE_CONTEXT;
            n++;
            start = i + 1;
        }
    }
    if (start < len) {
        target[n].text.ptr =
            (unsigned char *)text + start;
        target[n].text.len = len - start;
        target[n].has_newline = 0;
        target[n].kind = PATCH_LINE_CONTEXT;
        n++;
    }
    return n;
}

static char *
join_out(struct patch_apply_job *job)
{
    size_t pos;
    size_t i;
    size_t j;

    pos = 0;
    for (i = 0; i < job->out_len; i++) {
        for (j = 0; j < out[i].text.len; j++)
            outbuf[pos++] = (char)out[i].text.ptr[j];
        if (out[i].has_newline)
            outbuf[pos++] = '\n';
    }
    outbuf[pos] = 0;
    return outbuf;
}

static int
apply_first(char *patch_text, char *target_text,
    int reverse, char *expect, char *cid)
{
    struct patch_parse_job pjob;
    struct patch_apply_job ajob;
    size_t n;
    int rc;

    rc = parse(patch_text, &pjob);
    check(rc == PATCH_OK && pjob.files_len >= 1, cid);
    if (rc != PATCH_OK || pjob.files_len < 1)
        return -1;
    n = split_target(target_text);
    ajob.out = out;
    ajob.out_cap = 512;
    ajob.reverse = reverse;
    ajob.max_fuzz = 2;
    rc = patch_apply(target, n, &files[0], hunks,
        plines, &ajob);
    check(rc == PATCH_OK, cid);
    check(strcmp(join_out(&ajob), expect) == 0, cid);
    return (int)ajob.rejected;
}

int
main(void)
{
    struct patch_parse_job pjob;
    int rc;
    int rejected;

    /* PC-01 unified 基本 */
    rejected = apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1,3 +1,3 @@\n"
        " alpha\n-beta\n+BETA\n gamma\n",
        "alpha\nbeta\ngamma\n", 0,
        "alpha\nBETA\ngamma\n", "PC-01");
    check(rejected == 0, "PC-01");

    /* PC-02 normal 基本 (変更・追加・削除) */
    rejected = apply_first(
        "2c2\n< beta\n---\n> BETA\n",
        "alpha\nbeta\ngamma\n", 0,
        "alpha\nBETA\ngamma\n", "PC-02");
    check(rejected == 0, "PC-02");
    apply_first("1a2\n> inserted\n",
        "alpha\ngamma\n", 0,
        "alpha\ninserted\ngamma\n", "PC-02");
    apply_first("2d1\n< beta\n",
        "alpha\nbeta\ngamma\n", 0,
        "alpha\ngamma\n", "PC-02");

    /* PC-03 offset: 対象の前後に行が増えている */
    rejected = apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1,3 +1,3 @@\n"
        " alpha\n-beta\n+BETA\n gamma\n",
        "head1\nhead2\nalpha\nbeta\ngamma\ntail\n",
        0,
        "head1\nhead2\nalpha\nBETA\ngamma\ntail\n",
        "PC-03");
    check(rejected == 0 && hunks[0].offset == 2,
        "PC-03");

    /* PC-04 fuzz: 文脈の両端が違う */
    rejected = apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1,5 +1,5 @@\n"
        " c1\n c2\n-beta\n+BETA\n c3\n c4\n",
        "X1\nc2\nbeta\nc3\nX4\n", 0,
        "X1\nc2\nBETA\nc3\nX4\n", "PC-04");
    check(rejected == 0 && hunks[0].fuzz == 1,
        "PC-04");

    /* PC-05 逆適用 */
    rejected = apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1,3 +1,3 @@\n"
        " alpha\n-beta\n+BETA\n gamma\n",
        "alpha\nBETA\ngamma\n", 1,
        "alpha\nbeta\ngamma\n", "PC-05");
    check(rejected == 0, "PC-05");

    /* PC-06 作成・削除判定 */
    rc = parse(
        "--- /dev/null\n+++ b/new\n"
        "@@ -0,0 +1 @@\n+hello\n", &pjob);
    check(rc == PATCH_OK &&
        (files[0].flags & PATCH_FILE_CREATE) != 0,
        "PC-06");
    rc = parse(
        "diff --git a/old b/old\n"
        "deleted file mode 100644\n"
        "--- a/old\n+++ /dev/null\n"
        "@@ -1 +0,0 @@\n-bye\n", &pjob);
    check(rc == PATCH_OK &&
        (files[0].flags & PATCH_FILE_DELETE) != 0,
        "PC-06");
    apply_first(
        "--- /dev/null\n+++ b/new\n"
        "@@ -0,0 +1,2 @@\n+one\n+two\n",
        "", 0, "one\ntwo\n", "PC-06");

    /* PC-07 末尾改行なし */
    apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1 +1 @@\n-old\n"
        "\\ No newline at end of file\n"
        "+new\n"
        "\\ No newline at end of file\n",
        "old", 0, "new", "PC-07");
    apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1 +1 @@\n-old\n+new\n"
        "\\ No newline at end of file\n",
        "old\n", 0, "new", "PC-07");

    /* PC-08 壊れたパッチ */
    rc = parse("--- a/f\n+++ b/f\n@@ -x +1 @@\n",
        &pjob);
    check(rc == PATCH_PARSE_ERROR, "PC-08");
    rc = parse(
        "--- a/f\n+++ b/f\n@@ -1,3 +1 @@\n only\n",
        &pjob);
    check(rc == PATCH_PARSE_ERROR, "PC-08");
    rc = parse("just some text\nno patch here\n",
        &pjob);
    check(rc == PATCH_OK && pjob.files_len == 0,
        "PC-08");

    /* PC-09 未対応の明示 */
    rc = parse(
        "diff --git a/x b/y\n"
        "rename from x\nrename to y\n", &pjob);
    check(rc == PATCH_OK &&
        files[0].unsupported ==
        PATCH_UNSUPPORTED_RENAME, "PC-09");
    rc = parse(
        "diff --git a/x b/x\n"
        "Binary files a/x and b/x differ\n", &pjob);
    check(rc == PATCH_OK &&
        files[0].unsupported ==
        PATCH_UNSUPPORTED_BINARY, "PC-09");
    rc = parse(
        "diff --git \"a/x y\" \"b/x y\"\n", &pjob);
    check(rc == PATCH_OK &&
        files[0].unsupported ==
        PATCH_UNSUPPORTED_QUOTED_PATH, "PC-09");

    /* PC-10 置き場不足と件数の事前取得 */
    pjob.files = NULL;
    pjob.files_cap = 0;
    pjob.hunks = NULL;
    pjob.hunks_cap = 0;
    pjob.lines = NULL;
    pjob.lines_cap = 0;
    rc = patch_parse((unsigned char *)
        "--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n",
        strlen("--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n"),
        &pjob);
    check(rc == PATCH_BUFFER_TOO_SMALL &&
        pjob.files_len == 1 && pjob.hunks_len == 1 &&
        pjob.lines_len == 2, "PC-10");

    /* PC-11 reject: 1つ合わず、もう1つは当たる */
    rejected = apply_first(
        "--- a/f\n+++ b/f\n"
        "@@ -1,3 +1,3 @@\n"
        " alpha\n-beta\n+BETA\n gamma\n"
        "@@ -5,3 +5,3 @@\n"
        " delta\n-epsilon\n+EPSILON\n zeta\n",
        "alpha\nbeta\ngamma\ndelta\nWRONG\nzeta\n",
        0,
        "alpha\nBETA\ngamma\ndelta\nWRONG\nzeta\n",
        "PC-11");
    check(rejected == 1, "PC-11");

    /* PC-12 複数ファイルとごみの読み飛ばし */
    rc = parse(
        "Subject: a change\n\nbody text\n"
        "diff --git a/one b/one\n"
        "index 111..222 100644\n"
        "--- a/one\n+++ b/one\n"
        "@@ -1 +1 @@\n-a\n+A\n"
        "diff --git a/two b/two\n"
        "new file mode 100644\n"
        "--- /dev/null\n+++ b/two\n"
        "@@ -0,0 +1 @@\n+new\n", &pjob);
    check(rc == PATCH_OK && pjob.files_len == 2 &&
        pjob.hunks_len == 2, "PC-12");
    check((files[1].flags & PATCH_FILE_CREATE) != 0,
        "PC-12");

    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("FAILURES %d of %d\n", fails, checks);
    return fails == 0 ? 0 : 1;
}
