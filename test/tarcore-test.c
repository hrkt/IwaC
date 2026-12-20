/* tarcore-test.c -- tar 核の単体テスト
 *
 * 主成果物である核 (libc/tarcore.c) を直接
 * 叩く。コマンド経由のテストとは分ける。
 * 入力は POSIX pax 仕様の ustar / pax
 * Interchange Format と GNU 形式の公開記述
 * から、このファイルの中で組み立てる。
 * ホスト tar との相互運用は
 * test/tar-host.py が受け持つ。
 *
 * ケース ID と根拠:
 * T0-01 ヘッダ往復 (ustar 欄の位置と長さ)
 * T0-02 prefix 分割と分割できない名前
 * T0-03 チェックサム不一致
 * T0-04 八進欄の上限と書き側の拒否
 * T0-05 base-256 (大きな uid、負の mtime)
 * T0-06 pax 'x' (path / size / mtime)
 * T0-07 pax 'g' と 'x' の優先順位
 * T0-08 GNU 'L' / 'K' 長い名前・リンク名
 * T0-09 未知 typeflag の読み飛ばし
 * T0-10 途中で切れた入力
 * T0-11 1バイト刻みの入力と小さい出力
 * T0-12 小さい出力での書きと決定性
 * T0-13 空アーカイブとブロッキング
 * T0-14 名前バッファ不足の印
 * T0-15 符号付きチェックサムの受け入れ
 * T0-16 magic 無し旧形式と typeflag '\0'
 * T0-17 gzip 核との直接接続 (tar.gz)
 * T0-18 壊れた pax レコード
 * T0-19 GNU 形式の magic
 * T0-20 データ大きさとゼロ埋め境界
 * T0-21 書き側の約束違反
 * T0-22 終端の後ろを消費しない
 * T0-23 pax size 上書き (ヘッダはダミー)
 * T0-24 block_size 0 の正確な長さ
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tarcore.h>
#include <deflate.h>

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

static unsigned char archive[32768];
static unsigned char archive2[32768];
static unsigned char name_buf[4096];
static unsigned char link_buf[4096];
static char collected_names[8192];
static unsigned char collected_data[8192];
static size_t collected_data_len;
static struct tar_member members[16];
static int member_count;
static tar_reader reader;
static tar_writer writer;

static void
member_init(struct tar_member *m, uint64_t size,
    int64_t mtime, uint32_t mode, int typeflag)
{
    memset(m, 0, sizeof(*m));
    m->num64[TAR_MEMBER_SIZE] = size;
    m->num64[TAR_MEMBER_MTIME] = (uint64_t)mtime;
    m->num[TAR_MEMBER_MODE] = mode;
    m->num[TAR_MEMBER_UID] = 1000;
    m->num[TAR_MEMBER_GID] = 100;
    m->num[TAR_MEMBER_TYPEFLAG] =
        (uint32_t)typeflag;
}

/* 書き側でメンバー1つを out へ出す。
 * out_chunk は tar_write_data へ渡す出力の
 * 刻み。成功で0。 */
static int
write_one(unsigned char *out, size_t *out_len,
    struct tar_member *m, char *name, char *link,
    unsigned char *data, size_t out_chunk)
{
    size_t pos;
    size_t used;
    size_t produced;
    int r;

    r = tar_write_header(&writer, m,
        (unsigned char *)name, strlen(name),
        (unsigned char *)link,
        link == NULL ? 0 : strlen(link));
    if (r != TAR_OK)
        return r;
    pos = 0;
    while (1) {
        r = tar_write_data(&writer,
            data == NULL ? out : data + pos,
            data == NULL ? 0 :
            (size_t)m->num64[TAR_MEMBER_SIZE] - pos,
            &used, out + *out_len, out_chunk,
            &produced);
        pos += used;
        *out_len = *out_len + produced;
        if (r == TAR_MEMBER_END)
            return TAR_OK;
        if (r < 0)
            return r;
        if (r == TAR_NEED_INPUT && used == 0 &&
            produced == 0)
            return -99;
    }
}

static int
write_finish(unsigned char *out, size_t *out_len,
    size_t out_chunk)
{
    size_t produced;
    int r;
    while (1) {
        r = tar_write_finish(&writer,
            out + *out_len, out_chunk, &produced);
        *out_len = *out_len + produced;
        if (r == TAR_STREAM_END)
            return TAR_OK;
        if (r < 0)
            return r;
    }
}

/* 読み側で全体を読む。名前は '|' 区切りで
 * collected_names へ、データは連結して
 * collected_data へ集める。in_chunk /
 * out_chunk は刻み (0 は全体 / 読み飛ばし)。
 * 戻り値は最後の tar_read の戻り値。 */
static int
read_all(unsigned char *buf, size_t len,
    size_t in_chunk, size_t out_chunk,
    size_t name_cap)
{
    struct tar_read_job job;
    unsigned char data_buf[64];
    size_t pos;
    size_t slice;
    size_t names_len;
    int finish;
    int r;
    int guard;

    tar_read_init(&reader, name_buf, name_cap,
        link_buf, sizeof(link_buf));
    member_count = 0;
    collected_data_len = 0;
    collected_names[0] = 0;
    names_len = 0;
    pos = 0;
    guard = 0;
    while (guard++ < 1000000) {
        slice = len - pos;
        if (in_chunk > 0 && slice > in_chunk)
            slice = in_chunk;
        finish = pos + slice >= len;
        r = tar_read(&reader, buf + pos, slice,
            finish, data_buf,
            out_chunk > sizeof(data_buf) ?
            sizeof(data_buf) : out_chunk, &job);
        pos += job.io[TAR_JOB_USED];
        if (r == TAR_HEADER) {
            if (member_count < 16)
                members[member_count] = job.member;
            member_count++;
            strcpy(collected_names + names_len,
                (char *)name_buf);
            names_len += strlen((char *)name_buf);
            collected_names[names_len++] = '|';
            collected_names[names_len] = 0;
        } else if (r == TAR_DATA) {
            memcpy(collected_data +
                collected_data_len, data_buf,
                job.io[TAR_JOB_PRODUCED]);
            collected_data_len +=
                job.io[TAR_JOB_PRODUCED];
        } else if (r == TAR_MEMBER_END) {
            continue;
        } else if (r == TAR_NEED_INPUT) {
            if (pos >= len && finish)
                return r;
            continue;
        } else {
            return r;
        }
    }
    return -99;
}

/* 手組みヘッダ用: 八進欄とチェックサムを
 * 仕様の表どおりに書く (核の書き側とは
 * 独立に組み立てるため)。 */
static void
put_octal(unsigned char *p, size_t width,
    uint64_t value)
{
    size_t i;
    p[width - 1] = 0;
    i = width - 1;
    while (i > 0) {
        i--;
        p[i] = (unsigned char)('0' + (value & 7));
        value = value >> 3;
    }
}

static void
fix_checksum(unsigned char *block, int signed_sum)
{
    size_t i;
    int64_t sum;
    for (i = 148; i < 156; i++)
        block[i] = ' ';
    sum = 0;
    for (i = 0; i < 512; i++) {
        if (signed_sum && block[i] >= 128)
            sum += (int64_t)block[i] - 256;
        else
            sum += block[i];
    }
    /* 6桁八進 + NUL + 空白 */
    block[155] = ' ';
    block[154] = 0;
    i = 154;
    while (i > 148) {
        i--;
        block[i] =
            (unsigned char)('0' + (sum & 7));
        sum = sum >> 3;
    }
}

/* magic_kind: 0=無し、1=ustar、2=GNU */
static void
make_header(unsigned char *block, char *name,
    int typeflag, uint64_t size, int magic_kind)
{
    memset(block, 0, 512);
    memcpy(block, name, strlen(name));
    put_octal(block + 100, 8, 0644);
    put_octal(block + 108, 8, 1000);
    put_octal(block + 116, 8, 100);
    put_octal(block + 124, 12, size);
    put_octal(block + 136, 12, 1234567);
    block[156] = (unsigned char)typeflag;
    if (magic_kind == 1) {
        memcpy(block + 257, "ustar", 5);
        block[263] = '0';
        block[264] = '0';
    } else if (magic_kind == 2) {
        memcpy(block + 257, "ustar ", 6);
        block[263] = ' ';
    }
    put_octal(block + 329, 8, 0);
    put_octal(block + 337, 8, 0);
    fix_checksum(block, 0);
}

static void
append_member(unsigned char *out, size_t *len,
    char *name, int typeflag, unsigned char *data,
    size_t size, int magic_kind)
{
    size_t padded;
    make_header(out + *len, name, typeflag, size,
        magic_kind);
    *len = *len + 512;
    if (size > 0)
        memcpy(out + *len, data, size);
    padded = (size + 511) / 512 * 512;
    memset(out + *len + size, 0, padded - size);
    *len = *len + padded;
}

static void
append_end(unsigned char *out, size_t *len)
{
    memset(out + *len, 0, 1024);
    *len = *len + 1024;
}

/* pax レコード「長さ キーワード=値\n」を
 * 組み立てる。長さはレコード全体を含む。 */
static size_t
make_pax_record(unsigned char *out, char *keyword,
    char *value)
{
    size_t body;
    size_t total;
    size_t digits;
    size_t pos;
    char num[32];

    body = strlen(keyword) + 1 + strlen(value) + 1;
    digits = 1;
    while (1) {
        total = digits + 1 + body;
        sprintf(num, "%d", (int)total);
        if (strlen(num) == digits)
            break;
        digits = strlen(num);
    }
    pos = 0;
    memcpy(out + pos, num, digits);
    pos += digits;
    out[pos++] = ' ';
    memcpy(out + pos, keyword, strlen(keyword));
    pos += strlen(keyword);
    out[pos++] = '=';
    memcpy(out + pos, value, strlen(value));
    pos += strlen(value);
    out[pos++] = '\n';
    return pos;
}

static char long_name[512];
static unsigned char pax_buf[2048];
static unsigned char gz_buf[32768];
static unsigned char plain_buf[32768];
static unsigned char window_buf[DEFLATE_WINDOW_SIZE];
static struct deflate_deflate_work deflate_work;
static struct gzip_deflate gz_deflate;
static struct gzip_inflate gz_inflate;
static unsigned char big_data[4096];

static void
fill_long_name(int total)
{
    int i;
    /* "aaaa.../bbbb..." の形で prefix 分割
     * できる長い名前を作る */
    for (i = 0; i < total; i++)
        long_name[i] = 'a';
    long_name[total / 2] = '/';
    long_name[total] = 0;
}

int
main(void)
{
    struct tar_member m;
    size_t len;
    size_t len2;
    int r;
    int i;

    checks = 0;
    fails = 0;
    for (i = 0; i < 4096; i++)
        big_data[i] = (unsigned char)(i % 251);

    /* T0-01 ヘッダ往復 */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 5, 1234567, 0755,
        TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "dir/a.txt",
        NULL, (unsigned char *)"hello", 4096);
    member_init(&m, 0, 1234568, 0755,
        TAR_TYPE_DIRECTORY);
    r += write_one(archive, &len, &m, "dir/",
        NULL, NULL, 4096);
    r += write_finish(archive, &len, 4096);
    check(r == 0, "T0-01a");
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 2, "T0-01b");
    check(strcmp(collected_names,
        "dir/a.txt|dir/|") == 0, "T0-01c");
    check(collected_data_len == 5 &&
        memcmp(collected_data, "hello", 5) == 0,
        "T0-01d");
    check(members[0].num[TAR_MEMBER_MODE] == 0755 &&
        members[0].num[TAR_MEMBER_UID] == 1000 &&
        members[0].num[TAR_MEMBER_GID] == 100 &&
        members[0].num64[TAR_MEMBER_MTIME] ==
        1234567 &&
        members[0].num[TAR_MEMBER_TYPEFLAG] ==
        TAR_TYPE_REGULAR, "T0-01e");

    /* T0-02 prefix 分割: 200文字 (分割可)、
     * 256文字境界、分割できない101文字、
     * リンク名101文字 */
    fill_long_name(200);
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 1, 1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, long_name,
        NULL, (unsigned char *)"x", 4096);
    r += write_finish(archive, &len, 4096);
    check(r == 0, "T0-02a");
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 1 &&
        members[0].num64[TAR_MEMBER_NAME_LEN] ==
        200, "T0-02b");
    check(strncmp(collected_names, long_name,
        200) == 0, "T0-02c");
    for (i = 0; i < 101; i++)
        long_name[i] = 'b';
    long_name[101] = 0;
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 1, 1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, long_name,
        NULL, (unsigned char *)"x", 4096);
    check(r == TAR_NAME_TOO_LONG, "T0-02d");
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 0, 1, 0777, TAR_TYPE_SYMLINK);
    r = write_one(archive, &len, &m, "link",
        long_name, NULL, 4096);
    check(r == TAR_NAME_TOO_LONG, "T0-02e");

    /* T0-03 チェックサム不一致 */
    len = 0;
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"hello", 5, 1);
    append_end(archive, &len);
    archive[10] = 'z';
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_CHECKSUM_ERROR, "T0-03");

    /* T0-04 八進上限: uid が 0o7777777 超え、
     * 負の mtime、大きな size の書き拒否 */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 1, 1, 0644, TAR_TYPE_REGULAR);
    m.num[TAR_MEMBER_UID] = 2097152;
    r = write_one(archive, &len, &m, "a.txt",
        NULL, (unsigned char *)"x", 4096);
    check(r == TAR_VALUE_TOO_LARGE, "T0-04a");
    tar_write_init(&writer, 0);
    member_init(&m, 1, -1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "a.txt",
        NULL, (unsigned char *)"x", 4096);
    check(r == TAR_VALUE_TOO_LARGE, "T0-04b");

    /* T0-05 base-256: uid=3000000 と
     * mtime=-100 を手組みで入れる */
    len = 0;
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"hello", 5, 1);
    append_end(archive, &len);
    memset(archive + 108, 0, 8);
    archive[108] = 0x80;
    archive[113] = (unsigned char)
        ((3000000 >> 16) & 255);
    archive[114] = (unsigned char)
        ((3000000 >> 8) & 255);
    archive[115] = (unsigned char)(3000000 & 255);
    memset(archive + 136, 0xff, 12);
    archive[147] = (unsigned char)(256 - 100);
    fix_checksum(archive, 0);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        members[0].num[TAR_MEMBER_UID] == 3000000,
        "T0-05a");
    check((int64_t)members[0].num64[TAR_MEMBER_MTIME]
        == -100, "T0-05b");

    /* T0-06 pax 'x': path / size / mtime の
     * 上書き。ヘッダの名前と size はダミー */
    len = 0;
    {
        size_t plen;
        plen = 0;
        plen += make_pax_record(pax_buf + plen,
            "path", "deep/pax-name.txt");
        plen += make_pax_record(pax_buf + plen,
            "size", "5");
        plen += make_pax_record(pax_buf + plen,
            "mtime", "1234567.5");
        plen += make_pax_record(pax_buf + plen,
            "comment", "ignored");
        append_member(archive, &len, "dummy",
            TAR_TYPE_PAX_EXTENDED, pax_buf, plen, 1);
    }
    append_member(archive, &len, "dummy",
        TAR_TYPE_REGULAR,
        (unsigned char *)"hello", 5, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 1, "T0-06a");
    check(strcmp(collected_names,
        "deep/pax-name.txt|") == 0, "T0-06b");
    check(members[0].num64[TAR_MEMBER_MTIME] ==
        1234567 &&
        collected_data_len == 5, "T0-06c");

    /* T0-07 pax 'g' は全メンバーへ、'x' は
     * 次のメンバーだけへ効いて 'g' に勝つ */
    len = 0;
    {
        size_t plen;
        plen = make_pax_record(pax_buf, "uid",
            "1111");
        append_member(archive, &len, "global",
            TAR_TYPE_PAX_GLOBAL, pax_buf, plen, 1);
        plen = make_pax_record(pax_buf, "uid",
            "2222");
        append_member(archive, &len, "dummy",
            TAR_TYPE_PAX_EXTENDED, pax_buf, plen,
            1);
    }
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"a", 1, 1);
    append_member(archive, &len, "b.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"b", 1, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 2 &&
        members[0].num[TAR_MEMBER_UID] == 2222 &&
        members[1].num[TAR_MEMBER_UID] == 1111,
        "T0-07");

    /* T0-08 GNU 'L' / 'K' */
    len = 0;
    fill_long_name(180);
    memcpy(pax_buf, long_name, 181);
    append_member(archive, &len, "././@LongLink",
        TAR_TYPE_GNU_LONGNAME, pax_buf, 181, 2);
    memcpy(pax_buf, "target-name", 12);
    append_member(archive, &len, "././@LongLink",
        TAR_TYPE_GNU_LONGLINK, pax_buf, 12, 2);
    append_member(archive, &len, "dummy",
        TAR_TYPE_SYMLINK, NULL, 0, 2);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 1 &&
        members[0].num64[TAR_MEMBER_NAME_LEN] ==
        180, "T0-08a");
    check(members[0].num64[TAR_MEMBER_LINK_LEN] ==
        11 &&
        strcmp((char *)link_buf,
        "target-name") == 0, "T0-08b");

    /* T0-09 未知 typeflag は size 分を
     * 読み飛ばして次へ進む */
    len = 0;
    append_member(archive, &len, "mystery",
        'Z', (unsigned char *)"0123456789", 10, 1);
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"hello", 5, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 2 &&
        (members[0].num[TAR_MEMBER_FLAGS] &
        TAR_MEMBER_UNKNOWN_TYPE) != 0, "T0-09");

    /* T0-10 途中で切れた入力: ヘッダ途中、
     * データ途中、終端なし、空入力 */
    len = 0;
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR, big_data, 2000, 1);
    append_end(archive, &len);
    r = read_all(archive, 300, 0, 64,
        sizeof(name_buf));
    check(r == TAR_TRUNCATED, "T0-10a");
    r = read_all(archive, 512 + 1000, 0, 64,
        sizeof(name_buf));
    check(r == TAR_TRUNCATED, "T0-10b");
    r = read_all(archive, len - 1024, 0, 64,
        sizeof(name_buf));
    check(r == TAR_TRUNCATED, "T0-10c");
    r = read_all(archive, 0, 0, 64,
        sizeof(name_buf));
    check(r == TAR_TRUNCATED, "T0-10d");

    /* T0-11 1バイト刻み入力・3バイト出力でも
     * 同じ結果になる (pax 含む) */
    len = 0;
    {
        size_t plen;
        plen = make_pax_record(pax_buf, "path",
            "streamed.txt");
        append_member(archive, &len, "dummy",
            TAR_TYPE_PAX_EXTENDED, pax_buf, plen,
            1);
    }
    append_member(archive, &len, "dummy",
        TAR_TYPE_REGULAR, big_data, 2000, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 1, 3,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 1 &&
        strcmp(collected_names,
        "streamed.txt|") == 0, "T0-11a");
    check(collected_data_len == 2000 &&
        memcmp(collected_data, big_data, 2000) == 0,
        "T0-11b");

    /* T0-12 小さい出力刻みで書いても同じ
     * バイト列になり、繰り返しても同じ
     * (決定的) */
    tar_write_init(&writer, 10240);
    len = 0;
    member_init(&m, 2000, 42, 0644,
        TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "a.bin",
        NULL, big_data, 4096);
    r += write_finish(archive, &len, 4096);
    tar_write_init(&writer, 10240);
    len2 = 0;
    r += write_one(archive2, &len2, &m, "a.bin",
        NULL, big_data, 7);
    r += write_finish(archive2, &len2, 7);
    check(r == 0 && len == len2 &&
        memcmp(archive, archive2, len) == 0,
        "T0-12");

    /* T0-13 空アーカイブとブロッキング
     * (10240 の倍数までゼロ埋め) */
    tar_write_init(&writer, 10240);
    len = 0;
    r = write_finish(archive, &len, 4096);
    check(r == 0 && len == 10240, "T0-13a");
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 0, "T0-13b");

    /* T0-14 名前バッファ不足は切り詰め印と
     * 本来の長さで知らせる */
    len = 0;
    append_member(archive, &len,
        "a-very-long-member-name.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"x", 1, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64, 8);
    check(r == TAR_STREAM_END &&
        (members[0].num[TAR_MEMBER_FLAGS] &
        TAR_MEMBER_NAME_TRUNCATED) != 0 &&
        members[0].num64[TAR_MEMBER_NAME_LEN] ==
        27, "T0-14");

    /* T0-15 符号付きチェックサム (名前の
     * バイトが 128 以上) も受け入れる */
    len = 0;
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"x", 1, 1);
    append_end(archive, &len);
    archive[0] = 0xe3;
    archive[1] = 0x81;
    archive[2] = 0x82;
    fix_checksum(archive, 1);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 1, "T0-15");

    /* T0-16 magic 無し旧形式、typeflag '\0' */
    len = 0;
    append_member(archive, &len, "old.txt", 0,
        (unsigned char *)"old", 3, 0);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        members[0].num[TAR_MEMBER_TYPEFLAG] ==
        TAR_TYPE_REGULAR &&
        collected_data_len == 3, "T0-16");

    /* T0-17 tar 核と gzip 核を直接つないで
     * tar.gz を組み、戻す。外部プロセスは
     * 使わない BSD 系の形の実証。 */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 2000, 42, 0644,
        TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "a.bin",
        NULL, big_data, 4096);
    r += write_finish(archive, &len, 4096);
    check(r == 0, "T0-17a");
    {
        size_t pos;
        size_t used;
        size_t produced;
        size_t gz_len;
        size_t plain_len;
        int gr;
        gzip_deflate_init(&gz_deflate,
            &deflate_work, 0, NULL, 0);
        pos = 0;
        gz_len = 0;
        gr = DEFLATE_NEED_INPUT;
        while (gr != DEFLATE_STREAM_END) {
            gr = gzip_deflate(&gz_deflate,
                archive + pos, len - pos,
                pos >= len, &used,
                gz_buf + gz_len, 1024, &produced);
            pos += used;
            gz_len += produced;
            if (gr < 0)
                break;
        }
        check(gr == DEFLATE_STREAM_END &&
            gz_buf[0] == 0x1f && gz_buf[1] == 0x8b,
            "T0-17b");
        gzip_inflate_init(&gz_inflate, window_buf);
        pos = 0;
        plain_len = 0;
        gr = DEFLATE_NEED_INPUT;
        while (gr != DEFLATE_STREAM_END) {
            gr = gzip_inflate(&gz_inflate,
                gz_buf + pos, gz_len - pos,
                pos >= gz_len, &used,
                plain_buf + plain_len, 1024,
                &produced);
            pos += used;
            plain_len += produced;
            if (gr < 0)
                break;
        }
        check(gr == DEFLATE_STREAM_END &&
            plain_len == len &&
            memcmp(plain_buf, archive, len) == 0,
            "T0-17c");
        r = read_all(plain_buf, plain_len, 0, 64,
            sizeof(name_buf));
        check(r == TAR_STREAM_END &&
            member_count == 1 &&
            collected_data_len == 2000, "T0-17d");
    }

    /* T0-18 壊れた pax レコード: 長さが
     * 合わない、改行で終わらない */
    len = 0;
    memcpy(pax_buf, "99 path=x\n", 10);
    append_member(archive, &len, "dummy",
        TAR_TYPE_PAX_EXTENDED, pax_buf, 10, 1);
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"x", 1, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_FORMAT_ERROR, "T0-18a");
    len = 0;
    memcpy(pax_buf, "10 path=xX", 10);
    append_member(archive, &len, "dummy",
        TAR_TYPE_PAX_EXTENDED, pax_buf, 10, 1);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_FORMAT_ERROR, "T0-18b");

    /* T0-19 GNU 形式の magic */
    len = 0;
    append_member(archive, &len, "gnu.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"gnu", 3, 2);
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        strcmp(collected_names, "gnu.txt|") == 0,
        "T0-19");

    /* T0-20 大きさ 0 / 511 / 512 / 513 の
     * ゼロ埋め境界 */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 0, 1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "s0",
        NULL, NULL, 4096);
    member_init(&m, 511, 1, 0644,
        TAR_TYPE_REGULAR);
    r += write_one(archive, &len, &m, "s511",
        NULL, big_data, 4096);
    member_init(&m, 512, 1, 0644,
        TAR_TYPE_REGULAR);
    r += write_one(archive, &len, &m, "s512",
        NULL, big_data, 4096);
    member_init(&m, 513, 1, 0644,
        TAR_TYPE_REGULAR);
    r += write_one(archive, &len, &m, "s513",
        NULL, big_data, 4096);
    r += write_finish(archive, &len, 4096);
    check(r == 0 &&
        len == 512 * 4 + 512 * 4 + 1024, "T0-20a");
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        member_count == 4 &&
        collected_data_len == 511 + 512 + 513,
        "T0-20b");

    /* T0-21 書き側の約束違反: ディレクトリに
     * size、pax typeflag の書き、空の名前 */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 10, 1, 0755,
        TAR_TYPE_DIRECTORY);
    r = write_one(archive, &len, &m, "dir/",
        NULL, big_data, 4096);
    check(r == TAR_INVALID_ARGUMENT, "T0-21a");
    tar_write_init(&writer, 0);
    member_init(&m, 0, 1, 0644,
        TAR_TYPE_PAX_EXTENDED);
    r = write_one(archive, &len, &m, "x",
        NULL, NULL, 4096);
    check(r == TAR_INVALID_ARGUMENT, "T0-21b");
    tar_write_init(&writer, 0);
    member_init(&m, 0, 1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "",
        NULL, NULL, 4096);
    check(r == TAR_INVALID_ARGUMENT, "T0-21c");

    /* T0-22 終端ゼロブロックの後ろは
     * 消費しない */
    len = 0;
    append_member(archive, &len, "a.txt",
        TAR_TYPE_REGULAR,
        (unsigned char *)"x", 1, 1);
    append_end(archive, &len);
    memset(archive + len, 0, 5120);
    {
        struct tar_read_job job;
        unsigned char data_buf[64];
        size_t pos;
        tar_read_init(&reader, name_buf,
            sizeof(name_buf), link_buf,
            sizeof(link_buf));
        pos = 0;
        r = TAR_NEED_INPUT;
        while (r != TAR_STREAM_END && r >= 0) {
            r = tar_read(&reader, archive + pos,
                len + 5120 - pos, 1, data_buf,
                sizeof(data_buf), &job);
            pos += job.io[TAR_JOB_USED];
        }
        check(r == TAR_STREAM_END && pos == len,
            "T0-22");
    }

    /* T0-23 pax size 上書き: ヘッダの size は
     * 0 でもデータは pax の size 分読む */
    len = 0;
    {
        size_t plen;
        plen = make_pax_record(pax_buf, "size",
            "5");
        append_member(archive, &len, "dummy",
            TAR_TYPE_PAX_EXTENDED, pax_buf, plen,
            1);
    }
    make_header(archive + len, "a.txt",
        TAR_TYPE_REGULAR, 0, 1);
    len += 512;
    memcpy(archive + len, "hello", 5);
    memset(archive + len + 5, 0, 507);
    len += 512;
    append_end(archive, &len);
    r = read_all(archive, len, 0, 64,
        sizeof(name_buf));
    check(r == TAR_STREAM_END &&
        collected_data_len == 5 &&
        memcmp(collected_data, "hello", 5) == 0,
        "T0-23");

    /* T0-24 block_size 0 は終端1024だけ */
    tar_write_init(&writer, 0);
    len = 0;
    member_init(&m, 1, 1, 0644, TAR_TYPE_REGULAR);
    r = write_one(archive, &len, &m, "a.txt",
        NULL, (unsigned char *)"x", 4096);
    r += write_finish(archive, &len, 4096);
    check(r == 0 && len == 512 + 512 + 1024,
        "T0-24");

    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("%d FAILS\n", fails);
    exit(fails);
    return fails;
}
