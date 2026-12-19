/* deflate-test.c -- DEFLATE / gzip 核の単体テスト
 *
 * 主成果物である核 (libc/deflate.c) を直接叩く。
 * コマンド経由のテストとは分ける。入力は RFC
 * 1951 / 1952 の記述からこのファイルの中で
 * 組み立てる。ホスト gzip との相互運用は
 * test/deflate-host.py が受け持つ。
 *
 * ケース ID と根拠の節は doc/compression-design.md
 * の D0-01 から D0-36 と D1-01 から D1-20 に
 * 対応する。
 */
#include <stdio.h>
#include <string.h>
#include <deflate.h>

static int fails;
static int checks;
static unsigned char window_buf[DEFLATE_WINDOW_SIZE];
static unsigned char in_buf[70000];
static unsigned char out_buf[140000];
static unsigned char expect_buf[70000];
static unsigned char comp_buf[140000];
static unsigned char comp2_buf[140000];
static struct deflate_deflate_work deflate_work;
static unsigned char *test_name;
static uint32_t test_mtime;
static unsigned char raw_buf[70000];
static unsigned char plain_buf[70000];

static void
check(int cond, char *id)
{
    checks++;
    if (!cond) {
        printf("FAIL %s\n", id);
        fails++;
    }
}

/* ビット列の書き手。RFC 1951 §3.1.1: 通常の要素は
 * 下位ビットから、Huffman 符号は上位ビットから。 */
struct writer {
    unsigned char *buf;
    long bitpos;
};

static void
w_init(struct writer *w, unsigned char *buf)
{
    long i;
    w->buf = buf;
    w->bitpos = 0;
    for (i = 0; i < 70000; i++)
        buf[i] = 0;
}

static void
w_bits(struct writer *w, long value, int n)
{
    int i;
    long pos;
    unsigned char *buf;
    buf = w->buf;
    pos = w->bitpos;
    for (i = 0; i < n; i++) {
        if ((value >> i) & 1)
            buf[pos / 8] = buf[pos / 8] | (1 << (pos % 8));
        pos = pos + 1;
    }
    w->bitpos = pos;
}

static void
w_code(struct writer *w, long code, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--)
        w_bits(w, (code >> i) & 1, 1);
}

static long
w_len(struct writer *w)
{
    return (w->bitpos + 7) / 8;
}

static void
w_align(struct writer *w)
{
    while (w->bitpos % 8 != 0)
        w_bits(w, 0, 1);
}

static void
w_byte(struct writer *w, int b)
{
    unsigned char *buf;
    w_align(w);
    buf = w->buf;
    buf[w->bitpos / 8] = (unsigned char)b;
    w->bitpos = w->bitpos + 8;
}

/* 符号長から正準符号を割り当てる (RFC 1951
 * §3.2.2)。核の復号とは独立に、テスト側でも
 * 同じ規則で符号化する。 */
static void
canonical_codes(int *lengths, int n, int *codes)
{
    int count[16];
    int next[16];
    int i;
    int len;
    int code;
    for (len = 0; len < 16; len++) {
        count[len] = 0;
        next[len] = 0;
    }
    for (i = 0; i < n; i++) {
        codes[i] = 0;
        if (lengths[i] != 0)
            count[lengths[i]]++;
    }
    code = 0;
    for (len = 1; len < 16; len++) {
        code = (code + count[len - 1]) * 2;
        next[len] = code;
    }
    for (i = 0; i < n; i++) {
        if (lengths[i] != 0) {
            codes[i] = next[lengths[i]];
            next[lengths[i]]++;
        }
    }
}

/* RFC 1951 §3.2.6: 固定 Huffman の符号長 */
static void
fixed_lengths(int *lit, int *dist)
{
    int i;
    for (i = 0; i < 288; i++) {
        if (i < 144)
            lit[i] = 8;
        else if (i < 256)
            lit[i] = 9;
        else if (i < 280)
            lit[i] = 7;
        else
            lit[i] = 8;
    }
    for (i = 0; i < 32; i++)
        dist[i] = 5;
}

static void
w_symbol(struct writer *w, int *lengths, int *codes, int sym)
{
    w_code(w, codes[sym], lengths[sym]);
}

/* RFC 1951 §3.2.5: 長さ・距離の基準値と追加ビット */
static int
len_extra(int sym)
{
    if (sym < 265 || sym == 285)
        return 0;
    return (sym - 261) / 4;
}

static int
len_base(int sym)
{
    int group;
    int rest;
    if (sym == 285)
        return 258;
    if (sym < 265)
        return 3 + (sym - 257);
    group = (sym - 265) / 4;
    rest = (sym - 265) % 4;
    return 3 + (1 << (group + 3)) + rest * (1 << (group + 1));
}

static int
dist_extra(int sym)
{
    if (sym < 4)
        return 0;
    return sym / 2 - 1;
}

static int
dist_base(int sym)
{
    int group;
    int rest;
    if (sym < 4)
        return 1 + sym;
    group = (sym - 4) / 2;
    rest = (sym - 4) % 2;
    return 1 + (1 << (group + 2)) + rest * (1 << (group + 1));
}

static void
w_match(struct writer *w, int *ll, int *lc,
    int *dl, int *dc, int length, int distance)
{
    int sym;
    for (sym = 257; sym <= 285; sym++) {
        if (length >= len_base(sym) &&
            length < len_base(sym) + (1 << len_extra(sym)))
            break;
    }
    w_symbol(w, ll, lc, sym);
    w_bits(w, length - len_base(sym), len_extra(sym));
    for (sym = 0; sym <= 29; sym++) {
        if (distance >= dist_base(sym) &&
            distance < dist_base(sym) + (1 << dist_extra(sym)))
            break;
    }
    w_symbol(w, dl, dc, sym);
    w_bits(w, distance - dist_base(sym), dist_extra(sym));
}

/* 核を chunk 単位で回す。戻り値は最終状態、
 * out_len には出力長。chunk が 0 なら一括。 */
static int
run_raw(long in_len, long *out_len, long in_chunk,
    long out_chunk)
{
    static struct deflate_inflate st;
    long in_pos;
    long produced_total;
    size_t used;
    size_t produced;
    size_t offer;
    size_t cap;
    int finish;
    int r;

    deflate_inflate_init(&st, window_buf);
    in_pos = 0;
    produced_total = 0;
    r = DEFLATE_NEED_INPUT;
    while (r != DEFLATE_STREAM_END) {
        offer = in_len - in_pos;
        if (in_chunk > 0 && offer > (size_t)in_chunk)
            offer = in_chunk;
        finish = in_pos + (long)offer >= in_len;
        cap = 140000 - produced_total;
        if (out_chunk > 0 && cap > (size_t)out_chunk)
            cap = out_chunk;
        r = deflate_inflate(&st, in_buf + in_pos, offer,
            finish, &used, out_buf + produced_total, cap,
            &produced);
        in_pos += used;
        produced_total += produced;
        if (r < 0)
            break;
        if (r == DEFLATE_NEED_INPUT && finish)
            break;
        if (used == 0 && produced == 0 &&
            r == DEFLATE_NEED_INPUT && !finish)
            break;
    }
    *out_len = produced_total;
    return r;
}

static int
run_gzip(long in_len, long *out_len, long in_chunk,
    long out_chunk)
{
    static struct gzip_inflate st;
    long in_pos;
    long produced_total;
    size_t used;
    size_t produced;
    size_t offer;
    size_t cap;
    int finish;
    int r;

    gzip_inflate_init(&st, window_buf);
    in_pos = 0;
    produced_total = 0;
    r = DEFLATE_NEED_INPUT;
    while (r != DEFLATE_STREAM_END) {
        offer = in_len - in_pos;
        if (in_chunk > 0 && offer > (size_t)in_chunk)
            offer = in_chunk;
        finish = in_pos + (long)offer >= in_len;
        cap = 140000 - produced_total;
        if (out_chunk > 0 && cap > (size_t)out_chunk)
            cap = out_chunk;
        r = gzip_inflate(&st, in_buf + in_pos, offer,
            finish, &used, out_buf + produced_total, cap,
            &produced);
        in_pos += used;
        produced_total += produced;
        if (r < 0)
            break;
        if (r == DEFLATE_NEED_INPUT && finish)
            break;
        if (used == 0 && produced == 0 &&
            r == DEFLATE_NEED_INPUT && !finish)
            break;
    }
    *out_len = produced_total;
    return r;
}

static int out_equals(long out_len, long expect_len);

/* 圧縮側の核を chunk 単位で回す。plain_buf の
 * plain_len バイトを dst へ圧縮する。gzip が真
 * なら gzip 包み、偽なら raw DEFLATE。 */
static int
run_deflate(long plain_len, unsigned char *dst,
    long *comp_len, long in_chunk, long out_chunk,
    int gzip, int max_chain)
{
    static struct deflate_deflate dst_st;
    static struct gzip_deflate gz_st;
    long in_pos;
    long produced_total;
    size_t used;
    size_t produced;
    size_t offer;
    size_t cap;
    int finish;
    int r;
    long guard;

    if (gzip)
        gzip_deflate_init(&gz_st, &deflate_work,
            test_mtime, test_name, max_chain);
    else
        deflate_deflate_init(&dst_st, &deflate_work,
            max_chain);
    in_pos = 0;
    produced_total = 0;
    r = DEFLATE_NEED_INPUT;
    guard = 0;
    while (r != DEFLATE_STREAM_END) {
        guard = guard + 1;
        if (guard > 1000000)
            break;
        offer = plain_len - in_pos;
        if (in_chunk > 0 && offer > (size_t)in_chunk)
            offer = in_chunk;
        finish = in_pos + (long)offer >= plain_len;
        cap = 140000 - produced_total;
        if (out_chunk > 0 && cap > (size_t)out_chunk)
            cap = out_chunk;
        if (gzip)
            r = gzip_deflate(&gz_st, plain_buf + in_pos,
                offer, finish, &used,
                dst + produced_total, cap, &produced);
        else
            r = deflate_deflate(&dst_st,
                plain_buf + in_pos, offer, finish, &used,
                dst + produced_total, cap, &produced);
        in_pos += used;
        produced_total += produced;
        if (r < 0)
            break;
        if (r == DEFLATE_NEED_INPUT && finish)
            break;
    }
    *comp_len = produced_total;
    return r;
}

/* plain_buf を圧縮し、段0の伸長で戻して一致を
 * 見る。expect_buf には plain と同じ内容を
 * 入れておくこと。 */
static int
roundtrip(long plain_len, int gzip)
{
    long comp_len;
    long out_len;
    long i;
    int r;
    r = run_deflate(plain_len, comp_buf, &comp_len,
        0, 0, gzip, 0);
    if (r != DEFLATE_STREAM_END || comp_len > 70000)
        return 0;
    for (i = 0; i < comp_len; i++)
        in_buf[i] = comp_buf[i];
    if (gzip)
        r = run_gzip(comp_len, &out_len, 0, 0);
    else
        r = run_raw(comp_len, &out_len, 0, 0);
    return r == DEFLATE_STREAM_END &&
        out_equals(out_len, plain_len);
}

static void
fill_random(long len, uint32_t seed)
{
    long i;
    uint32_t x;
    x = seed;
    for (i = 0; i < len; i++) {
        x = x * 1664525 + 1013904223;
        plain_buf[i] = (unsigned char)(x >> 24);
        expect_buf[i] = plain_buf[i];
    }
}

static int
out_equals(long out_len, long expect_len)
{
    long i;
    if (out_len != expect_len)
        return 0;
    for (i = 0; i < out_len; i++) {
        if (out_buf[i] != expect_buf[i])
            return 0;
    }
    return 1;
}

/* 無圧縮ブロックを書く (RFC 1951 §3.2.4) */
static void
w_stored(struct writer *w, int final_block,
    unsigned char *data, long len, int bad_nlen)
{
    long i;
    w_bits(w, final_block, 1);
    w_bits(w, 0, 2);
    w_align(w);
    w_byte(w, len & 0xff);
    w_byte(w, (len >> 8) & 0xff);
    if (bad_nlen)
        len = len ^ 1;
    w_byte(w, (~len) & 0xff);
    w_byte(w, ((~len) >> 8) & 0xff);
    for (i = 0; i < len; i++)
        w_byte(w, data[i]);
}

/* 固定 Huffman ブロックの開始 (RFC 1951 §3.2.6) */
static void
w_fixed_begin(struct writer *w, int final_block,
    int *ll, int *lc, int *dl, int *dc)
{
    fixed_lengths(ll, dl);
    canonical_codes(ll, 288, lc);
    canonical_codes(dl, 32, dc);
    w_bits(w, final_block, 1);
    w_bits(w, 1, 2);
}

/* gzip メンバーを組み立てる (RFC 1952 §2.3)。
 * flags の任意欄は固定の内容で入れる。
 * corrupt: 1=CRC 不一致、2=ISIZE 不一致、
 * 3=FHCRC 不一致。戻り値は全体の長さ。 */
static long
build_gzip(unsigned char *dst, unsigned char *raw,
    long raw_len, unsigned char *plain, long plain_len,
    int flags, int corrupt)
{
    long pos;
    long i;
    uint32_t crc;
    uint32_t hcrc;

    pos = 0;
    dst[pos++] = 0x1f;
    dst[pos++] = 0x8b;
    dst[pos++] = 8;
    dst[pos++] = flags;
    dst[pos++] = 0; dst[pos++] = 0;
    dst[pos++] = 0; dst[pos++] = 0;
    dst[pos++] = 0;
    dst[pos++] = 255;
    if (flags & 4) {
        /* FEXTRA: 副欄 1 個 (RFC 1952 §2.3.1.1) */
        dst[pos++] = 6; dst[pos++] = 0;
        dst[pos++] = 'A'; dst[pos++] = 'B';
        dst[pos++] = 2; dst[pos++] = 0;
        dst[pos++] = 'x'; dst[pos++] = 'y';
    }
    if (flags & 8) {
        char *name;
        name = "name.txt";
        for (i = 0; name[i] != 0; i++)
            dst[pos++] = name[i];
        dst[pos++] = 0;
    }
    if (flags & 16) {
        char *comment;
        comment = "comment";
        for (i = 0; comment[i] != 0; i++)
            dst[pos++] = comment[i];
        dst[pos++] = 0;
    }
    if (flags & 2) {
        hcrc = deflate_crc32(0, dst, pos) & 0xffff;
        if (corrupt == 3)
            hcrc = hcrc ^ 1;
        dst[pos++] = hcrc & 0xff;
        dst[pos++] = (hcrc >> 8) & 0xff;
    }
    for (i = 0; i < raw_len; i++)
        dst[pos++] = raw[i];
    crc = deflate_crc32(0, plain, plain_len);
    if (corrupt == 1)
        crc = crc ^ 1;
    dst[pos++] = crc & 0xff;
    dst[pos++] = (crc >> 8) & 0xff;
    dst[pos++] = (crc >> 16) & 0xff;
    dst[pos++] = (crc >> 24) & 0xff;
    if (corrupt == 2)
        plain_len = plain_len + 1;
    dst[pos++] = plain_len & 0xff;
    dst[pos++] = (plain_len >> 8) & 0xff;
    dst[pos++] = (plain_len >> 16) & 0xff;
    dst[pos++] = (plain_len >> 24) & 0xff;
    return pos;
}

/* 平文を無圧縮ブロック 1 個の raw にする */
static long
raw_stored(unsigned char *dst, unsigned char *plain,
    long len)
{
    struct writer w;
    w_init(&w, dst);
    w_stored(&w, 1, plain, len, 0);
    return w_len(&w);
}

/* 動的 Huffman ブロックの表を書く
 * (RFC 1951 §3.2.7)。tokens が NULL なら符号長を
 * そのまま並べる。tokens は (記号, 追加ビット値)
 * の組で、ntokens 個。符号長字母の符号長は、
 * 使う記号に均等に割り当て、不足分は使わない
 * 記号で埋めて完全な符号にする (テスト側の
 * 自前判断)。書き終わった位置から、呼び手が
 * データ記号を書く。 */
static void
w_dynamic_begin(struct writer *w, int final_block,
    int *lit_lengths, int hlit,
    int *dist_lengths, int hdist,
    int *tokens, int ntokens)
{
    int lengths[320];
    int clen_lengths[19];
    int clen_codes[19];
    int used[19];
    int order[19];
    int i;
    int k;
    int nused;
    int level;
    int capacity;
    int dummy;

    order[0] = 16; order[1] = 17; order[2] = 18;
    order[3] = 0; order[4] = 8; order[5] = 7;
    order[6] = 9; order[7] = 6; order[8] = 10;
    order[9] = 5; order[10] = 11; order[11] = 4;
    order[12] = 12; order[13] = 3; order[14] = 13;
    order[15] = 2; order[16] = 14; order[17] = 1;
    order[18] = 15;
    for (i = 0; i < hlit; i++)
        lengths[i] = lit_lengths[i];
    for (i = 0; i < hdist; i++)
        lengths[hlit + i] = dist_lengths[i];
    for (i = 0; i < 19; i++) {
        used[i] = 0;
        clen_lengths[i] = 0;
    }
    if (tokens == NULL) {
        for (i = 0; i < hlit + hdist; i++)
            used[lengths[i]] = 1;
    } else {
        for (i = 0; i < ntokens; i++)
            used[tokens[i * 2]] = 1;
    }
    nused = 0;
    for (i = 0; i < 19; i++) {
        if (used[i])
            nused++;
    }
    level = 1;
    capacity = 2;
    while (capacity < nused) {
        level++;
        capacity *= 2;
    }
    for (i = 0; i < 19; i++) {
        if (used[i])
            clen_lengths[i] = level;
    }
    dummy = capacity - nused;
    for (i = 0; i < 19 && dummy > 0; i++) {
        if (!used[i]) {
            clen_lengths[i] = level;
            dummy--;
        }
    }
    canonical_codes(clen_lengths, 19, clen_codes);
    w_bits(w, final_block, 1);
    w_bits(w, 2, 2);
    w_bits(w, hlit - 257, 5);
    w_bits(w, hdist - 1, 5);
    w_bits(w, 19 - 4, 4);
    for (i = 0; i < 19; i++)
        w_bits(w, clen_lengths[order[i]], 3);
    if (tokens == NULL) {
        for (i = 0; i < hlit + hdist; i++)
            w_code(w, clen_codes[lengths[i]],
                clen_lengths[lengths[i]]);
    } else {
        for (k = 0; k < ntokens; k++) {
            int sym;
            sym = tokens[k * 2];
            w_code(w, clen_codes[sym], clen_lengths[sym]);
            if (sym == 16)
                w_bits(w, tokens[k * 2 + 1], 2);
            else if (sym == 17)
                w_bits(w, tokens[k * 2 + 1], 3);
            else if (sym == 18)
                w_bits(w, tokens[k * 2 + 1], 7);
        }
    }
}

static void
zero_lengths(int *lengths, int n)
{
    int i;
    for (i = 0; i < n; i++)
        lengths[i] = 0;
}

static void
test_basic(void)
{
    struct writer w;
    static int ll[288];
    static int lc[288];
    static int dl[32];
    static int dc[32];
    long raw_len;
    long in_len;
    long out_len;
    long i;
    int r;

    /* D0-35: CRC32 の検査値 (RFC 1952 §2.3.1)。
     * 分割更新でも同じ。 */
    check(deflate_crc32(0, (unsigned char *)"", 0) == 0,
        "D0-35 empty");
    check(deflate_crc32(0,
        (unsigned char *)"123456789", 9) == 0xcbf43926,
        "D0-35 check value");
    check(deflate_crc32(
        deflate_crc32(0, (unsigned char *)"1234", 4),
        (unsigned char *)"56789", 5) == 0xcbf43926,
        "D0-35 split");

    /* D0-01: 空入力の gzip メンバー
     * (RFC 1951 §3.2.3、RFC 1952 §2.3.1) */
    raw_len = raw_stored(raw_buf, plain_buf, 0);
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 0, 0, 0);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END && out_len == 0,
        "D0-01");

    /* D0-02: 1 バイト (RFC 1951 §3.2.3・§3.2.5) */
    plain_buf[0] = 'A';
    expect_buf[0] = 'A';
    raw_len = raw_stored(raw_buf, plain_buf, 1);
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 1, 0, 0);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 1), "D0-02");

    /* D0-03: 全バイト値 literal (RFC 1951 §3.2.5) */
    for (i = 0; i < 256; i++) {
        plain_buf[i] = (unsigned char)i;
        expect_buf[i] = (unsigned char)i;
    }
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    for (i = 0; i < 256; i++)
        w_symbol(&w, ll, lc, (int)i);
    w_symbol(&w, ll, lc, 256);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 256), "D0-03");

    /* D0-04: 無圧縮ブロック長 0 / 1 / 65535
     * (RFC 1951 §2・§3.2.4) */
    for (i = 0; i < 65535; i++) {
        plain_buf[i] = (unsigned char)(i % 251);
        expect_buf[i] = plain_buf[i];
    }
    w_init(&w, in_buf);
    w_stored(&w, 0, plain_buf, 0, 0);
    w_stored(&w, 0, plain_buf, 1, 0);
    w_stored(&w, 1, plain_buf, 65535, 0);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END && out_len == 65536 &&
        out_buf[0] == expect_buf[0] &&
        out_buf[65535] == expect_buf[65534], "D0-04");

    /* D0-05: NLEN 不一致は形式エラー
     * (RFC 1951 §3.2.4) */
    w_init(&w, in_buf);
    w_stored(&w, 1, plain_buf, 4, 1);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-05");

    /* D0-06: バイト境界に合わない位置の次の
     * 無圧縮ブロック (RFC 1951 §3.1.1・§3.2.4) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 0, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 'X');
    w_symbol(&w, ll, lc, 256);
    plain_buf[0] = 'Y';
    plain_buf[1] = 'Z';
    w_stored(&w, 1, plain_buf, 2, 0);
    expect_buf[0] = 'X';
    expect_buf[1] = 'Y';
    expect_buf[2] = 'Z';
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 3), "D0-06");

    /* D0-07: 固定 Huffman の literal 境界
     * 143 / 144 / 255 (RFC 1951 §3.2.6) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 143);
    w_symbol(&w, ll, lc, 144);
    w_symbol(&w, ll, lc, 255);
    w_symbol(&w, ll, lc, 256);
    expect_buf[0] = 143;
    expect_buf[1] = 144;
    expect_buf[2] = 255;
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 3), "D0-07");

    /* D0-08 / D0-09: 長さ 3 と 258、距離 1 の
     * 重なる参照 (RFC 1951 §3.2.3・§3.2.5) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 'A');
    w_match(&w, ll, lc, dl, dc, 3, 1);
    w_match(&w, ll, lc, dl, dc, 258, 1);
    w_symbol(&w, ll, lc, 256);
    for (i = 0; i < 262; i++)
        expect_buf[i] = 'A';
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 262), "D0-08 D0-09");

    /* D0-10: 距離 2、長さ 5 で XYXYX
     * (RFC 1951 §3.2.3) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 'X');
    w_symbol(&w, ll, lc, 'Y');
    w_match(&w, ll, lc, dl, dc, 5, 2);
    w_symbol(&w, ll, lc, 256);
    memcpy(expect_buf, "XYXYXYX", 7);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 7), "D0-10");

    /* D0-11: 32768 バイト出力直後の距離 32768
     * (RFC 1951 §2・§3.2.5) */
    for (i = 0; i < 32768; i++) {
        plain_buf[i] = (unsigned char)(i % 251);
        expect_buf[i] = plain_buf[i];
    }
    expect_buf[32768] = expect_buf[0];
    expect_buf[32769] = expect_buf[1];
    expect_buf[32770] = expect_buf[2];
    w_init(&w, in_buf);
    w_stored(&w, 0, plain_buf, 32768, 0);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_match(&w, ll, lc, dl, dc, 3, 32768);
    w_symbol(&w, ll, lc, 256);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 32771), "D0-11");

    /* D0-12: 出力先頭より前を指す距離はエラー
     * (RFC 1951 §3.2.3) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 'A');
    w_match(&w, ll, lc, dl, dc, 3, 2);
    w_symbol(&w, ll, lc, 256);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-12");

    /* D0-13 / D0-14: ブロック境界をまたぐ参照と
     * BFINAL (RFC 1951 §2・§3.2.3) */
    plain_buf[0] = 'X';
    plain_buf[1] = 'Y';
    w_init(&w, in_buf);
    w_stored(&w, 0, plain_buf, 2, 0);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_match(&w, ll, lc, dl, dc, 5, 2);
    w_symbol(&w, ll, lc, 256);
    memcpy(expect_buf, "XYXYXYX", 7);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 7), "D0-13 D0-14");

    /* D0-15: BTYPE=11 は予約値でエラー
     * (RFC 1951 §3.2.3) */
    w_init(&w, in_buf);
    w_bits(&w, 1, 1);
    w_bits(&w, 3, 2);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-15");

    /* D0-25: 固定 Huffman で literal 286 と
     * 距離符号 30 はエラー (RFC 1951 §3.2.6) */
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 286);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-25 lit286");
    w_init(&w, in_buf);
    w_fixed_begin(&w, 1, ll, lc, dl, dc);
    w_symbol(&w, ll, lc, 'A');
    w_symbol(&w, ll, lc, 257);
    w_symbol(&w, dl, dc, 30);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-25 dist30");
}

static void
test_dynamic(void)
{
    struct writer w;
    static int ll[288];
    static int lc[288];
    static int dl[32];
    static int dc[32];
    long out_len;
    int r;
    static int tokens[600];
    int ntok;
    int i;

    /* D0-16 / D0-17 / D0-20: 動的 Huffman の
     * 通常ケース。符号長 0 の未使用記号を含む。
     * 符号長字母の並び順を取り違えると壊れる
     * (RFC 1951 §3.2.2・§3.2.7)。 */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 2;
    ll['B'] = 2;
    ll[256] = 2;
    ll[257] = 2;
    dl[0] = 1;
    canonical_codes(ll, 288, lc);
    canonical_codes(dl, 32, dc);
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 286, dl, 1, NULL, 0);
    w_symbol(&w, ll, lc, 'A');
    w_symbol(&w, ll, lc, 'B');
    w_match(&w, ll, lc, dl, dc, 3, 1);
    w_symbol(&w, ll, lc, 256);
    memcpy(expect_buf, "ABBBB", 5);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 5), "D0-16 D0-17 D0-20");

    /* D0-21: 距離符号が無い (全て literal) 場合
     * (RFC 1951 §3.2.7) */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 1;
    ll[256] = 1;
    dl[0] = 0;
    canonical_codes(ll, 288, lc);
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1, NULL, 0);
    w_symbol(&w, ll, lc, 'A');
    w_symbol(&w, ll, lc, 'A');
    w_symbol(&w, ll, lc, 256);
    memcpy(expect_buf, "AA", 2);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 2), "D0-21 no dist");

    /* D0-18 / D0-19: 繰り返し符号 16 / 17 / 18 の
     * 境界と、literal 側から distance 側へまたぐ
     * 繰り返し (RFC 1951 §3.2.7)。
     * 符号長列: 記号 0-64 が 0 (18 で 65 個)、
     * 'A'(65) が 2、続く 2 を 16 で 3 回繰り返し
     * (66,67,68)、17 で 0 を 10 個、18 で 0 を
     * 138 個と 11 個、256 が 1、距離側は 1 が
     * 1 個。合計を 257 + 1 に合わせる。 */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll[65] = 3;
    ll[66] = 3;
    ll[67] = 3;
    ll[68] = 3;
    ll[256] = 1;
    dl[0] = 1;
    canonical_codes(ll, 288, lc);
    canonical_codes(dl, 32, dc);
    ntok = 0;
    tokens[ntok++] = 18; tokens[ntok++] = 65 - 11;
    tokens[ntok++] = 3; tokens[ntok++] = 0;
    tokens[ntok++] = 16; tokens[ntok++] = 3 - 3;
    tokens[ntok++] = 17; tokens[ntok++] = 10 - 3;
    tokens[ntok++] = 18; tokens[ntok++] = 138 - 11;
    tokens[ntok++] = 18; tokens[ntok++] = 11 - 11;
    /* ここまで 65+1+3+10+138+11 = 228 個。
     * 残り 257-228-1 = 28 個を 18 で埋め、
     * 256 の 1、距離側の 1 へ 16 の 6 回
     * 繰り返しでまたぐ形にする代わりに、
     * 単純に並べる。 */
    tokens[ntok++] = 18; tokens[ntok++] = 28 - 11;
    tokens[ntok++] = 1; tokens[ntok++] = 0;
    tokens[ntok++] = 1; tokens[ntok++] = 0;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1,
        tokens, ntok / 2);
    w_symbol(&w, ll, lc, 65);
    w_symbol(&w, ll, lc, 256);
    expect_buf[0] = 65;
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 1), "D0-18 repeats");

    /* D0-19: 繰り返しが literal 側から distance
     * 側へまたぐ。256 の符号長 1 を 16 で
     * 繰り返して距離符号の符号長にする。 */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 1;
    ll[256] = 2;
    ll[257] = 2;
    dl[0] = 2;
    dl[1] = 2;
    dl[2] = 2;
    dl[3] = 2;
    canonical_codes(ll, 288, lc);
    canonical_codes(dl, 32, dc);
    ntok = 0;
    tokens[ntok++] = 18; tokens[ntok++] = 65 - 11;
    tokens[ntok++] = 1; tokens[ntok++] = 0;
    tokens[ntok++] = 18; tokens[ntok++] = 138 - 11;
    tokens[ntok++] = 18; tokens[ntok++] = 52 - 11;
    /* 65+1+138+52 = 256 個。次が 256 の符号長 2、
     * 16 で 6 回繰り返すと 257 と距離 3 個と
     * その先まで届くので、合計 258+3=261 に
     * 合わせて繰り返しは 4 回にする。 */
    tokens[ntok++] = 2; tokens[ntok++] = 0;
    tokens[ntok++] = 16; tokens[ntok++] = 5 - 3;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 258, dl, 4,
        tokens, ntok / 2);
    w_symbol(&w, ll, lc, 'A');
    w_symbol(&w, ll, lc, 256);
    expect_buf[0] = 'A';
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 1), "D0-19 crossing repeat");

    /* D0-22: 符号長列の先頭で 16 はエラー
     * (RFC 1951 §3.2.7) */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll[256] = 1;
    dl[0] = 1;
    ntok = 0;
    tokens[ntok++] = 16; tokens[ntok++] = 0;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1,
        tokens, ntok / 2);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-22");

    /* D0-23: 過剰に詰まった符号長はエラー
     * (RFC 1951 §3.2.1・§3.2.2) */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 1;
    ll['B'] = 1;
    ll[256] = 1;
    dl[0] = 1;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1, NULL, 0);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-23");

    /* D0-24: 不完全な符号長はエラー (距離符号の
     * 特例を除く。RFC 1951 §3.2.2・§3.2.7) */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 2;
    ll[256] = 2;
    dl[0] = 1;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1, NULL, 0);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-24");

    /* 終端符号 256 の符号長 0 はエラー
     * (RFC 1951 §3.2.7、自前判断) */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll['A'] = 1;
    ll['B'] = 1;
    dl[0] = 1;
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1, NULL, 0);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-24 no end symbol");

    /* 繰り返しが符号長列の総数を越えたらエラー */
    zero_lengths(ll, 288);
    zero_lengths(dl, 32);
    ll[256] = 1;
    dl[0] = 1;
    ntok = 0;
    for (i = 0; i < 3; i++) {
        tokens[ntok++] = 18;
        tokens[ntok++] = 138 - 11;
    }
    w_init(&w, in_buf);
    w_dynamic_begin(&w, 1, ll, 257, dl, 1,
        tokens, ntok / 2);
    r = run_raw(w_len(&w), &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "repeat overrun");
}

static void
test_gzip(void)
{
    long raw_len;
    long in_len;
    long out_len;
    long i;
    int r;
    int flags_list[6];

    memcpy(plain_buf, "hello hello hello\n", 18);
    memcpy(expect_buf, plain_buf, 18);
    raw_len = raw_stored(raw_buf, plain_buf, 18);

    /* D0-27: 任意欄 FEXTRA / FNAME / FCOMMENT /
     * FHCRC を個別と全部入りで読み飛ばす
     * (RFC 1952 §2.3・§2.3.1・§2.3.1.1) */
    flags_list[0] = 4;
    flags_list[1] = 8;
    flags_list[2] = 16;
    flags_list[3] = 2;
    flags_list[4] = 4 | 8 | 16 | 2;
    flags_list[5] = 1;
    for (i = 0; i < 6; i++) {
        in_len = build_gzip(in_buf, raw_buf, raw_len,
            plain_buf, 18, flags_list[i], 0);
        r = run_gzip(in_len, &out_len, 0, 0);
        check(r == DEFLATE_STREAM_END &&
            out_equals(out_len, 18), "D0-27");
    }

    /* D0-28: FHCRC 不一致はエラー
     * (RFC 1952 §2.3.1、自前判断) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 2, 3);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_CHECKSUM_ERROR, "D0-28");

    /* D0-29: ID / CM / 予約ビット
     * (RFC 1952 §2.3.1・§2.3.1.2) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    in_buf[0] = 0x1e;
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-29 id1");
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    in_buf[1] = 0x8c;
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-29 id2");
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    in_buf[2] = 7;
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-29 cm");
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    in_buf[3] = 0x20;
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_FORMAT_ERROR, "D0-29 reserved");

    /* D0-30: CRC32 / ISIZE 不一致
     * (RFC 1952 §2.3.1・§4、自前判断) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 1);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_CHECKSUM_ERROR, "D0-30 crc");
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 2);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_CHECKSUM_ERROR, "D0-30 isize");

    /* D0-31: 複数メンバー連結、空メンバー含む
     * (RFC 1952 §2.2) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    {
        long empty_raw;
        long pos;
        empty_raw = raw_stored(raw_buf, plain_buf, 0);
        pos = in_len;
        in_len += build_gzip(in_buf + pos, raw_buf,
            empty_raw, plain_buf, 0, 0, 0);
        raw_len = raw_stored(raw_buf, plain_buf, 18);
        pos = in_len;
        in_len += build_gzip(in_buf + pos, raw_buf,
            raw_len, plain_buf, 18, 8, 0);
    }
    memcpy(expect_buf, plain_buf, 18);
    memcpy(expect_buf + 18, plain_buf, 18);
    r = run_gzip(in_len, &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 36), "D0-31");

    /* D0-32: 末尾の余分なバイトはエラー
     * (RFC 1952 §2.2、自前判断) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 0, 0);
    in_buf[in_len] = 0;
    r = run_gzip(in_len + 1, &out_len, 0, 0);
    check(r < 0, "D0-32 trailing byte");
    in_buf[in_len] = 0x1f;
    in_buf[in_len + 1] = 0x8b;
    r = run_gzip(in_len + 2, &out_len, 0, 0);
    check(r < 0, "D0-32 truncated member");

    /* D0-26: 途中で切れる各位置で正常終了しない
     * (RFC 1951 §3.2.3、RFC 1952 §2.3) */
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 4 | 8 | 16 | 2, 0);
    for (i = 0; i < in_len; i++) {
        r = run_gzip(i, &out_len, 0, 0);
        if (r == DEFLATE_STREAM_END)
            break;
    }
    check(i == in_len, "D0-26 truncations");

    /* D0-36: 入力 1 バイトずつ、出力 1 バイトずつ
     * (ストリーミング API の自前判断) */
    memcpy(expect_buf, plain_buf, 18);
    in_len = build_gzip(in_buf, raw_buf, raw_len,
        plain_buf, 18, 4 | 8 | 16 | 2, 0);
    r = run_gzip(in_len, &out_len, 1, 1);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 18), "D0-36 byte by byte");
    r = run_gzip(in_len, &out_len, 3, 5);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 18), "D0-36 small chunks");

    /* 辞書を与えた区間伸長: 前の区間の末尾を
     * 辞書にして、距離参照だけの区間を読む
     * (自前判断、kfs 区間圧縮の布石) */
    {
        struct writer w;
        static struct deflate_inflate st;
        static int ll[288];
        static int lc[288];
        static int dl[32];
        static int dc[32];
        size_t used;
        size_t produced;
        w_init(&w, in_buf);
        w_fixed_begin(&w, 1, ll, lc, dl, dc);
        w_match(&w, ll, lc, dl, dc, 5, 2);
        w_symbol(&w, ll, lc, 256);
        deflate_inflate_init(&st, window_buf);
        check(deflate_inflate_dictionary(&st,
            (unsigned char *)"XY", 2) == 0,
            "dictionary set");
        r = deflate_inflate(&st, in_buf, w_len(&w), 1,
            &used, out_buf, 70000, &produced);
        memcpy(expect_buf, "XYXYX", 5);
        check(r == DEFLATE_STREAM_END &&
            out_equals(produced, 5), "dictionary use");
    }
}

static void
test_deflate(void)
{
    long comp_len;
    long i;
    int r;

    /* D1-01: 空入力 (RFC 1951 §3.2.3、
     * RFC 1952 §2.3) */
    check(roundtrip(0, 1), "D1-01 empty gzip");
    r = run_deflate(0, comp_buf, &comp_len, 0, 0,
        1, 0);
    check(r == DEFLATE_STREAM_END && comp_len == 20,
        "D1-01 size");

    /* D1-02: 1 バイトと全バイト値
     * (RFC 1951 §3.2.5・§3.2.6) */
    plain_buf[0] = 'A';
    expect_buf[0] = 'A';
    check(roundtrip(1, 1), "D1-02 one");
    for (i = 0; i < 256; i++) {
        plain_buf[i] = (unsigned char)i;
        expect_buf[i] = (unsigned char)i;
    }
    check(roundtrip(256, 1), "D1-02 all bytes");

    /* D1-03 / D1-06: 長い繰り返しと重なる一致。
     * 距離 1、長さ 258 ごとに区切られる
     * (RFC 1951 §3.2.3・§3.2.5)。 */
    for (i = 0; i < 70000; i++) {
        plain_buf[i] = 'A';
        expect_buf[i] = 'A';
    }
    check(roundtrip(70000, 1), "D1-03 repeat");
    r = run_deflate(70000, comp_buf, &comp_len,
        0, 0, 1, 0);
    check(r == DEFLATE_STREAM_END && comp_len < 1000,
        "D1-03 small");
    for (i = 0; i < 30000; i++) {
        plain_buf[i] = (unsigned char)('a' + i % 3);
        expect_buf[i] = plain_buf[i];
    }
    check(roundtrip(30000, 0), "D1-06 overlap");

    /* D1-04: 一致長 3 は後方参照、2 は literal
     * (RFC 1951 §3.2.5)。ビット数で確かめる:
     * abcabc は 3+8*3+7+5+7=46 ビットで 6 バイト、
     * abcab は literal 5 個で 50 ビット、7 バイト。 */
    memcpy(plain_buf, "abcabc", 6);
    memcpy(expect_buf, "abcabc", 6);
    r = run_deflate(6, comp_buf, &comp_len, 0, 0,
        0, 0);
    check(r == DEFLATE_STREAM_END && comp_len == 6,
        "D1-04 length 3 match");
    check(roundtrip(6, 0), "D1-04 roundtrip");
    memcpy(plain_buf, "abcab", 5);
    memcpy(expect_buf, "abcab", 5);
    r = run_deflate(5, comp_buf, &comp_len, 0, 0,
        0, 0);
    check(r == DEFLATE_STREAM_END && comp_len == 7,
        "D1-04 length 2 literal");

    /* D1-07: 固定 Huffman 境界記号。literal
     * 143 / 144 / 255 と、長さ符号 279 / 280 /
     * 285 に当たる一致長 (RFC 1951 §3.2.6)。 */
    plain_buf[0] = 143;
    plain_buf[1] = 144;
    plain_buf[2] = 255;
    expect_buf[0] = 143;
    expect_buf[1] = 144;
    expect_buf[2] = 255;
    check(roundtrip(3, 0), "D1-07 literals");
    for (i = 0; i < 259; i++) {
        plain_buf[i] = 'B';
        expect_buf[i] = 'B';
    }
    check(roundtrip(100, 0), "D1-07 length sym 279");
    check(roundtrip(116, 0), "D1-07 length sym 280");
    check(roundtrip(259, 0), "D1-07 length sym 285");
}

static void
test_deflate2(void)
{
    long comp_len;
    long i;
    long j;
    int r;
    int lengths[13];
    int dists[10];
    static unsigned char dict_buf[40000];
    static struct deflate_deflate dst_st;
    static struct deflate_inflate inf_st;
    size_t used;
    size_t produced;

    /* D1-08: 長さと距離の境界を往復で確かめる
     * (RFC 1951 §3.2.5) */
    lengths[0] = 3; lengths[1] = 10; lengths[2] = 11;
    lengths[3] = 18; lengths[4] = 19; lengths[5] = 34;
    lengths[6] = 35; lengths[7] = 66; lengths[8] = 67;
    lengths[9] = 130; lengths[10] = 131;
    lengths[11] = 257; lengths[12] = 258;
    for (i = 0; i < 13; i++) {
        for (j = 0; j < lengths[i] + 1; j++) {
            plain_buf[j] = 'C';
            expect_buf[j] = 'C';
        }
        check(roundtrip(lengths[i] + 1, 0), "D1-08 length");
    }
    dists[0] = 1; dists[1] = 2; dists[2] = 3;
    dists[3] = 4; dists[4] = 5; dists[5] = 8;
    dists[6] = 9; dists[7] = 16; dists[8] = 17;
    dists[9] = 1000;
    for (i = 0; i < 10; i++) {
        fill_random(dists[i] + 20, 12345 + (uint32_t)i);
        for (j = 0; j < 20; j++) {
            plain_buf[dists[i] + j] = plain_buf[j];
            expect_buf[dists[i] + j] = plain_buf[j];
        }
        check(roundtrip(dists[i] + 20, 0),
            "D1-08 distance");
    }

    /* D1-05: 距離 32768 の一致は使い、32769
     * 離れた一致は参照しない (RFC 1951 §2・
     * §3.2.5)。辞書を与えた区間圧縮で確かめる。 */
    {
        uint32_t x;
        x = 31337;
        for (i = 0; i < 32768; i++) {
            x = x * 1664525 + 1013904223;
            dict_buf[i] = (unsigned char)(x >> 24);
        }
    }
    for (i = 0; i < 100; i++) {
        plain_buf[i] = dict_buf[i];
        expect_buf[i] = dict_buf[i];
    }
    deflate_deflate_init(&dst_st, &deflate_work, 0);
    deflate_deflate_dictionary(&dst_st, dict_buf, 32768);
    r = deflate_deflate(&dst_st, plain_buf, 100, 1,
        &used, comp_buf, 140000, &produced);
    comp_len = produced;
    check(r == DEFLATE_STREAM_END && comp_len < 30,
        "D1-05 distance 32768 used");
    deflate_inflate_init(&inf_st, window_buf);
    deflate_inflate_dictionary(&inf_st, dict_buf, 32768);
    r = deflate_inflate(&inf_st, comp_buf, comp_len, 1,
        &used, out_buf, 70000, &produced);
    check(r == DEFLATE_STREAM_END &&
        out_equals(produced, 100), "D1-05 roundtrip");
    /* 先頭にだけ現れる並びを 32769 離す */
    dict_buf[0] = 'q';
    dict_buf[1] = 'w';
    dict_buf[2] = 'e';
    for (i = 3; i < 32769; i++)
        dict_buf[i] = (unsigned char)(i % 251);
    memcpy(plain_buf, "qweqweqweqwe", 12);
    memcpy(expect_buf, "qweqweqweqwe", 12);
    deflate_deflate_init(&dst_st, &deflate_work, 0);
    deflate_deflate_dictionary(&dst_st, dict_buf, 32769);
    r = deflate_deflate(&dst_st, plain_buf, 12, 1,
        &used, comp_buf, 140000, &produced);
    comp_len = produced;
    deflate_inflate_init(&inf_st, window_buf);
    deflate_inflate_dictionary(&inf_st, dict_buf, 32769);
    r = deflate_inflate(&inf_st, comp_buf, comp_len, 1,
        &used, out_buf, 70000, &produced);
    check(r == DEFLATE_STREAM_END &&
        out_equals(produced, 12), "D1-05 distance 32769");

    /* D1-09: ブロックの区切りをまたぐ入力
     * (RFC 1951 §3.2.3) */
    for (i = 0; i < 40000; i++) {
        plain_buf[i] = (unsigned char)
            ('a' + (i * 7) % 26);
        expect_buf[i] = plain_buf[i];
    }
    check(roundtrip(16384, 1), "D1-09 one block");
    check(roundtrip(16385, 1), "D1-09 two blocks");
    check(roundtrip(40000, 1), "D1-09 many blocks");

    /* D1-10 / D1-11: 縮まない入力は無圧縮
     * ブロックへ逃げる (RFC 1951 §3.2.4、
     * 自前判断)。膨らみはブロックごとの
     * ヘッダ分だけに抑えられる。 */
    fill_random(60000, 999);
    r = run_deflate(60000, comp_buf, &comp_len,
        0, 0, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        comp_len <= 60000 + 64, "D1-10 stored size");
    check((comp_buf[0] & 6) == 0, "D1-10 stored block");
    check(roundtrip(60000, 0), "D1-10 roundtrip");
    fill_random(65535, 4242);
    check(roundtrip(65535, 0), "D1-11 65535");
    fill_random(65536, 4243);
    check(roundtrip(65536, 0), "D1-11 65536");

    /* D1-12: 縮む部分と縮まない部分の混在 */
    for (i = 0; i < 20000; i++) {
        plain_buf[i] = (unsigned char)('a' + i % 5);
        expect_buf[i] = plain_buf[i];
    }
    {
        uint32_t x;
        x = 777;
        for (i = 20000; i < 40000; i++) {
            x = x * 1664525 + 1013904223;
            plain_buf[i] = (unsigned char)(x >> 24);
            expect_buf[i] = plain_buf[i];
        }
    }
    for (i = 40000; i < 60000; i++) {
        plain_buf[i] = (unsigned char)('a' + i % 5);
        expect_buf[i] = plain_buf[i];
    }
    check(roundtrip(60000, 1), "D1-12 mixed");
}

static void
test_deflate3(void)
{
    long comp_len;
    long comp2_len;
    long out_len;
    long i;
    int r;
    int same;
    static struct deflate_deflate dst_st;
    static struct deflate_inflate inf_st;
    size_t used;
    size_t produced;
    long seg1_len;
    long seg2_len;

    /* D1-13: gzip ヘッダとトレーラの欄
     * (RFC 1952 §2.1・§2.3.1・§2.3.1.2) */
    memcpy(plain_buf, "hello\n", 6);
    memcpy(expect_buf, "hello\n", 6);
    test_mtime = 0x01020304;
    r = run_deflate(6, comp_buf, &comp_len, 0, 0,
        1, 0);
    test_mtime = 0;
    check(r == DEFLATE_STREAM_END, "D1-13 compress");
    check(comp_buf[0] == 0x1f && comp_buf[1] == 0x8b &&
        comp_buf[2] == 8 && comp_buf[3] == 0,
        "D1-13 header");
    check(comp_buf[4] == 0x04 && comp_buf[5] == 0x03 &&
        comp_buf[6] == 0x02 && comp_buf[7] == 0x01,
        "D1-13 mtime little endian");
    check((comp_buf[3] & 0xe0) == 0,
        "D1-13 reserved bits");
    i = comp_len - 8;
    check(comp_buf[i + 4] == 6 && comp_buf[i + 5] == 0 &&
        comp_buf[i + 6] == 0 && comp_buf[i + 7] == 0,
        "D1-13 isize");
    check(((uint32_t)comp_buf[i] |
        ((uint32_t)comp_buf[i + 1] << 8) |
        ((uint32_t)comp_buf[i + 2] << 16) |
        ((uint32_t)comp_buf[i + 3] << 24)) ==
        deflate_crc32(0, plain_buf, 6), "D1-13 crc");

    /* D1-14: 元ファイル名と時刻あり・なし
     * (RFC 1952 §2.3.1、自前判断) */
    test_name = (unsigned char *)"name.txt";
    test_mtime = 12345;
    r = run_deflate(6, comp_buf, &comp_len, 0, 0,
        1, 0);
    test_name = NULL;
    test_mtime = 0;
    check(r == DEFLATE_STREAM_END &&
        comp_buf[3] == 8 &&
        memcmp(comp_buf + 10, "name.txt", 9) == 0,
        "D1-14 fname");
    for (i = 0; i < comp_len; i++)
        in_buf[i] = comp_buf[i];
    r = run_gzip(comp_len, &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 6), "D1-14 named roundtrip");
    check(roundtrip(6, 1), "D1-14 unnamed roundtrip");

    /* D1-15: 代表データの往復 (相互運用の
     * ホスト側は deflate-host.py) */
    for (i = 0; i < 50000; i++) {
        plain_buf[i] = (unsigned char)
            ('a' + (i * 11 + i / 97) % 26);
        expect_buf[i] = plain_buf[i];
    }
    check(roundtrip(50000, 1), "D1-15 text");

    /* D1-16: 小さい入出力単位でも同じ出力
     * (ストリーミング API の自前判断) */
    r = run_deflate(50000, comp_buf, &comp_len,
        0, 0, 1, 0);
    check(r == DEFLATE_STREAM_END, "D1-16 one shot");
    r = run_deflate(50000, comp2_buf, &comp2_len,
        1, 1, 1, 0);
    same = r == DEFLATE_STREAM_END &&
        comp_len == comp2_len;
    if (same) {
        for (i = 0; i < comp_len; i++) {
            if (comp_buf[i] != comp2_buf[i])
                same = 0;
        }
    }
    check(same, "D1-16 byte by byte");
    r = run_deflate(50000, comp2_buf, &comp2_len,
        7, 13, 1, 0);
    same = r == DEFLATE_STREAM_END &&
        comp_len == comp2_len;
    if (same) {
        for (i = 0; i < comp_len; i++) {
            if (comp_buf[i] != comp2_buf[i])
                same = 0;
        }
    }
    check(same, "D1-16 small chunks");

    /* D1-17: 作業領域は入力の大きさによらず
     * 一定 (受け入れ条件) */
    check(sizeof(deflate_work) < 262144,
        "D1-17 work size");

    /* D1-18: 同じ入力と設定では同じ出力
     * (再現性のための自前判断) */
    r = run_deflate(50000, comp2_buf, &comp2_len,
        0, 0, 1, 0);
    same = r == DEFLATE_STREAM_END &&
        comp_len == comp2_len;
    if (same) {
        for (i = 0; i < comp_len; i++) {
            if (comp_buf[i] != comp2_buf[i])
                same = 0;
        }
    }
    check(same, "D1-18 deterministic");

    /* D1-19: 区間単位の圧縮。前の区間の末尾を
     * 辞書にして独立したストリームを出し、
     * 区間ごとに伸長できる (自前判断、kfs
     * 区間圧縮の布石)。 */
    deflate_deflate_init(&dst_st, &deflate_work, 0);
    r = deflate_deflate(&dst_st, plain_buf, 25000, 1,
        &used, comp_buf, 140000, &produced);
    seg1_len = produced;
    check(r == DEFLATE_STREAM_END, "D1-19 segment 1");
    deflate_deflate_init(&dst_st, &deflate_work, 0);
    deflate_deflate_dictionary(&dst_st, plain_buf,
        25000);
    r = deflate_deflate(&dst_st, plain_buf + 25000,
        25000, 1, &used, comp_buf + seg1_len,
        140000 - seg1_len, &produced);
    seg2_len = produced;
    check(r == DEFLATE_STREAM_END, "D1-19 segment 2");
    deflate_inflate_init(&inf_st, window_buf);
    r = deflate_inflate(&inf_st, comp_buf, seg1_len, 1,
        &used, out_buf, 70000, &produced);
    check(r == DEFLATE_STREAM_END && produced == 25000,
        "D1-19 inflate 1");
    deflate_inflate_init(&inf_st, window_buf);
    deflate_inflate_dictionary(&inf_st, plain_buf, 25000);
    r = deflate_inflate(&inf_st, comp_buf + seg1_len,
        seg2_len, 1, &used, out_buf + 25000,
        45000, &produced);
    check(r == DEFLATE_STREAM_END &&
        out_equals(50000, 50000), "D1-19 inflate 2");

    /* D1-20: 探索の深さを変えても正しく往復
     * する (調整点の自前判断) */
    r = run_deflate(50000, comp2_buf, &comp2_len,
        0, 0, 1, 1);
    check(r == DEFLATE_STREAM_END, "D1-20 chain 1");
    for (i = 0; i < comp2_len; i++)
        in_buf[i] = comp2_buf[i];
    r = run_gzip(comp2_len, &out_len, 0, 0);
    check(r == DEFLATE_STREAM_END &&
        out_equals(out_len, 50000), "D1-20 chain 1 rt");
    r = run_deflate(50000, comp2_buf, &comp2_len,
        0, 0, 1, 256);
    check(r == DEFLATE_STREAM_END, "D1-20 chain 256");
}

int
main(void)
{
    fails = 0;
    checks = 0;
    test_basic();
    test_dynamic();
    test_gzip();
    test_deflate();
    test_deflate2();
    test_deflate3();
    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("%d FAILS of %d checks\n", fails, checks);
    return fails;
}
