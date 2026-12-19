/* deflate.c -- DEFLATE 伸長・圧縮と gzip 包みの核
 *
 * 主成果物はこの核である。gzip / gunzip / zcat は
 * 核の利用者であり副産物。核は OS 層 (カーネル
 * や kfs) へ持ち込めるよう、FILE、malloc、errno、
 * グローバルな可変状態に依存せず、このファイル
 * 単体と deflate.h だけで完結する。libc の他の
 * 関数も呼ばない (自前判断)。
 *
 * 参照仕様: RFC 1951 §2、§3.1.1、§3.2.1-§3.2.7、
 * §3.3。RFC 1952 §2.1、§2.2、§2.3、§2.3.1、
 * §2.3.1.1、§2.3.1.2、§4。
 * 公開仕様を基準にクリーンルームで自作した。
 * zlib / gzip / BusyBox 等の実装ソースや既存
 * ヘッダは参照していない。RFC 付録のサンプル
 * コードも写していない。
 * 対応テスト: D0-01 から D0-36、D1-01 から
 * D1-18。
 */
#include <deflate.h>

/* 状態機械の局面 (自前判断) */
#define PH_BLOCK 0
#define PH_STORED_HEAD 1
#define PH_STORED_COPY 2
#define PH_SYMBOLS 3
#define PH_DYN_COUNTS 4
#define PH_DYN_CLEN 5
#define PH_DYN_LENGTHS 6
#define PH_DONE 7

#define GZ_HEADER 0
#define GZ_EXTRA_LEN 1
#define GZ_EXTRA 2
#define GZ_NAME 3
#define GZ_COMMENT 4
#define GZ_HCRC 5
#define GZ_DATA 6
#define GZ_TRAILER 7

/* 呼び出し 1 回分の入出力の進み具合 */
struct cursor {
    unsigned char *in;
    size_t in_len;
    size_t in_pos;
    int finish;
    unsigned char *out;
    size_t out_cap;
    size_t produced;
};

/* Huffman 表。counts は符号長ごとの記号数、
 * symbols は符号長順・記号順に並べた記号列、
 * first_code / first_index は正準符号の復号用。 */
struct deflate_huffman {
    int counts[16];
    int first_code[16];
    int first_index[16];
    int symbols[288];
};

/* 伸長状態の実体。公開側 (deflate.h) は不透明な
 * 領域だけを持ち、ここで実体へ読み替える。 */
struct deflate_inflate_impl {
    unsigned char *window;
    uint32_t window_pos;
    uint32_t history;
    uint64_t total_out;
    uint64_t bitbuf;
    int bitcnt;
    int phase;
    int final_block;
    int started;
    int ended;
    int error;
    uint32_t stored_left;
    uint32_t match_left;
    uint32_t match_dist;
    int hlit;
    int hdist;
    int hclen;
    int dyn_index;
    int dyn_prev;
    int dyn_repeat;
    int dyn_repeat_len;
    int lengths[320];
    struct deflate_huffman lit;
    struct deflate_huffman dist;
    int dist_none;
};

struct gzip_inflate_impl {
    struct deflate_inflate_impl inflate;
    int phase;
    int error;
    int members;
    int flags;
    int header_index;
    int extra_left;
    int extra_index;
    uint32_t header_crc;
    uint32_t crc;
    uint64_t member_out;
    uint32_t trailer_crc;
    uint32_t trailer_isize;
    int trailer_index;
    unsigned char queue[16];
    int queue_pos;
    int queue_len;
};

static void
zero_bytes(unsigned char *p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        p[i] = 0;
}

/* RFC 1952 §2.3.1 が指す CRC-32。反射形の生成
 * 多項式、初期値と最終反転は全ビット 1 との
 * XOR。表を持たないのは自前判断。 */
uint32_t
deflate_crc32(uint32_t crc, unsigned char *buf, size_t len)
{
    size_t i;
    int k;
    crc = crc ^ 0xffffffff;
    for (i = 0; i < len; i++) {
        crc = crc ^ buf[i];
        for (k = 0; k < 8; k++) {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xedb88320;
            else
                crc = crc >> 1;
        }
    }
    return crc ^ 0xffffffff;
}

/* RFC 1951 §3.1.1: ビット列はバイトの下位
 * ビットから詰める。先読み分は bitbuf の下位
 * 側が次に読むビットになるよう蓄える。 */
static void
fill_bits(struct deflate_inflate_impl *st, struct cursor *cur)
{
    while (st->bitcnt <= 56 && cur->in_pos < cur->in_len) {
        st->bitbuf = st->bitbuf |
            ((uint64_t)cur->in[cur->in_pos] << st->bitcnt);
        cur->in_pos = cur->in_pos + 1;
        st->bitcnt += 8;
    }
}

static int
need_bits(struct deflate_inflate_impl *st, struct cursor *cur, int n)
{
    fill_bits(st, cur);
    if (st->bitcnt >= n)
        return 0;
    if (cur->finish)
        return DEFLATE_TRUNCATED;
    return DEFLATE_NEED_INPUT;
}

/* 通常の要素は下位ビットから読む (RFC 1951
 * §3.1.1)。need_bits 済みの前提で呼ぶ。 */
static uint32_t
take_bits(struct deflate_inflate_impl *st, int n)
{
    uint32_t v;
    if (n == 0)
        return 0;
    v = (uint32_t)(st->bitbuf & (((uint64_t)1 << n) - 1));
    st->bitbuf = st->bitbuf >> n;
    st->bitcnt -= n;
    return v;
}

/* RFC 1951 §3.2.2: 符号長だけから正準 Huffman
 * 符号を割り当てる。同じ長さでは記号順。
 * 過剰に詰まった符号長は形式エラー。不完全な
 * 符号長も原則エラーで、距離符号が一つだけ
 * (長さ 1) の場合だけ §3.2.7 の特例として
 * allow_single で許す (自前判断を含む)。 */
static int
build_huffman(struct deflate_huffman *tab,
    int *lengths, int n, int allow_single)
{
    int i;
    int len;
    int left;
    int total;
    int code;
    int index;
    int next[16];

    for (len = 0; len < 16; len++) {
        tab->counts[len] = 0;
        tab->first_code[len] = 0;
        tab->first_index[len] = 0;
        next[len] = 0;
    }
    total = 0;
    for (i = 0; i < n; i++) {
        if (lengths[i] > 15)
            return DEFLATE_FORMAT_ERROR;
        tab->counts[lengths[i]]++;
        if (lengths[i] != 0)
            total++;
    }
    if (total == 0)
        return 1;
    /* 符号長 0 は未使用記号で、符号の割り当てには
     * 数えない */
    tab->counts[0] = 0;
    left = 1;
    for (len = 1; len < 16; len++) {
        left = left * 2 - tab->counts[len];
        if (left < 0)
            return DEFLATE_FORMAT_ERROR;
    }
    if (left > 0) {
        if (!(allow_single && total == 1 &&
              tab->counts[1] == 1))
            return DEFLATE_FORMAT_ERROR;
    }
    code = 0;
    index = 0;
    for (len = 1; len < 16; len++) {
        code = (code + tab->counts[len - 1]) * 2;
        tab->first_code[len] = code;
        tab->first_index[len] = index;
        next[len] = index;
        index += tab->counts[len];
    }
    for (i = 0; i < n; i++) {
        if (lengths[i] != 0) {
            tab->symbols[next[lengths[i]]] = i;
            next[lengths[i]]++;
        }
    }
    return 0;
}

/* Huffman 符号は上位ビットから読む (RFC 1951
 * §3.1.1)。記号が決まるまでビットは消費しない。
 * 戻り値は記号か、負の状態。 */
static int
decode_symbol(struct deflate_inflate_impl *st,
    struct deflate_huffman *tab, struct cursor *cur)
{
    int len;
    int code;
    int bit;

    code = 0;
    for (len = 1; len < 16; len++) {
        if (len > st->bitcnt) {
            if (cur->finish)
                return DEFLATE_TRUNCATED;
            /* 記号と区別するため内部用の値で返す */
            return -5;
        }
        bit = (int)((st->bitbuf >> (len - 1)) & 1);
        code = code * 2 + bit;
        if (tab->counts[len] != 0 &&
            code >= tab->first_code[len] &&
            code - tab->first_code[len] < tab->counts[len]) {
            st->bitbuf = st->bitbuf >> len;
            st->bitcnt -= len;
            return tab->symbols[tab->first_index[len] +
                code - tab->first_code[len]];
        }
    }
    return DEFLATE_FORMAT_ERROR;
}

/* RFC 1951 §3.2.6: 固定 Huffman の符号長。
 * 距離符号は 30 と 31 も 5 ビットで現れうるが、
 * §3.2.5 の字母に無いので使われたらエラー。 */
static int
build_fixed(struct deflate_inflate_impl *st)
{
    int i;
    int r;
    for (i = 0; i < 288; i++) {
        if (i < 144)
            st->lengths[i] = 8;
        else if (i < 256)
            st->lengths[i] = 9;
        else if (i < 280)
            st->lengths[i] = 7;
        else
            st->lengths[i] = 8;
    }
    r = build_huffman(&st->lit, st->lengths, 288, 0);
    if (r != 0)
        return DEFLATE_FORMAT_ERROR;
    for (i = 0; i < 32; i++)
        st->lengths[i] = 5;
    r = build_huffman(&st->dist, st->lengths, 32, 0);
    if (r != 0)
        return DEFLATE_FORMAT_ERROR;
    st->dist_none = 0;
    return 0;
}

/* RFC 1951 §3.2.5: 長さ符号 257-285 の基準値と
 * 追加ビット数。表の並びを式で表したもので、
 * 境界 (長さ 3 と 258) はテストで確かめる。 */
static int
length_extra(int sym)
{
    if (sym < 265 || sym == 285)
        return 0;
    return (sym - 261) / 4;
}

static int
length_base(int sym)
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

/* RFC 1951 §3.2.5: 距離符号 0-29 の基準値と
 * 追加ビット数。距離の上限は 32,768。 */
static int
distance_extra(int sym)
{
    if (sym < 4)
        return 0;
    return sym / 2 - 1;
}

static int
distance_base(int sym)
{
    int group;
    int rest;
    if (sym < 4)
        return 1 + sym;
    group = (sym - 4) / 2;
    rest = (sym - 4) % 2;
    return 1 + (1 << (group + 2)) + rest * (1 << (group + 1));
}

/* 出力 1 バイトを辞書窓へも写す。窓は循環し、
 * 後方参照はブロック境界をまたげる
 * (RFC 1951 §2、§3.2.3)。 */
static void
emit_byte(struct deflate_inflate_impl *st,
    struct cursor *cur, unsigned char b)
{
    unsigned char *out;
    unsigned char *window;
    out = cur->out;
    window = st->window;
    out[cur->produced] = b;
    cur->produced = cur->produced + 1;
    window[st->window_pos] = b;
    st->window_pos = (st->window_pos + 1) &
        (DEFLATE_WINDOW_SIZE - 1);
    if (st->history < DEFLATE_WINDOW_SIZE)
        st->history = st->history + 1;
    st->total_out = st->total_out + 1;
}

int
deflate_inflate_init(struct deflate_inflate *arg,
    unsigned char *window)
{
    struct deflate_inflate_impl *st;
    st = (struct deflate_inflate_impl *)arg;
    if (st == NULL || window == NULL ||
        sizeof(*st) > sizeof(*arg))
        return DEFLATE_INVALID_ARGUMENT;
    zero_bytes((unsigned char *)st, sizeof(*st));
    st->window = window;
    st->phase = PH_BLOCK;
    return 0;
}

/* 事前辞書。区間単位の伸長で、前の区間の末尾を
 * 辞書として渡す使い方を想定する (自前判断)。
 * 32KB を超える分は末尾だけが効く。 */
int
deflate_inflate_dictionary(struct deflate_inflate *arg,
    unsigned char *dict, size_t len)
{
    struct deflate_inflate_impl *st;
    size_t i;
    st = (struct deflate_inflate_impl *)arg;
    size_t start;
    if (st == NULL || (len > 0 && dict == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->started)
        return DEFLATE_INVALID_ARGUMENT;
    start = 0;
    if (len > DEFLATE_WINDOW_SIZE)
        start = len - DEFLATE_WINDOW_SIZE;
    for (i = start; i < len; i++) {
        unsigned char *window;
        window = st->window;
        window[st->window_pos] = dict[i];
        st->window_pos = (st->window_pos + 1) &
            (DEFLATE_WINDOW_SIZE - 1);
        if (st->history < DEFLATE_WINDOW_SIZE)
            st->history = st->history + 1;
    }
    return 0;
}

/* STREAM_END の後に、先読みで消費した形式の
 * 終わりより先のバイトを取り戻す。最後の
 * バイトの余りビット (詰め物) は捨てる
 * (RFC 1951 §3.1.1)。 */
size_t
deflate_inflate_leftover(struct deflate_inflate *arg,
    unsigned char *out, size_t cap)
{
    struct deflate_inflate_impl *st;
    int padding;
    st = (struct deflate_inflate_impl *)arg;
    int whole;
    size_t n;
    size_t i;
    if (st == NULL || !st->ended || out == NULL)
        return 0;
    padding = st->bitcnt % 8;
    whole = st->bitcnt / 8;
    n = whole;
    if (n > cap)
        n = cap;
    for (i = 0; i < n; i++)
        out[i] = (unsigned char)
            (st->bitbuf >> (padding + 8 * (int)i));
    st->bitbuf = st->bitbuf >> (padding + 8 * (int)n);
    st->bitcnt -= padding + 8 * (int)n;
    return n;
}

/* RFC 1951 §3.2.7: 動的 Huffman の符号長字母の
 * 並び順。 */
static int
clen_order(int i)
{
    int order[19];
    order[0] = 16; order[1] = 17; order[2] = 18;
    order[3] = 0; order[4] = 8; order[5] = 7;
    order[6] = 9; order[7] = 6; order[8] = 10;
    order[9] = 5; order[10] = 11; order[11] = 4;
    order[12] = 12; order[13] = 3; order[14] = 13;
    order[15] = 2; order[16] = 14; order[17] = 1;
    order[18] = 15;
    return order[i];
}

static int
block_done(struct deflate_inflate_impl *st)
{
    if (st->final_block) {
        st->phase = PH_DONE;
        st->ended = 1;
        return DEFLATE_STREAM_END;
    }
    st->phase = PH_BLOCK;
    return 0;
}

/* 動的 Huffman の表を読み終えたら、literal /
 * length 側と distance 側の表を作る
 * (RFC 1951 §3.2.7)。終端符号 256 の符号長が
 * 0 の表は受け付けない。 */
static int
build_dynamic(struct deflate_inflate_impl *st)
{
    int r;
    if (st->lengths[256] == 0)
        return DEFLATE_FORMAT_ERROR;
    r = build_huffman(&st->lit, st->lengths, st->hlit, 0);
    if (r != 0)
        return DEFLATE_FORMAT_ERROR;
    if (st->hdist == 1 && st->lengths[st->hlit] == 0) {
        /* 距離符号が無く全て literal の場合 */
        st->dist_none = 1;
        return 0;
    }
    st->dist_none = 0;
    r = build_huffman(&st->dist,
        st->lengths + st->hlit, st->hdist, 1);
    if (r != 0)
        return DEFLATE_FORMAT_ERROR;
    return 0;
}

int
deflate_inflate(struct deflate_inflate *arg,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced)
{
    struct deflate_inflate_impl *st;
    struct cursor cur;
    st = (struct deflate_inflate_impl *)arg;
    int r;
    int sym;
    int dsym;
    int len;
    int dist;
    uint32_t v;

    if (used != NULL)
        *used = 0;
    if (produced != NULL)
        *produced = 0;
    if (st == NULL || used == NULL || produced == NULL ||
        st->window == NULL ||
        (in_len > 0 && in == NULL) ||
        (out_cap > 0 && out == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->error != 0)
        return st->error;
    if (st->ended)
        return DEFLATE_STREAM_END;
    st->started = 1;
    cur.in = in;
    cur.in_len = in_len;
    cur.in_pos = 0;
    cur.finish = finish;
    cur.out = out;
    cur.out_cap = out_cap;
    cur.produced = 0;
    r = DEFLATE_NEED_INPUT;

    while (1) {
        if (st->phase == PH_BLOCK) {
            /* RFC 1951 §3.2.3: BFINAL と BTYPE */
            r = need_bits(st, &cur, 3);
            if (r != 0)
                break;
            st->final_block = (int)take_bits(st, 1);
            v = take_bits(st, 2);
            if (v == 0) {
                st->phase = PH_STORED_HEAD;
            } else if (v == 1) {
                r = build_fixed(st);
                if (r != 0)
                    break;
                st->phase = PH_SYMBOLS;
            } else if (v == 2) {
                st->phase = PH_DYN_COUNTS;
            } else {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
        } else if (st->phase == PH_STORED_HEAD) {
            /* RFC 1951 §3.2.4: バイト境界まで
             * 読み飛ばし、LEN と NLEN を読む。
             * 多バイト整数は下位バイトから
             * (§3.1)。 */
            fill_bits(st, &cur);
            v = st->bitcnt % 8;
            st->bitbuf = st->bitbuf >> v;
            st->bitcnt -= v;
            r = need_bits(st, &cur, 32);
            if (r != 0) {
                /* 読み飛ばした詰め物は戻せないが、
                 * bitcnt の剰余は 0 のまま保たれる
                 * ので、再開しても境界は合う */
                break;
            }
            v = take_bits(st, 32);
            if ((v & 0xffff) != ((~v >> 16) & 0xffff)) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            st->stored_left = v & 0xffff;
            st->phase = PH_STORED_COPY;
        } else if (st->phase == PH_STORED_COPY) {
            while (st->stored_left > 0 &&
                   cur.produced < cur.out_cap) {
                if (st->bitcnt >= 8) {
                    emit_byte(st, &cur,
                        (unsigned char)take_bits(st, 8));
                    st->stored_left = st->stored_left - 1;
                } else if (cur.in_pos < cur.in_len) {
                    emit_byte(st, &cur, cur.in[cur.in_pos]);
                    cur.in_pos++;
                    st->stored_left = st->stored_left - 1;
                } else {
                    break;
                }
            }
            if (st->stored_left == 0) {
                r = block_done(st);
                if (r != 0)
                    break;
                continue;
            }
            if (cur.produced >= cur.out_cap)
                r = DEFLATE_OUTPUT_FULL;
            else if (cur.finish)
                r = DEFLATE_TRUNCATED;
            else
                r = DEFLATE_NEED_INPUT;
            break;
        } else if (st->phase == PH_DYN_COUNTS) {
            /* RFC 1951 §3.2.7: HLIT / HDIST / HCLEN */
            r = need_bits(st, &cur, 14);
            if (r != 0)
                break;
            st->hlit = (int)take_bits(st, 5) + 257;
            st->hdist = (int)take_bits(st, 5) + 1;
            st->hclen = (int)take_bits(st, 4) + 4;
            for (len = 0; len < 320; len++)
                st->lengths[len] = 0;
            st->dyn_index = 0;
            st->phase = PH_DYN_CLEN;
        } else if (st->phase == PH_DYN_CLEN) {
            /* 符号長字母の符号長は 3 ビットずつ */
            while (st->dyn_index < st->hclen) {
                r = need_bits(st, &cur, 3);
                if (r != 0)
                    break;
                st->lengths[clen_order(st->dyn_index)] =
                    (int)take_bits(st, 3);
                st->dyn_index = st->dyn_index + 1;
            }
            if (st->dyn_index < st->hclen)
                break;
            r = build_huffman(&st->lit, st->lengths, 19, 0);
            if (r != 0) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            for (len = 0; len < 320; len++)
                st->lengths[len] = 0;
            st->dyn_index = 0;
            st->dyn_prev = -1;
            st->dyn_repeat = 0;
            st->dyn_repeat_len = 0;
            st->phase = PH_DYN_LENGTHS;
        } else if (st->phase == PH_DYN_LENGTHS) {
            /* 符号長列は literal/length 側から
             * distance 側へまたいで繰り返せる
             * (RFC 1951 §3.2.7)。繰り返し符号
             * 16 / 17 / 18 の追加ビットもここ。 */
            r = 0;
            while (st->dyn_index < st->hlit + st->hdist) {
                if (st->dyn_repeat > 0) {
                    st->lengths[st->dyn_index] =
                        st->dyn_repeat_len;
                    st->dyn_prev = st->dyn_repeat_len;
                    st->dyn_index = st->dyn_index + 1;
                    st->dyn_repeat = st->dyn_repeat - 1;
                    continue;
                }
                fill_bits(st, &cur);
                if (st->bitcnt < 12 &&
                    cur.in_pos >= cur.in_len && !cur.finish) {
                    r = DEFLATE_NEED_INPUT;
                    break;
                }
                sym = decode_symbol(st, &st->lit, &cur);
                if (sym < 0) {
                    r = sym == -5 ? DEFLATE_NEED_INPUT : sym;
                    break;
                }
                if (sym < 16) {
                    st->lengths[st->dyn_index] = sym;
                    st->dyn_prev = sym;
                    st->dyn_index = st->dyn_index + 1;
                } else if (sym == 16) {
                    if (st->dyn_prev < 0) {
                        r = DEFLATE_FORMAT_ERROR;
                        break;
                    }
                    r = need_bits(st, &cur, 2);
                    if (r != 0)
                        break;
                    st->dyn_repeat = 3 + (int)take_bits(st, 2);
                    st->dyn_repeat_len = st->dyn_prev;
                } else if (sym == 17) {
                    r = need_bits(st, &cur, 3);
                    if (r != 0)
                        break;
                    st->dyn_repeat = 3 + (int)take_bits(st, 3);
                    st->dyn_repeat_len = 0;
                } else {
                    r = need_bits(st, &cur, 7);
                    if (r != 0)
                        break;
                    st->dyn_repeat = 11 + (int)take_bits(st, 7);
                    st->dyn_repeat_len = 0;
                }
                if (st->dyn_index + st->dyn_repeat >
                    st->hlit + st->hdist) {
                    r = DEFLATE_FORMAT_ERROR;
                    break;
                }
            }
            if (r != 0)
                break;
            if (st->dyn_index < st->hlit + st->hdist) {
                r = DEFLATE_NEED_INPUT;
                break;
            }
            r = build_dynamic(st);
            if (r != 0)
                break;
            st->phase = PH_SYMBOLS;
        } else if (st->phase == PH_SYMBOLS) {
            /* 後方参照の途中なら先に写す。重なる
             * 参照も 1 バイトずつ写せば正しく
             * 伸びる (RFC 1951 §3.2.3)。 */
            while (st->match_left > 0 &&
                   cur.produced < cur.out_cap) {
                v = (st->window_pos - st->match_dist) &
                    (DEFLATE_WINDOW_SIZE - 1);
                emit_byte(st, &cur, st->window[v]);
                st->match_left = st->match_left - 1;
            }
            if (st->match_left > 0) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            if (cur.produced >= cur.out_cap) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            /* 記号 1 個分 (符号 + 追加ビット +
             * 距離符号 + 追加ビット) を一括で
             * 判定できるだけ先読みする。足りない
             * 間は入力不足として戻る (自前判断)。
             * 終わりが宣言されていれば、ある分で
             * 判定し、足りなければ切断エラー。 */
            fill_bits(st, &cur);
            if (st->bitcnt < 48 &&
                cur.in_pos >= cur.in_len && !cur.finish) {
                r = DEFLATE_NEED_INPUT;
                break;
            }
            sym = decode_symbol(st, &st->lit, &cur);
            if (sym < 0) {
                r = sym == -5 ? DEFLATE_NEED_INPUT : sym;
                break;
            }
            if (sym < 256) {
                emit_byte(st, &cur, (unsigned char)sym);
                continue;
            }
            if (sym == 256) {
                r = block_done(st);
                if (r != 0)
                    break;
                continue;
            }
            if (sym > 285) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            r = need_bits(st, &cur, length_extra(sym));
            if (r != 0)
                break;
            len = length_base(sym) +
                (int)take_bits(st, length_extra(sym));
            if (st->dist_none) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            dsym = decode_symbol(st, &st->dist, &cur);
            if (dsym < 0) {
                r = dsym == -5 ? DEFLATE_NEED_INPUT : dsym;
                break;
            }
            if (dsym > 29) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            r = need_bits(st, &cur, distance_extra(dsym));
            if (r != 0)
                break;
            dist = distance_base(dsym) +
                (int)take_bits(st, distance_extra(dsym));
            /* 出力の先頭より前は指せない
             * (RFC 1951 §3.2.3) */
            if (dist > (int)st->history) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            st->match_left = len;
            st->match_dist = dist;
        } else {
            r = DEFLATE_STREAM_END;
            break;
        }
    }
    if (r < 0)
        st->error = r;
    *used = cur.in_pos;
    *produced = cur.produced;
    return r;
}

/* ここから gzip 包み (RFC 1952)。メンバー列を
 * 読み、任意欄を読み飛ばし、CRC32 と ISIZE を
 * 照合する。トレーラ照合と FHCRC 照合は、
 * RFC の最低限より厳しい自前判断。 */

int
gzip_inflate_init(struct gzip_inflate *arg,
    unsigned char *window)
{
    struct gzip_inflate_impl *st;
    st = (struct gzip_inflate_impl *)arg;
    if (st == NULL || window == NULL ||
        sizeof(*st) > sizeof(*arg))
        return DEFLATE_INVALID_ARGUMENT;
    zero_bytes((unsigned char *)st, sizeof(*st));
    st->phase = GZ_HEADER;
    return deflate_inflate_init(
        (struct deflate_inflate *)&st->inflate, window);
}

/* ヘッダの任意欄は FEXTRA、FNAME、FCOMMENT、
 * FHCRC の順 (RFC 1952 §2.3)。次に読む局面を
 * 決める。stage は終えた欄の番号。 */
static void
gzip_next_optional(struct gzip_inflate_impl *st, int stage)
{
    if (stage < 1 && (st->flags & 4)) {
        st->phase = GZ_EXTRA_LEN;
        st->extra_index = 0;
        st->extra_left = 0;
        return;
    }
    if (stage < 2 && (st->flags & 8)) {
        st->phase = GZ_NAME;
        return;
    }
    if (stage < 3 && (st->flags & 16)) {
        st->phase = GZ_COMMENT;
        return;
    }
    if (stage < 4 && (st->flags & 2)) {
        st->phase = GZ_HCRC;
        st->extra_index = 0;
        st->extra_left = 0;
        return;
    }
    deflate_inflate_init(
        (struct deflate_inflate *)&st->inflate,
        st->inflate.window);
    st->crc = 0;
    st->member_out = 0;
    st->phase = GZ_DATA;
}

int
gzip_inflate(struct gzip_inflate *arg,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced)
{
    struct gzip_inflate_impl *st;
    size_t in_pos;
    st = (struct gzip_inflate_impl *)arg;
    size_t out_pos;
    size_t seg_used;
    size_t seg_produced;
    unsigned char *seg;
    size_t seg_len;
    int seg_from_queue;
    int r;
    int b;
    int have;

    if (used != NULL)
        *used = 0;
    if (produced != NULL)
        *produced = 0;
    if (st == NULL || used == NULL || produced == NULL ||
        st->inflate.window == NULL ||
        (in_len > 0 && in == NULL) ||
        (out_cap > 0 && out == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->error != 0)
        return st->error;
    in_pos = 0;
    out_pos = 0;
    r = DEFLATE_NEED_INPUT;

    while (1) {
        if (st->phase == GZ_DATA) {
            if (out_pos >= out_cap) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            if (st->queue_pos < st->queue_len) {
                seg = st->queue + st->queue_pos;
                seg_len = st->queue_len - st->queue_pos;
                seg_from_queue = 1;
            } else {
                seg = in + in_pos;
                seg_len = in_len - in_pos;
                seg_from_queue = 0;
            }
            r = deflate_inflate(
                (struct deflate_inflate *)&st->inflate,
                seg, seg_len,
                finish && (!seg_from_queue || in_pos >= in_len),
                &seg_used, out + out_pos, out_cap - out_pos,
                &seg_produced);
            st->crc = deflate_crc32(st->crc,
                out + out_pos, seg_produced);
            st->member_out += seg_produced;
            out_pos += seg_produced;
            if (seg_from_queue)
                st->queue_pos += (int)seg_used;
            else
                in_pos += seg_used;
            if (r == DEFLATE_STREAM_END) {
                /* 先読み分をトレーラ読みへ回す */
                st->queue_len = (int)deflate_inflate_leftover(
                    (struct deflate_inflate *)&st->inflate,
                    st->queue, sizeof(st->queue));
                st->queue_pos = 0;
                st->trailer_index = 0;
                st->trailer_crc = 0;
                st->trailer_isize = 0;
                st->phase = GZ_TRAILER;
                continue;
            }
            if (r == DEFLATE_NEED_INPUT && seg_from_queue &&
                in_pos < in_len)
                continue;
            break;
        }

        /* ヘッダとトレーラは 1 バイトずつ読む。
         * 供給源は先読みの残りが先、次に呼び手の
         * 入力。 */
        have = 0;
        b = 0;
        if (st->queue_pos < st->queue_len) {
            b = st->queue[st->queue_pos];
            st->queue_pos = st->queue_pos + 1;
            have = 1;
        } else if (in_pos < in_len) {
            b = in[in_pos];
            in_pos++;
            have = 1;
        }
        if (!have) {
            if (!finish) {
                r = DEFLATE_NEED_INPUT;
            } else if (st->phase == GZ_HEADER &&
                       st->header_index == 0 &&
                       st->members > 0) {
                r = DEFLATE_STREAM_END;
            } else if (st->members > 0 &&
                       st->phase == GZ_HEADER) {
                /* 最後のメンバーの後の余分な
                 * バイト (RFC 1952 §2.2) */
                r = DEFLATE_FORMAT_ERROR;
            } else {
                r = DEFLATE_TRUNCATED;
            }
            break;
        }

        if (st->phase == GZ_TRAILER) {
            /* RFC 1952 §2.3.1: CRC32 と ISIZE は
             * 下位バイトから (§2.1) */
            if (st->trailer_index < 4)
                st->trailer_crc = st->trailer_crc |
                    ((uint32_t)b << (8 * st->trailer_index));
            else
                st->trailer_isize = st->trailer_isize |
                    ((uint32_t)b <<
                     (8 * (st->trailer_index - 4)));
            st->trailer_index = st->trailer_index + 1;
            if (st->trailer_index == 8) {
                if (st->trailer_crc != st->crc ||
                    st->trailer_isize !=
                        (uint32_t)st->member_out) {
                    r = DEFLATE_CHECKSUM_ERROR;
                    break;
                }
                st->members = st->members + 1;
                st->header_index = 0;
                st->header_crc = 0;
                st->flags = 0;
                st->phase = GZ_HEADER;
                if (finish &&
                    st->queue_pos >= st->queue_len &&
                    in_pos >= in_len) {
                    r = DEFLATE_STREAM_END;
                    break;
                }
            }
            continue;
        }

        /* FHCRC の 2 バイト以外はヘッダ CRC の
         * 対象 (RFC 1952 §2.3.1) */
        if (st->phase != GZ_HCRC) {
            unsigned char one;
            one = (unsigned char)b;
            st->header_crc =
                deflate_crc32(st->header_crc, &one, 1);
        }

        if (st->phase == GZ_HEADER) {
            /* 固定ヘッダ 10 バイト (RFC 1952
             * §2.3.1)。ID1 / ID2 / CM の検査と
             * 予約ビットのエラーは §2.3.1.2。 */
            if (st->header_index == 0 && b != 0x1f) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            if (st->header_index == 1 && b != 0x8b) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            if (st->header_index == 2 && b != 8) {
                r = DEFLATE_FORMAT_ERROR;
                break;
            }
            if (st->header_index == 3) {
                if (b & 0xe0) {
                    r = DEFLATE_FORMAT_ERROR;
                    break;
                }
                st->flags = b;
            }
            st->header_index = st->header_index + 1;
            if (st->header_index == 10)
                gzip_next_optional(st, 0);
        } else if (st->phase == GZ_EXTRA_LEN) {
            /* XLEN は下位バイトから (RFC 1952
             * §2.3.1)。副欄の中身は読み飛ばす
             * (§2.3.1.1)。 */
            st->extra_left = st->extra_left |
                (b << (8 * st->extra_index));
            st->extra_index = st->extra_index + 1;
            if (st->extra_index == 2) {
                if (st->extra_left == 0)
                    gzip_next_optional(st, 1);
                else
                    st->phase = GZ_EXTRA;
            }
        } else if (st->phase == GZ_EXTRA) {
            st->extra_left = st->extra_left - 1;
            if (st->extra_left == 0)
                gzip_next_optional(st, 1);
        } else if (st->phase == GZ_NAME) {
            if (b == 0)
                gzip_next_optional(st, 2);
        } else if (st->phase == GZ_COMMENT) {
            if (b == 0)
                gzip_next_optional(st, 3);
        } else if (st->phase == GZ_HCRC) {
            st->extra_left = st->extra_left |
                (b << (8 * st->extra_index));
            st->extra_index = st->extra_index + 1;
            if (st->extra_index == 2) {
                if (st->extra_left !=
                    (int)(st->header_crc & 0xffff)) {
                    r = DEFLATE_CHECKSUM_ERROR;
                    break;
                }
                gzip_next_optional(st, 4);
            }
        }
    }
    if (r < 0)
        st->error = r;
    *used = in_pos;
    *produced = out_pos;
    return r;
}

/* ここから圧縮側 (段1)。固定 Huffman ブロック
 * (RFC 1951 §3.2.6) と無圧縮ブロック (§3.2.4)
 * だけを出す。動的 Huffman は段2。圧縮率は
 * 追い込まず、正しさと相互運用を優先する。
 * 調整点 (ブロックの大きさ、ハッシュ表の
 * 大きさ、探索の深さ) は deflate.h の定数と
 * 設定構造体に集めてある (自前判断)。 */

#define DF_ACCUMULATE 0
#define DF_EMIT 1
#define DF_DONE 2

#define GZD_HEADER 0
#define GZD_NAME 1
#define GZD_DATA 2
#define GZD_TRAILER 3
#define GZD_DONE 4

/* 候補が無い印。座標は履歴側が負、ブロック内が
 * 0 以上なので、範囲外の値を使う (自前判断)。 */
#define DF_NO_CANDIDATE (-100000)

/* 圧縮状態の実体。公開側 (deflate.h) は不透明な
 * 領域だけを持ち、ここで実体へ読み替える。 */
struct deflate_deflate_work_impl {
    unsigned char input[DEFLATE_DEFLATE_BLOCK_SIZE];
    unsigned char history[DEFLATE_WINDOW_SIZE];
    uint32_t tokens[DEFLATE_DEFLATE_BLOCK_SIZE];
    int32_t head[DEFLATE_DEFLATE_HASH_SIZE];
    int32_t prev[DEFLATE_DEFLATE_BLOCK_SIZE];
};

/* 状態の小さい欄は配列に詰める。IwaC の構造体
 * メンバ総数の上限 (合計 160) に、コマンドの
 * 翻訳単位全体で当たらないための形 (実測)。
 * 欄の意味は下の番号で引く。 */
#define DF_V_MAX_CHAIN 0
#define DF_V_PHASE 1
#define DF_V_STARTED 2
#define DF_V_ENDED 3
#define DF_V_ERROR 4
#define DF_V_BLOCK_LEN 5
#define DF_V_HISTORY_LEN 6
#define DF_V_TOKEN_COUNT 7
#define DF_V_TOKEN_INDEX 8
#define DF_V_BLOCK_FINAL 9
#define DF_V_BLOCK_STORED 10
#define DF_V_HEADER_DONE 11
#define DF_V_END_DONE 12
#define DF_V_STORED_POS 13
#define DF_V_STORED_STAGE 14
#define DF_V_BITCNT 15

struct deflate_deflate_impl {
    struct deflate_deflate_work_impl *work;
    uint64_t bitbuf;
    uint64_t total_in;
    int32_t v[16];
};

#define GZD_V_PHASE 0
#define GZD_V_ERROR 1
#define GZD_V_CRC 2
#define GZD_V_MTIME 3
#define GZD_V_HEADER_INDEX 4
#define GZD_V_NAME_INDEX 5
#define GZD_V_TRAILER_INDEX 6

struct gzip_deflate_impl {
    struct deflate_deflate_impl deflate;
    unsigned char *name;
    uint64_t total_in;
    int32_t v[7];
};

int
deflate_deflate_init(struct deflate_deflate *arg,
    struct deflate_deflate_work *work, int max_chain)
{
    struct deflate_deflate_impl *st;
    st = (struct deflate_deflate_impl *)arg;
    if (st == NULL || work == NULL ||
        sizeof(*st) > sizeof(*arg) ||
        sizeof(struct deflate_deflate_work_impl) >
            sizeof(*work))
        return DEFLATE_INVALID_ARGUMENT;
    if (max_chain < 0 || max_chain > 4096)
        return DEFLATE_INVALID_ARGUMENT;
    zero_bytes((unsigned char *)st, sizeof(*st));
    st->work =
        (struct deflate_deflate_work_impl *)work;
    st->v[DF_V_MAX_CHAIN] = DEFLATE_DEFLATE_MAX_CHAIN;
    if (max_chain != 0)
        st->v[DF_V_MAX_CHAIN] = max_chain;
    st->v[DF_V_PHASE] = DF_ACCUMULATE;
    return 0;
}

/* 事前辞書。区間単位の圧縮で、前の区間の末尾を
 * 辞書として渡す使い方を想定する (自前判断)。
 * 32KB を超える分は末尾だけが効く。伸長側にも
 * 同じ辞書を渡す約束になる。 */
int
deflate_deflate_dictionary(struct deflate_deflate *arg,
    unsigned char *dict, size_t len)
{
    struct deflate_deflate_impl *st;
    size_t i;
    st = (struct deflate_deflate_impl *)arg;
    size_t start;
    size_t keep;
    if (st == NULL || st->work == NULL ||
        (len > 0 && dict == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->v[DF_V_STARTED])
        return DEFLATE_INVALID_ARGUMENT;
    start = 0;
    keep = len;
    if (len > DEFLATE_WINDOW_SIZE) {
        start = len - DEFLATE_WINDOW_SIZE;
        keep = DEFLATE_WINDOW_SIZE;
    }
    for (i = 0; i < keep; i++)
        st->work->history[i] = dict[start + i];
    st->v[DF_V_HISTORY_LEN] = (uint32_t)keep;
    return 0;
}

/* 座標のバイトを読む。負の座標は履歴
 * (-history_len から -1)、0 以上はブロック内。
 * 重なる一致の比較でもこの読み方で正しい
 * (RFC 1951 §3.2.3)。 */
static int
df_byte(struct deflate_deflate_impl *st, int32_t pos)
{
    if (pos < 0)
        return st->work->history[st->v[DF_V_HISTORY_LEN] + pos];
    return st->work->input[pos];
}

/* 3 バイト列のハッシュ (自前判断)。一致の最小
 * 長さが 3 であること (RFC 1951 §3.2.5) から、
 * 3 バイトを鍵にする。 */
static int
df_hash(struct deflate_deflate_impl *st, int32_t pos)
{
    uint32_t v;
    v = (uint32_t)df_byte(st, pos);
    v = (v << 5) ^ (uint32_t)df_byte(st, pos + 1);
    v = (v << 5) ^ (uint32_t)df_byte(st, pos + 2);
    return (int)(v & (DEFLATE_DEFLATE_HASH_SIZE - 1));
}

static void
df_insert(struct deflate_deflate_impl *st, int32_t pos)
{
    int h;
    h = df_hash(st, pos);
    st->work->prev[pos] = st->work->head[h];
    st->work->head[h] = pos;
}

/* 固定 Huffman の符号長 (RFC 1951 §3.2.6) と、
 * 記号 1 個分のビット数。ブロック選択の費用
 * 計算に使う。 */
static int
df_literal_bits(int sym)
{
    if (sym < 144)
        return 8;
    if (sym < 256)
        return 9;
    if (sym < 280)
        return 7;
    return 8;
}

/* 長さから長さ符号と追加ビット値を決める
 * (RFC 1951 §3.2.5)。長さ 258 は符号 285 で、
 * 追加ビットを持たない。 */
static int
df_length_symbol(int len, int *extra_value)
{
    int sym;
    if (len == 258) {
        *extra_value = 0;
        return 285;
    }
    for (sym = 257; sym <= 284; sym++) {
        if (len >= length_base(sym) &&
            len < length_base(sym) +
                (1 << length_extra(sym))) {
            *extra_value = len - length_base(sym);
            return sym;
        }
    }
    *extra_value = 0;
    return 285;
}

static int
df_distance_symbol(int dist, int *extra_value)
{
    int sym;
    for (sym = 0; sym <= 29; sym++) {
        if (dist >= distance_base(sym) &&
            dist < distance_base(sym) +
                (1 << distance_extra(sym))) {
            *extra_value = dist - distance_base(sym);
            return sym;
        }
    }
    *extra_value = 0;
    return 29;
}

/* ブロックを記号列へ変え、固定 Huffman と
 * 無圧縮のどちらで出すかをビット数の比較で
 * 決める (自前判断)。一致探索は素朴な貪欲法で、
 * ハッシュの鎖を max_chain 個まで辿る。遅延
 * 評価は段2のチューニング対象として残す。 */
static void
df_tokenize(struct deflate_deflate_impl *st)
{
    int32_t i;
    int32_t len;
    int32_t cand;
    int attempts;
    int best_len;
    int best_dist;
    int match_len;
    int max_len;
    int dist;
    int advance;
    int32_t p;
    uint64_t fixed_bits;
    uint64_t stored_bits;
    int extra_value;
    int sym;

    len = (int32_t)st->v[DF_V_BLOCK_LEN];
    for (i = 0; i < DEFLATE_DEFLATE_HASH_SIZE; i++)
        st->work->head[i] = DF_NO_CANDIDATE;
    /* 履歴の位置を候補として登録する。履歴側の
     * 鎖は辿らず、ハッシュごとの最新位置だけが
     * 候補になる (自前判断)。 */
    if (len >= 3) {
        for (i = -(int32_t)st->v[DF_V_HISTORY_LEN]; i < 0; i++)
            st->work->head[df_hash(st, i)] = i;
    }
    st->v[DF_V_TOKEN_COUNT] = 0;
    fixed_bits = 3 + 7;
    i = 0;
    while (i < len) {
        best_len = 0;
        best_dist = 0;
        if (len - i >= 3) {
            cand = st->work->head[df_hash(st, i)];
            attempts = st->v[DF_V_MAX_CHAIN];
            max_len = len - i;
            if (max_len > 258)
                max_len = 258;
            while (cand != DF_NO_CANDIDATE &&
                   attempts > 0) {
                attempts = attempts - 1;
                dist = i - cand;
                if (dist > DEFLATE_WINDOW_SIZE)
                    break;
                if (dist >= 1) {
                    match_len = 0;
                    while (match_len < max_len &&
                           df_byte(st, cand + match_len) ==
                               st->work->input[i + match_len])
                        match_len = match_len + 1;
                    if (match_len >= 3 &&
                        match_len > best_len) {
                        best_len = match_len;
                        best_dist = dist;
                        if (match_len >= max_len)
                            break;
                    }
                }
                if (cand < 0)
                    break;
                cand = st->work->prev[cand];
            }
        }
        if (best_len >= 3) {
            st->work->tokens[st->v[DF_V_TOKEN_COUNT]] =
                0x80000000 |
                ((uint32_t)best_dist << 9) |
                (uint32_t)best_len;
            sym = df_length_symbol(best_len, &extra_value);
            fixed_bits += df_literal_bits(sym) +
                length_extra(sym) + 5 +
                distance_extra(
                    df_distance_symbol(best_dist,
                        &extra_value));
            advance = best_len;
        } else {
            st->work->tokens[st->v[DF_V_TOKEN_COUNT]] =
                st->work->input[i];
            fixed_bits +=
                df_literal_bits(st->work->input[i]);
            advance = 1;
        }
        st->v[DF_V_TOKEN_COUNT] = st->v[DF_V_TOKEN_COUNT] + 1;
        for (p = i; p < i + advance; p++) {
            if (p + 2 < len)
                df_insert(st, p);
        }
        i = i + advance;
    }
    /* 無圧縮は、ヘッダ 3 ビットの後にバイト境界
     * まで詰め、LEN / NLEN の 4 バイトと本体
     * (RFC 1951 §3.2.4)。現在のビット位置で
     * 詰め物の長さが変わる。 */
    stored_bits = 3;
    stored_bits += (8 - ((st->v[DF_V_BITCNT] + 3) % 8)) % 8;
    stored_bits += 32 + (uint64_t)len * 8;
    st->v[DF_V_BLOCK_STORED] = fixed_bits >= stored_bits;
    st->v[DF_V_TOKEN_INDEX] = 0;
    st->v[DF_V_STORED_POS] = 0;
    st->v[DF_V_STORED_STAGE] = 0;
    st->v[DF_V_HEADER_DONE] = 0;
    st->v[DF_V_END_DONE] = 0;
}

/* ビット列の書き手 (RFC 1951 §3.1.1)。通常の
 * 要素は下位ビットから詰め、Huffman 符号は
 * 上位ビットから書く。溜まったバイトは出力先
 * へ移し、移し切れない分は bitbuf に残す。 */
static void
df_flush_bits(struct deflate_deflate_impl *st,
    struct cursor *cur)
{
    unsigned char *out;
    out = cur->out;
    while (st->v[DF_V_BITCNT] >= 8 &&
           cur->produced < cur->out_cap) {
        out[cur->produced] =
            (unsigned char)(st->bitbuf & 0xff);
        cur->produced = cur->produced + 1;
        st->bitbuf = st->bitbuf >> 8;
        st->v[DF_V_BITCNT] -= 8;
    }
}

static void
df_put_bits(struct deflate_deflate_impl *st,
    struct cursor *cur, uint32_t value, int n)
{
    if (n == 0)
        return;
    st->bitbuf = st->bitbuf |
        ((uint64_t)value << st->v[DF_V_BITCNT]);
    st->v[DF_V_BITCNT] += n;
    df_flush_bits(st, cur);
}

static void
df_put_code(struct deflate_deflate_impl *st,
    struct cursor *cur, int code, int n)
{
    uint32_t reversed;
    int i;
    reversed = 0;
    for (i = 0; i < n; i++) {
        reversed = (reversed << 1) |
            (uint32_t)((code >> i) & 1);
    }
    df_put_bits(st, cur, reversed, n);
}

/* 固定 Huffman の正準符号 (RFC 1951 §3.2.2・
 * §3.2.6)。符号長の並びから決まる値を式で
 * 表す。境界記号はテスト D1-07 で確かめる。 */
static int
df_fixed_code(int sym)
{
    if (sym < 144)
        return 0x30 + sym;
    if (sym < 256)
        return 0x190 + (sym - 144);
    if (sym < 280)
        return sym - 256;
    return 0xc0 + (sym - 280);
}

static void
df_put_symbol(struct deflate_deflate_impl *st,
    struct cursor *cur, int sym)
{
    df_put_code(st, cur, df_fixed_code(sym),
        df_literal_bits(sym));
}

/* ブロックを出し切ったら履歴を更新する。次
 * ブロックの後方参照は、直前 32KB まで届く
 * (RFC 1951 §2)。 */
static void
df_block_finished(struct deflate_deflate_impl *st)
{
    uint32_t keep;
    uint32_t from_history;
    uint32_t i;
    keep = st->v[DF_V_HISTORY_LEN] + st->v[DF_V_BLOCK_LEN];
    if (keep > DEFLATE_WINDOW_SIZE)
        keep = DEFLATE_WINDOW_SIZE;
    from_history = 0;
    if (keep > st->v[DF_V_BLOCK_LEN])
        from_history = keep - st->v[DF_V_BLOCK_LEN];
    for (i = 0; i < from_history; i++) {
        st->work->history[i] = st->work->history[
            st->v[DF_V_HISTORY_LEN] - from_history + i];
    }
    for (i = 0; i < keep - from_history; i++) {
        st->work->history[from_history + i] =
            st->work->input[
                st->v[DF_V_BLOCK_LEN] - (keep - from_history) + i];
    }
    st->v[DF_V_HISTORY_LEN] = keep;
    st->v[DF_V_BLOCK_LEN] = 0;
}

/* ブロック 1 個分を出力へ移す。出し切ったら 1、
 * 出力先が満杯で残ったら 0。途中の状態は
 * 状態構造体に残り、次回続きから出す。 */
static int
df_emit_block(struct deflate_deflate_impl *st,
    struct cursor *cur)
{
    uint32_t token;
    int len;
    int dist;
    int sym;
    int extra_value;
    int pad;
    unsigned char *out;

    out = cur->out;
    df_flush_bits(st, cur);
    if (st->v[DF_V_BITCNT] >= 8)
        return 0;
    if (!st->v[DF_V_HEADER_DONE]) {
        /* RFC 1951 §3.2.3: BFINAL と BTYPE */
        df_put_bits(st, cur, st->v[DF_V_BLOCK_FINAL], 1);
        df_put_bits(st, cur, st->v[DF_V_BLOCK_STORED] ? 0 : 1, 2);
        st->v[DF_V_HEADER_DONE] = 1;
        if (st->v[DF_V_BLOCK_STORED]) {
            /* §3.2.4: バイト境界まで詰めてから
             * LEN と NLEN (下位バイトから) */
            pad = (8 - (st->v[DF_V_BITCNT] % 8)) % 8;
            df_put_bits(st, cur, 0, pad);
            df_put_bits(st, cur, st->v[DF_V_BLOCK_LEN], 16);
            df_put_bits(st, cur,
                (~st->v[DF_V_BLOCK_LEN]) & 0xffff, 16);
            st->v[DF_V_STORED_STAGE] = 1;
        }
        df_flush_bits(st, cur);
        if (st->v[DF_V_BITCNT] >= 8)
            return 0;
    }
    if (st->v[DF_V_BLOCK_STORED]) {
        while (st->v[DF_V_STORED_POS] < st->v[DF_V_BLOCK_LEN] &&
               cur->produced < cur->out_cap) {
            out[cur->produced] =
                st->work->input[st->v[DF_V_STORED_POS]];
            cur->produced = cur->produced + 1;
            st->v[DF_V_STORED_POS] = st->v[DF_V_STORED_POS] + 1;
        }
        if (st->v[DF_V_STORED_POS] < st->v[DF_V_BLOCK_LEN])
            return 0;
        return 1;
    }
    while (st->v[DF_V_TOKEN_INDEX] < st->v[DF_V_TOKEN_COUNT]) {
        df_flush_bits(st, cur);
        if (st->v[DF_V_BITCNT] >= 8)
            return 0;
        token = st->work->tokens[st->v[DF_V_TOKEN_INDEX]];
        st->v[DF_V_TOKEN_INDEX] = st->v[DF_V_TOKEN_INDEX] + 1;
        if ((token & 0x80000000) == 0) {
            df_put_symbol(st, cur, (int)(token & 0xff));
        } else {
            len = (int)(token & 0x1ff);
            dist = (int)((token >> 9) & 0xffff);
            sym = df_length_symbol(len, &extra_value);
            df_put_symbol(st, cur, sym);
            df_put_bits(st, cur, (uint32_t)extra_value,
                length_extra(sym));
            sym = df_distance_symbol(dist, &extra_value);
            /* 距離符号は 5 ビット (RFC 1951 §3.2.6) */
            df_put_code(st, cur, sym, 5);
            df_put_bits(st, cur, (uint32_t)extra_value,
                distance_extra(sym));
        }
    }
    if (!st->v[DF_V_END_DONE]) {
        df_flush_bits(st, cur);
        if (st->v[DF_V_BITCNT] >= 8)
            return 0;
        /* 終端符号 256 (RFC 1951 §3.2.3) */
        df_put_symbol(st, cur, 256);
        st->v[DF_V_END_DONE] = 1;
        if (st->v[DF_V_BLOCK_FINAL]) {
            pad = (8 - (st->v[DF_V_BITCNT] % 8)) % 8;
            df_put_bits(st, cur, 0, pad);
        }
    }
    df_flush_bits(st, cur);
    if (st->v[DF_V_BLOCK_FINAL] && st->v[DF_V_BITCNT] > 0)
        return 0;
    return 1;
}

int
deflate_deflate(struct deflate_deflate *arg,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced)
{
    struct deflate_deflate_impl *st;
    struct cursor cur;
    st = (struct deflate_deflate_impl *)arg;
    size_t take;
    int r;

    if (used != NULL)
        *used = 0;
    if (produced != NULL)
        *produced = 0;
    if (st == NULL || used == NULL || produced == NULL ||
        st->work == NULL ||
        (in_len > 0 && in == NULL) ||
        (out_cap > 0 && out == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->v[DF_V_ERROR] != 0)
        return st->v[DF_V_ERROR];
    if (st->v[DF_V_ENDED])
        return DEFLATE_STREAM_END;
    st->v[DF_V_STARTED] = 1;
    cur.in = in;
    cur.in_len = in_len;
    cur.in_pos = 0;
    cur.finish = finish;
    cur.out = out;
    cur.out_cap = out_cap;
    cur.produced = 0;
    r = DEFLATE_NEED_INPUT;

    while (1) {
        if (st->v[DF_V_PHASE] == DF_ACCUMULATE) {
            take = DEFLATE_DEFLATE_BLOCK_SIZE -
                st->v[DF_V_BLOCK_LEN];
            if (take > cur.in_len - cur.in_pos)
                take = cur.in_len - cur.in_pos;
            while (take > 0) {
                st->work->input[st->v[DF_V_BLOCK_LEN]] =
                    cur.in[cur.in_pos];
                st->v[DF_V_BLOCK_LEN] = st->v[DF_V_BLOCK_LEN] + 1;
                cur.in_pos = cur.in_pos + 1;
                st->total_in = st->total_in + 1;
                take = take - 1;
            }
            if (st->v[DF_V_BLOCK_LEN] <
                    DEFLATE_DEFLATE_BLOCK_SIZE &&
                !(finish && cur.in_pos >= cur.in_len)) {
                r = DEFLATE_NEED_INPUT;
                break;
            }
            /* 最後のブロックかどうかは、finish の
             * 宣言と残り入力で決まる (自前判断) */
            st->v[DF_V_BLOCK_FINAL] =
                finish && cur.in_pos >= cur.in_len;
            df_tokenize(st);
            st->v[DF_V_PHASE] = DF_EMIT;
        } else if (st->v[DF_V_PHASE] == DF_EMIT) {
            if (!df_emit_block(st, &cur)) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            df_block_finished(st);
            if (st->v[DF_V_BLOCK_FINAL]) {
                st->v[DF_V_PHASE] = DF_DONE;
                st->v[DF_V_ENDED] = 1;
                r = DEFLATE_STREAM_END;
                break;
            }
            st->v[DF_V_PHASE] = DF_ACCUMULATE;
            if (cur.in_pos >= cur.in_len && !finish) {
                r = DEFLATE_NEED_INPUT;
                break;
            }
        } else {
            r = DEFLATE_STREAM_END;
            break;
        }
    }
    *used = cur.in_pos;
    *produced = cur.produced;
    return r;
}

/* ここから gzip 包みの書き出し (RFC 1952)。
 * ヘッダは固定 10 バイトと、任意の元ファイル名
 * (FNAME) だけを書く。FEXTRA / FCOMMENT /
 * FHCRC は書かない (自前判断)。 */

int
gzip_deflate_init(struct gzip_deflate *arg,
    struct deflate_deflate_work *work,
    uint32_t mtime, unsigned char *name,
    int max_chain)
{
    struct gzip_deflate_impl *st;
    st = (struct gzip_deflate_impl *)arg;
    if (st == NULL || work == NULL ||
        sizeof(*st) > sizeof(*arg))
        return DEFLATE_INVALID_ARGUMENT;
    zero_bytes((unsigned char *)st, sizeof(*st));
    st->v[GZD_V_MTIME] = mtime;
    st->name = name;
    st->v[GZD_V_PHASE] = GZD_HEADER;
    return deflate_deflate_init(
        (struct deflate_deflate *)&st->deflate, work,
        max_chain);
}

int
gzip_deflate(struct gzip_deflate *arg,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced)
{
    struct gzip_deflate_impl *st;
    size_t in_pos;
    st = (struct gzip_deflate_impl *)arg;
    size_t out_pos;
    size_t seg_used;
    size_t seg_produced;
    int r;
    int b;
    unsigned char header[10];

    if (used != NULL)
        *used = 0;
    if (produced != NULL)
        *produced = 0;
    if (st == NULL || used == NULL || produced == NULL ||
        st->deflate.work == NULL ||
        (in_len > 0 && in == NULL) ||
        (out_cap > 0 && out == NULL))
        return DEFLATE_INVALID_ARGUMENT;
    if (st->v[GZD_V_ERROR] != 0)
        return st->v[GZD_V_ERROR];
    if (st->v[GZD_V_PHASE] == GZD_DONE)
        return DEFLATE_STREAM_END;
    in_pos = 0;
    out_pos = 0;
    r = DEFLATE_NEED_INPUT;

    while (1) {
        if (st->v[GZD_V_PHASE] == GZD_HEADER) {
            /* 固定ヘッダ (RFC 1952 §2.3.1)。
             * 多バイト整数は下位バイトから
             * (§2.1)。XFL は 0、OS は 255
             * (不明) とする自前判断。 */
            header[0] = 0x1f;
            header[1] = 0x8b;
            header[2] = 8;
            header[3] = (st->name != NULL &&
                st->name[0] != 0) ? 8 : 0;
            header[4] = st->v[GZD_V_MTIME] & 0xff;
            header[5] = (st->v[GZD_V_MTIME] >> 8) & 0xff;
            header[6] = (st->v[GZD_V_MTIME] >> 16) & 0xff;
            header[7] = (st->v[GZD_V_MTIME] >> 24) & 0xff;
            header[8] = 0;
            header[9] = 255;
            while (st->v[GZD_V_HEADER_INDEX] < 10 &&
                   out_pos < out_cap) {
                out[out_pos] = header[st->v[GZD_V_HEADER_INDEX]];
                out_pos = out_pos + 1;
                st->v[GZD_V_HEADER_INDEX] = st->v[GZD_V_HEADER_INDEX] + 1;
            }
            if (st->v[GZD_V_HEADER_INDEX] < 10) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            st->v[GZD_V_PHASE] = (st->name != NULL &&
                st->name[0] != 0) ? GZD_NAME : GZD_DATA;
            continue;
        }
        if (st->v[GZD_V_PHASE] == GZD_NAME) {
            /* FNAME は NUL 終端 (RFC 1952 §2.3.1) */
            while (out_pos < out_cap) {
                b = st->name[st->v[GZD_V_NAME_INDEX]];
                out[out_pos] = (unsigned char)b;
                out_pos = out_pos + 1;
                st->v[GZD_V_NAME_INDEX] = st->v[GZD_V_NAME_INDEX] + 1;
                if (b == 0) {
                    st->v[GZD_V_PHASE] = GZD_DATA;
                    break;
                }
            }
            if (st->v[GZD_V_PHASE] == GZD_NAME) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            continue;
        }
        if (st->v[GZD_V_PHASE] == GZD_DATA) {
            r = deflate_deflate(
                (struct deflate_deflate *)&st->deflate,
                in + in_pos, in_len - in_pos, finish,
                &seg_used, out + out_pos,
                out_cap - out_pos, &seg_produced);
            if (seg_used > 0) {
                st->v[GZD_V_CRC] = deflate_crc32(st->v[GZD_V_CRC],
                    in + in_pos, seg_used);
                st->total_in += seg_used;
                in_pos += seg_used;
            }
            out_pos += seg_produced;
            if (r == DEFLATE_STREAM_END) {
                st->v[GZD_V_PHASE] = GZD_TRAILER;
                st->v[GZD_V_TRAILER_INDEX] = 0;
                continue;
            }
            break;
        }
        if (st->v[GZD_V_PHASE] == GZD_TRAILER) {
            /* トレーラは CRC32 と ISIZE、下位
             * バイトから (RFC 1952 §2.3.1)。
             * ISIZE は元サイズの下位 32 ビット。 */
            while (st->v[GZD_V_TRAILER_INDEX] < 8 &&
                   out_pos < out_cap) {
                if (st->v[GZD_V_TRAILER_INDEX] < 4)
                    b = (st->v[GZD_V_CRC] >>
                        (8 * st->v[GZD_V_TRAILER_INDEX])) & 0xff;
                else
                    b = ((uint32_t)st->total_in >>
                        (8 * (st->v[GZD_V_TRAILER_INDEX] - 4))) &
                        0xff;
                out[out_pos] = (unsigned char)b;
                out_pos = out_pos + 1;
                st->v[GZD_V_TRAILER_INDEX] = st->v[GZD_V_TRAILER_INDEX] + 1;
            }
            if (st->v[GZD_V_TRAILER_INDEX] < 8) {
                r = DEFLATE_OUTPUT_FULL;
                break;
            }
            st->v[GZD_V_PHASE] = GZD_DONE;
            r = DEFLATE_STREAM_END;
            break;
        }
        r = DEFLATE_STREAM_END;
        break;
    }
    if (r < 0)
        st->v[GZD_V_ERROR] = r;
    *used = in_pos;
    *produced = out_pos;
    return r;
}
