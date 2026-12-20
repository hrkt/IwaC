/* tarcore.c -- tar 形式の読み書きの核
 *
 * 主成果物はこの核である。tar コマンドは核の
 * 利用者であり副産物。核は OS 層へ持ち込める
 * よう、FILE、malloc、errno、ファイルシステム、
 * グローバルな可変状態に依存せず、このファイル
 * 単体と tarcore.h だけで完結する。libc の
 * 他の関数も呼ばない (自前判断)。
 *
 * 参照仕様: POSIX pax ユーティリティ仕様の
 * ustar Interchange Format (512 バイト
 * ブロック、ヘッダ欄の位置と長さ、八進数値、
 * チェックサム、prefix による名前の分割、
 * 終端のゼロブロック2つ) と pax Interchange
 * Format (拡張ヘッダ 'x' / 'g'、キーワード
 * レコード)、<tar.h> の typeflag。GNU 形式の
 * 長い名前 ('L' / 'K') と base-256 数値は
 * 公開記述の範囲で読み側だけ受ける。
 * クリーンルームで自作し、既存 tar 実装の
 * ソースや内部構造の解説は参照していない。
 * 対応テスト: T0-01 から T0-24。
 */
#include <tarcore.h>

/* 大きな上限値。iwac の数値リテラルは
 * 32 ビットまでのため、シフトで組み立てる
 * (自前判断)。 */
#define LIM_U32 ((uint64_t)0xffffffff)
#define LIM_I64_MAX \
    (((int64_t)0x7fffffff << 32) | \
    (int64_t)0xffffffff)
#define LIM_SHIFT8_POS \
    (((int64_t)0x7fffff << 32) | \
    (int64_t)0xffffffff)
#define LIM_SHIFT8_NEG \
    (-((int64_t)0x800000 << 32))
#define LIM_OCTAL \
    (((int64_t)0xfffffff << 32) | \
    (int64_t)0xffffffff)
#define LIM_DECIMAL10 \
    (((uint64_t)0x19999999 << 32) | \
    (uint64_t)0x99999999)

/* 読み側の局面 (自前判断) */
#define RD_HEADER 0
#define RD_DATA 1
#define RD_PAD 2
#define RD_DONE 3
#define RD_ERROR 4

/* データの行き先 (自前判断)。通常メンバー以外
 * は核の中で消費して次のメンバーへ適用する。 */
#define DATA_NORMAL 0
#define DATA_PAX_NEXT 1
#define DATA_PAX_GLOBAL 2
#define DATA_GNU_NAME 3
#define DATA_GNU_LINK 4

/* pax レコードの局面とキーワード種別 */
#define PAX_LENGTH 0
#define PAX_KEYWORD 1
#define PAX_VALUE 2
#define PAX_KEY_UNKNOWN 0
#define PAX_KEY_PATH 1
#define PAX_KEY_LINKPATH 2
#define PAX_KEY_SIZE 3
#define PAX_KEY_MTIME 4
#define PAX_KEY_UID 5
#define PAX_KEY_GID 6

/* 上書き値の組。pax 'x' / GNU 長い名前は
 * 次のメンバー用、pax 'g' は全体用に持つ。
 * 名前・リンク名の実体は、次メンバー用は
 * 呼び出し側バッファ、全体用は状態の中に
 * 置く (全体用の名前は 511 文字まで保持し、
 * 超えた分は切り詰め印を付ける。自前判断)。 */
/* flags の印と num の添字。構造体メンバの
 * 合計上限 (iwac) に当たらないよう、印と
 * 数値はまとめて持つ (deflate.h の不透明化と
 * 同じ理由)。 */
#define OV_NAME 1
#define OV_LINK 2
#define OV_NAME_TRUNC 4
#define OV_LINK_TRUNC 8
#define OV_SIZE 16
#define OV_MTIME 32
#define OV_UID 64
#define OV_GID 128
#define OV_NUM_SIZE 0
#define OV_NUM_MTIME 1
#define OV_NUM_UID 2
#define OV_NUM_GID 3
#define OV_NUM_FLAGS 4
#define OV_NUM_NAME_LEN 5
#define OV_NUM_LINK_LEN 6

struct tar_overrides {
    uint64_t num[7];
};

/* 読み状態の実体。公開側は不透明な領域だけを
 * 持ち、ここで実体へ読み替える。局面・数値・
 * 位置は配列にまとめる (構造体メンバの合計
 * 上限に当たらないため)。添字の意味は下の
 * 定義どおり。 */
#define ST_PHASE 5
#define ST_ERROR 6
#define ST_ZERO_BLOCKS 7
#define ST_MEMBERS_SEEN 8
#define ST_DATA_KIND 9
#define ST_GNU_DONE 10
#define ST_PAX_PHASE 11
#define ST_PAX_LEN_DIGITS 12
#define ST_PAX_KW_OVERFLOW 13
#define ST_PAX_KEY_KIND 14
#define ST_PAX_VALUE_BAD 15
#define ST_PAX_SIGN 16
#define ST_PAX_SEEN_DOT 17
#define ST_PAX_FRAC_DIGITS 18
#define ST_PAX_NSEC 19
#define NUM_DATA_REMAINING 0
#define NUM_PAD_REMAINING 1
#define NUM_PAX_REC_REMAINING 2
#define NUM_PAX_LEN_VALUE 3
#define NUM_PAX_NUMBER 4
#define POS_BLOCK_LEN 21
#define POS_NAME_CAP 22
#define POS_LINK_CAP 23
#define POS_GNU 24
#define POS_PAX_KEYWORD_LEN 25
#define POS_PAX_VALUE 26

/* buf の区画と ov / ptr の添字 */
#define RD_BUF_BLOCK 0
#define RD_BUF_GLOBAL_NAME 512
#define RD_BUF_GLOBAL_LINK 1024
#define RD_BUF_PAX_KEYWORD 1536
#define RD_OV_NEXT 0
#define RD_OV_GLOBAL 1
#define RD_PTR_NAME 0
#define RD_PTR_LINK 1

struct tar_reader_impl {
    unsigned char *ptr[2];
    unsigned char buf[1600];
    struct tar_member member;
    struct tar_overrides ov[2];
    uint64_t num[27];
};

/* 書き側の局面 (自前判断) */
#define WR_IDLE 0
#define WR_HEADER 1
#define WR_DATA 2
#define WR_PAD 3
#define WR_FINISH 4
#define WR_DONE 5

/* 書き状態の実体。局面と数値は配列にまとめる
 * (読み側と同じ理由)。 */
#define WR_NUM_BLOCK_SIZE 0
#define WR_NUM_DATA_REMAINING 1
#define WR_NUM_PAD_REMAINING 2
#define WR_NUM_FINISH_REMAINING 3
#define WR_NUM_TOTAL_WRITTEN 4
#define WR_NUM_PHASE 5
#define WR_NUM_BLOCK_POS 6

struct tar_writer_impl {
    unsigned char block[TAR_BLOCK_SIZE];
    uint64_t num[7];
};

static void
tar_zero_bytes(unsigned char *p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        p[i] = 0;
}

static void
tar_copy_bytes(unsigned char *dst, unsigned char *src,
    size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
}

static size_t
tar_field_len(unsigned char *p, size_t cap)
{
    size_t i;
    for (i = 0; i < cap; i++) {
        if (p[i] == 0)
            return i;
    }
    return cap;
}

/* 名前を呼び出し側バッファへ写す。収まらな
 * ければ切り詰め、印を返す。本来の長さは
 * 呼び手が別に持つ。 */
static int
tar_copy_name(unsigned char *dst, size_t cap,
    unsigned char *src, size_t len)
{
    size_t n;
    if (cap == 0)
        return 1;
    n = len;
    if (n >= cap)
        n = cap - 1;
    tar_copy_bytes(dst, src, n);
    dst[n] = 0;
    return len >= cap;
}

/* バッファの len の位置 (収まらなければ
 * 末尾) に NUL を置く */
static void
tar_terminate_name(unsigned char *dst, size_t cap,
    size_t len)
{
    if (cap == 0)
        return;
    if (len < cap)
        dst[len] = 0;
    else
        dst[cap - 1] = 0;
}

static void
tar_clear_overrides(struct tar_overrides *ov)
{
    tar_zero_bytes((unsigned char *)ov, sizeof(*ov));
}

/* 数値欄を読む。POSIX ustar の数値はゼロ埋め
 * 八進で空白か NUL で終わる。欄に収まらない
 * 値を書く実装があるため、読み側では
 * base-256 (先頭バイトの最上位ビットを立てた
 * 二進、負数は二の補数) も受ける (公開記述)。
 * 空欄は0として受ける (自前判断。devmajor 等
 * の空欄があるため)。成功で0。 */
static int
tar_parse_number(unsigned char *p, size_t width,
    int64_t *out)
{
    size_t i;
    int64_t v;
    int seen;

    if (width > 0 && (p[0] & 0x80) != 0) {
        /* base-256。先頭バイトは符号拡張の
         * 始まりとして読む (0x80 は正の0、
         * 0xff は負の -1 から始まる)。 */
        if ((p[0] & 0x40) != 0)
            v = (int64_t)p[0] - 256;
        else
            v = (int64_t)(p[0] & 0x7f);
        for (i = 1; i < width; i++) {
            if (v > LIM_SHIFT8_POS ||
                v < LIM_SHIFT8_NEG)
                return -1;
            v = (v << 8) | (int64_t)p[i];
        }
        *out = v;
        return 0;
    }
    v = 0;
    seen = 0;
    i = 0;
    while (i < width && p[i] == ' ')
        i++;
    while (i < width && p[i] >= '0' && p[i] <= '7') {
        if (v > LIM_OCTAL)
            return -1;
        v = v * 8 + (int64_t)(p[i] - '0');
        seen = 1;
        i++;
    }
    while (i < width && (p[i] == ' ' || p[i] == 0))
        i++;
    if (i != width)
        return -1;
    if (!seen)
        v = 0;
    *out = v;
    return 0;
}

/* 符号なし欄を読む。負数と上限超えは形式の
 * 壊れとして扱う。 */
static int
tar_parse_unsigned(unsigned char *p, size_t width,
    uint64_t limit, uint64_t *out)
{
    int64_t v;
    if (tar_parse_number(p, width, &v) != 0)
        return -1;
    if (v < 0 || (uint64_t)v > limit)
        return -1;
    *out = (uint64_t)v;
    return 0;
}

static int
tar_keyword_is(struct tar_reader_impl *st, char *word)
{
    size_t i;
    size_t n;
    unsigned char *kw;
    kw = st->buf + RD_BUF_PAX_KEYWORD;
    if (st->num[ST_PAX_KW_OVERFLOW])
        return 0;
    n = 0;
    while (word[n] != 0)
        n++;
    if (st->num[POS_PAX_KEYWORD_LEN] != n)
        return 0;
    for (i = 0; i < n; i++) {
        if (kw[i] !=
            (unsigned char)word[i])
            return 0;
    }
    return 1;
}

/* pax のキーワード種別を決める。適用する
 * ものは path / linkpath / size / mtime /
 * uid / gid で、それ以外 (uname、gname、
 * comment、atime、ctime、charset、独自
 * 拡張等) は読み飛ばす (自前判断)。 */
static int
tar_pax_key_kind(struct tar_reader_impl *st)
{
    if (tar_keyword_is(st, "path"))
        return PAX_KEY_PATH;
    if (tar_keyword_is(st, "linkpath"))
        return PAX_KEY_LINKPATH;
    if (tar_keyword_is(st, "size"))
        return PAX_KEY_SIZE;
    if (tar_keyword_is(st, "mtime"))
        return PAX_KEY_MTIME;
    if (tar_keyword_is(st, "uid"))
        return PAX_KEY_UID;
    if (tar_keyword_is(st, "gid"))
        return PAX_KEY_GID;
    return PAX_KEY_UNKNOWN;
}

/* pax の値の置き場 (次のメンバー用か全体用か) */
static struct tar_overrides *
tar_pax_target(struct tar_reader_impl *st)
{
    if (st->num[ST_DATA_KIND] == DATA_PAX_GLOBAL)
        return &st->ov[RD_OV_GLOBAL];
    return &st->ov[RD_OV_NEXT];
}

/* pax の値の開始。同じキーワードが繰り返され
 * たら最後の値が勝つ形にし、置き場を戻す。 */
static void
tar_pax_value_begin(struct tar_reader_impl *st)
{
    struct tar_overrides *ov;
    ov = tar_pax_target(st);
    st->num[POS_PAX_VALUE] = 0;
    st->num[ST_PAX_VALUE_BAD] = 0;
    st->num[ST_PAX_SIGN] = 1;
    st->num[ST_PAX_SEEN_DOT] = 0;
    st->num[ST_PAX_FRAC_DIGITS] = 0;
    st->num[NUM_PAX_NUMBER] = 0;
    st->num[ST_PAX_NSEC] = 0;
    if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_PATH) {
        ov->num[OV_NUM_FLAGS] |= OV_NAME;
        ov->num[OV_NUM_NAME_LEN] = 0;
        ov->num[OV_NUM_FLAGS] &= ~OV_NAME_TRUNC;
    } else if (st->num[ST_PAX_KEY_KIND] ==
        PAX_KEY_LINKPATH) {
        ov->num[OV_NUM_FLAGS] |= OV_LINK;
        ov->num[OV_NUM_LINK_LEN] = 0;
        ov->num[OV_NUM_FLAGS] &= ~OV_LINK_TRUNC;
    }
}

/* pax の値の1バイトを置き場へ入れる。名前は
 * 収まる分だけ写し、本来の長さは数える。
 * 数値は十進で読み、壊れた値は印を付けて
 * レコードの終わりで形式エラーにする。 */
static void
tar_pax_value_byte(struct tar_reader_impl *st,
    unsigned char c)
{
    struct tar_overrides *ov;
    unsigned char *dst;
    size_t cap;

    ov = tar_pax_target(st);
    if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_PATH ||
        st->num[ST_PAX_KEY_KIND] == PAX_KEY_LINKPATH) {
        if (st->num[ST_DATA_KIND] == DATA_PAX_GLOBAL) {
            dst = st->num[ST_PAX_KEY_KIND] == PAX_KEY_PATH ?
                (st->buf + RD_BUF_GLOBAL_NAME) : (st->buf + RD_BUF_GLOBAL_LINK);
            cap = 512;
        } else if (st->num[ST_PAX_KEY_KIND] ==
            PAX_KEY_PATH) {
            dst = st->ptr[RD_PTR_NAME];
            cap = st->num[POS_NAME_CAP];
        } else {
            dst = st->ptr[RD_PTR_LINK];
            cap = st->num[POS_LINK_CAP];
        }
        if (cap > 0 &&
            st->num[POS_PAX_VALUE] < cap - 1)
            dst[st->num[POS_PAX_VALUE]] = c;
        st->num[POS_PAX_VALUE]++;
        if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_PATH) {
            ov->num[OV_NUM_NAME_LEN] = st->num[POS_PAX_VALUE];
            if (cap == 0 ||
                st->num[POS_PAX_VALUE] >= cap)
                ov->num[OV_NUM_FLAGS] |= OV_NAME_TRUNC;
        } else {
            ov->num[OV_NUM_LINK_LEN] = st->num[POS_PAX_VALUE];
            if (cap == 0 ||
                st->num[POS_PAX_VALUE] >= cap)
                ov->num[OV_NUM_FLAGS] |= OV_LINK_TRUNC;
        }
        return;
    }

    if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_UNKNOWN)
        return;
    /* ここから数値。mtime だけ符号と小数部を
     * 受ける (pax 仕様の十進表記)。 */
    if (st->num[POS_PAX_VALUE] == 0 && c == '-' &&
        st->num[ST_PAX_KEY_KIND] == PAX_KEY_MTIME) {
        st->num[ST_PAX_SIGN] = -1;
        st->num[POS_PAX_VALUE]++;
        return;
    }
    if (c == '.' &&
        st->num[ST_PAX_KEY_KIND] == PAX_KEY_MTIME &&
        !st->num[ST_PAX_SEEN_DOT]) {
        st->num[ST_PAX_SEEN_DOT] = 1;
        st->num[POS_PAX_VALUE]++;
        return;
    }
    if (c < '0' || c > '9') {
        st->num[ST_PAX_VALUE_BAD] = 1;
        st->num[POS_PAX_VALUE]++;
        return;
    }
    if (st->num[ST_PAX_SEEN_DOT]) {
        if (st->num[ST_PAX_FRAC_DIGITS] < 9) {
            st->num[ST_PAX_NSEC] = st->num[ST_PAX_NSEC] * 10 +
                (uint32_t)(c - '0');
            st->num[ST_PAX_FRAC_DIGITS]++;
        }
    } else {
        if (st->num[NUM_PAX_NUMBER] >
            LIM_DECIMAL10) {
            st->num[ST_PAX_VALUE_BAD] = 1;
        } else {
            st->num[NUM_PAX_NUMBER] = st->num[NUM_PAX_NUMBER] * 10 +
                (uint64_t)(c - '0');
        }
    }
    st->num[POS_PAX_VALUE]++;
}

/* pax レコードの終わり。数値の確定と、
 * 名前バッファの NUL 終端を行う。 */
static int
tar_pax_value_end(struct tar_reader_impl *st)
{
    struct tar_overrides *ov;

    ov = tar_pax_target(st);
    if (st->num[ST_PAX_VALUE_BAD])
        return TAR_FORMAT_ERROR;
    if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_PATH) {
        if (st->num[ST_DATA_KIND] == DATA_PAX_GLOBAL) {
            tar_terminate_name(
                st->buf + RD_BUF_GLOBAL_NAME,
                512, ov->num[OV_NUM_NAME_LEN]);
        } else {
            tar_terminate_name(st->ptr[RD_PTR_NAME],
                st->num[POS_NAME_CAP], ov->num[OV_NUM_NAME_LEN]);
        }
    } else if (st->num[ST_PAX_KEY_KIND] ==
        PAX_KEY_LINKPATH) {
        if (st->num[ST_DATA_KIND] == DATA_PAX_GLOBAL) {
            tar_terminate_name(
                st->buf + RD_BUF_GLOBAL_LINK,
                512, ov->num[OV_NUM_LINK_LEN]);
        } else {
            tar_terminate_name(st->ptr[RD_PTR_LINK],
                st->num[POS_LINK_CAP], ov->num[OV_NUM_LINK_LEN]);
        }
    } else if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_SIZE) {
        ov->num[OV_NUM_FLAGS] |= OV_SIZE;
        ov->num[OV_NUM_SIZE] = st->num[NUM_PAX_NUMBER];
    } else if (st->num[ST_PAX_KEY_KIND] ==
        PAX_KEY_MTIME) {
        if (st->num[NUM_PAX_NUMBER] >
            LIM_I64_MAX)
            return TAR_FORMAT_ERROR;
        ov->num[OV_NUM_FLAGS] |= OV_MTIME;
        ov->num[OV_NUM_MTIME] = (int64_t)st->num[NUM_PAX_NUMBER] *
            (int64_t)st->num[ST_PAX_SIGN];
        /* 小数部は読んで捨てる (秒まで保持) */
    } else if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_UID) {
        if (st->num[NUM_PAX_NUMBER] > LIM_U32)
            return TAR_FORMAT_ERROR;
        ov->num[OV_NUM_FLAGS] |= OV_UID;
        ov->num[OV_NUM_UID] = (uint32_t)st->num[NUM_PAX_NUMBER];
    } else if (st->num[ST_PAX_KEY_KIND] == PAX_KEY_GID) {
        if (st->num[NUM_PAX_NUMBER] > LIM_U32)
            return TAR_FORMAT_ERROR;
        ov->num[OV_NUM_FLAGS] |= OV_GID;
        ov->num[OV_NUM_GID] = (uint32_t)st->num[NUM_PAX_NUMBER];
    }
    return TAR_OK;
}

/* pax 拡張ヘッダのデータ1バイトを読む。
 * レコードは「長さ キーワード=値\n」で、
 * 長さはレコード自体の長さを含む十進である
 * (pax Interchange Format)。レコードが
 * 入力の刻みを跨いでも読めるよう、状態機械
 * で1バイトずつ進める (自前判断)。 */
static int
tar_pax_byte(struct tar_reader_impl *st, unsigned char c)
{
    if (st->num[ST_PAX_PHASE] == PAX_LENGTH) {
        if (c >= '0' && c <= '9') {
            if (st->num[NUM_PAX_LEN_VALUE] >
                LIM_DECIMAL10)
                return TAR_FORMAT_ERROR;
            st->num[NUM_PAX_LEN_VALUE] =
                st->num[NUM_PAX_LEN_VALUE] * 10 +
                (uint64_t)(c - '0');
            st->num[ST_PAX_LEN_DIGITS]++;
            return TAR_OK;
        }
        if (c != ' ' || st->num[ST_PAX_LEN_DIGITS] == 0)
            return TAR_FORMAT_ERROR;
        /* 長さは、数字と空白と末尾の改行を
         * 含めて最低でも数字+4
         * (空白、キーワード1文字、=、改行) */
        if (st->num[NUM_PAX_LEN_VALUE] <
            (uint64_t)st->num[ST_PAX_LEN_DIGITS] + 4)
            return TAR_FORMAT_ERROR;
        st->num[NUM_PAX_REC_REMAINING] = st->num[NUM_PAX_LEN_VALUE] -
            (uint64_t)st->num[ST_PAX_LEN_DIGITS] - 1;
        st->num[POS_PAX_KEYWORD_LEN] = 0;
        st->num[ST_PAX_KW_OVERFLOW] = 0;
        st->num[ST_PAX_PHASE] = PAX_KEYWORD;
        return TAR_OK;
    }
    if (st->num[NUM_PAX_REC_REMAINING] == 0)
        return TAR_FORMAT_ERROR;
    st->num[NUM_PAX_REC_REMAINING]--;
    if (st->num[NUM_PAX_REC_REMAINING] == 0) {
        /* レコードの最後は改行 (pax 仕様) */
        if (c != '\n')
            return TAR_FORMAT_ERROR;
        if (st->num[ST_PAX_PHASE] != PAX_VALUE)
            return TAR_FORMAT_ERROR;
        st->num[ST_PAX_PHASE] = PAX_LENGTH;
        st->num[NUM_PAX_LEN_VALUE] = 0;
        st->num[ST_PAX_LEN_DIGITS] = 0;
        return tar_pax_value_end(st);
    }
    if (st->num[ST_PAX_PHASE] == PAX_KEYWORD) {
        if (c == '=') {
            if (st->num[POS_PAX_KEYWORD_LEN] == 0 &&
                !st->num[ST_PAX_KW_OVERFLOW])
                return TAR_FORMAT_ERROR;
            st->num[ST_PAX_KEY_KIND] = tar_pax_key_kind(st);
            st->num[ST_PAX_PHASE] = PAX_VALUE;
            tar_pax_value_begin(st);
            return TAR_OK;
        }
        if (st->num[POS_PAX_KEYWORD_LEN] < 63) {
            unsigned char *kw;
            kw = st->buf + RD_BUF_PAX_KEYWORD;
            kw[st->num[POS_PAX_KEYWORD_LEN]] = c;
            st->num[POS_PAX_KEYWORD_LEN]++;
        } else {
            st->num[ST_PAX_KW_OVERFLOW] = 1;
        }
        return TAR_OK;
    }
    tar_pax_value_byte(st, c);
    return TAR_OK;
}

/* GNU 長い名前・リンク名のデータ1バイト。
 * 名前は NUL で終わり、size はその分を含む
 * (GNU 形式の公開記述)。NUL の後ろは捨てる。 */
static void
tar_gnu_byte(struct tar_reader_impl *st, unsigned char c)
{
    unsigned char *dst;
    size_t cap;

    if (st->num[ST_GNU_DONE])
        return;
    if (c == 0) {
        st->num[ST_GNU_DONE] = 1;
        return;
    }
    if (st->num[ST_DATA_KIND] == DATA_GNU_NAME) {
        dst = st->ptr[RD_PTR_NAME];
        cap = st->num[POS_NAME_CAP];
    } else {
        dst = st->ptr[RD_PTR_LINK];
        cap = st->num[POS_LINK_CAP];
    }
    if (cap > 0 && st->num[POS_GNU] < cap - 1)
        dst[st->num[POS_GNU]] = c;
    st->num[POS_GNU]++;
}

/* GNU 長い名前のデータの終わりで確定する */
static void
tar_gnu_end(struct tar_reader_impl *st)
{
    if (st->num[ST_DATA_KIND] == DATA_GNU_NAME) {
        st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] |= OV_NAME;
        st->ov[RD_OV_NEXT].num[OV_NUM_NAME_LEN] = st->num[POS_GNU];
        if (st->num[POS_NAME_CAP] == 0 ||
            st->num[POS_GNU] >= st->num[POS_NAME_CAP])
            st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] |= OV_NAME_TRUNC;
        tar_terminate_name(st->ptr[RD_PTR_NAME],
            st->num[POS_NAME_CAP], st->num[POS_GNU]);
    } else {
        st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] |= OV_LINK;
        st->ov[RD_OV_NEXT].num[OV_NUM_LINK_LEN] = st->num[POS_GNU];
        if (st->num[POS_LINK_CAP] == 0 ||
            st->num[POS_GNU] >= st->num[POS_LINK_CAP])
            st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] |= OV_LINK_TRUNC;
        tar_terminate_name(st->ptr[RD_PTR_LINK],
            st->num[POS_LINK_CAP], st->num[POS_GNU]);
    }
}

static int
tar_is_zero_block(unsigned char *p)
{
    size_t i;
    for (i = 0; i < TAR_BLOCK_SIZE; i++) {
        if (p[i] != 0)
            return 0;
    }
    return 1;
}

/* チェックサムを確かめる。計算時は chksum 欄
 * を空白とみなし、各バイトを符号なしで加える
 * のが POSIX の規定。古い実装の符号付き和も
 * 受け入れる (自前判断。相互運用のため)。 */
static int
tar_check_checksum(unsigned char *block)
{
    int64_t stored;
    int64_t unsigned_sum;
    int64_t signed_sum;
    size_t i;

    if (tar_parse_number(block + 148, 8, &stored) != 0)
        return TAR_FORMAT_ERROR;
    unsigned_sum = 0;
    signed_sum = 0;
    for (i = 0; i < TAR_BLOCK_SIZE; i++) {
        unsigned char c;
        c = block[i];
        if (i >= 148 && i < 156)
            c = ' ';
        unsigned_sum += (int64_t)c;
        if (c >= 128)
            signed_sum += (int64_t)c - 256;
        else
            signed_sum += (int64_t)c;
    }
    if (stored == unsigned_sum ||
        stored == signed_sum)
        return TAR_OK;
    return TAR_CHECKSUM_ERROR;
}

static int
tar_magic_kind(unsigned char *block)
{
    /* 1 = ustar、2 = GNU 形式、0 = magic 無し
     * (旧形式)、-1 = 知らない magic */
    if (block[257] == 'u' && block[258] == 's' &&
        block[259] == 't' && block[260] == 'a' &&
        block[261] == 'r') {
        if (block[262] == 0)
            return 1;
        if (block[262] == ' ')
            return 2;
        return -1;
    }
    if (block[257] == 0 && block[258] == 0 &&
        block[259] == 0 && block[260] == 0 &&
        block[261] == 0 && block[262] == 0)
        return 0;
    return -1;
}

/* ヘッダブロック1つを解析する。戻り値は
 * TAR_HEADER (通常メンバー)、TAR_NEED_INPUT
 * (pax / GNU の付加情報で、データ消費後に
 * 次のヘッダへ進む)、またはエラー。
 * 欄の位置と長さは ustar Interchange
 * Format の表どおり。 */
static int
tar_parse_header(struct tar_reader_impl *st)
{
    unsigned char *b;
    uint64_t v;
    int64_t mtime;
    int kind;
    int typeflag;
    size_t name_len;
    size_t prefix_len;
    size_t link_len;

    b = (st->buf + RD_BUF_BLOCK);
    kind = tar_check_checksum(b);
    if (kind != TAR_OK)
        return kind;
    kind = tar_magic_kind(b);
    if (kind < 0)
        return TAR_FORMAT_ERROR;
    tar_zero_bytes((unsigned char *)&st->member,
        sizeof(st->member));
    if (tar_parse_unsigned(b + 100, 8, LIM_U32,
        &v) != 0)
        return TAR_FORMAT_ERROR;
    st->member.num[TAR_MEMBER_MODE] = (uint32_t)v;
    if (tar_parse_unsigned(b + 108, 8, LIM_U32,
        &v) != 0)
        return TAR_FORMAT_ERROR;
    st->member.num[TAR_MEMBER_UID] = (uint32_t)v;
    if (tar_parse_unsigned(b + 116, 8, LIM_U32,
        &v) != 0)
        return TAR_FORMAT_ERROR;
    st->member.num[TAR_MEMBER_GID] = (uint32_t)v;
    if (tar_parse_unsigned(b + 124, 12,
        LIM_I64_MAX, &v) != 0)
        return TAR_FORMAT_ERROR;
    st->member.num64[TAR_MEMBER_SIZE] = v;
    if (tar_parse_number(b + 136, 12, &mtime) != 0)
        return TAR_FORMAT_ERROR;
    st->member.num64[TAR_MEMBER_MTIME] = mtime;
    if (tar_parse_unsigned(b + 329, 8, LIM_U32,
        &v) != 0)
        return TAR_FORMAT_ERROR;
    if (tar_parse_unsigned(b + 337, 8, LIM_U32,
        &v) != 0)
        return TAR_FORMAT_ERROR;
    /* devmajor / devminor と uname / gname は
     * 保持しない (段0の割り切り) */
    typeflag = b[156];
    if (typeflag == 0)
        typeflag = TAR_TYPE_REGULAR;
    st->member.num[TAR_MEMBER_TYPEFLAG] = typeflag;

    st->num[NUM_DATA_REMAINING] = st->member.num64[TAR_MEMBER_SIZE];
    st->num[NUM_PAD_REMAINING] =
        (TAR_BLOCK_SIZE -
        (st->member.num64[TAR_MEMBER_SIZE] % TAR_BLOCK_SIZE)) %
        TAR_BLOCK_SIZE;
    st->num[ST_PHASE] = RD_DATA;

    /* 付加情報のヘッダは核の中で消費する */
    if (typeflag == TAR_TYPE_PAX_EXTENDED ||
        typeflag == TAR_TYPE_PAX_GLOBAL) {
        st->num[ST_DATA_KIND] = typeflag ==
            TAR_TYPE_PAX_GLOBAL ?
            DATA_PAX_GLOBAL : DATA_PAX_NEXT;
        st->num[ST_PAX_PHASE] = PAX_LENGTH;
        st->num[NUM_PAX_LEN_VALUE] = 0;
        st->num[ST_PAX_LEN_DIGITS] = 0;
        st->num[NUM_PAX_REC_REMAINING] = 0;
        return TAR_NEED_INPUT;
    }
    if (typeflag == TAR_TYPE_GNU_LONGNAME ||
        typeflag == TAR_TYPE_GNU_LONGLINK) {
        st->num[ST_DATA_KIND] = typeflag ==
            TAR_TYPE_GNU_LONGNAME ?
            DATA_GNU_NAME : DATA_GNU_LINK;
        st->num[POS_GNU] = 0;
        st->num[ST_GNU_DONE] = 0;
        return TAR_NEED_INPUT;
    }
    st->num[ST_DATA_KIND] = DATA_NORMAL;
    if (typeflag != TAR_TYPE_REGULAR &&
        typeflag != TAR_TYPE_HARDLINK &&
        typeflag != TAR_TYPE_SYMLINK &&
        typeflag != TAR_TYPE_CHARDEV &&
        typeflag != TAR_TYPE_BLOCKDEV &&
        typeflag != TAR_TYPE_DIRECTORY &&
        typeflag != TAR_TYPE_FIFO &&
        typeflag != TAR_TYPE_RESERVED)
        st->member.num[TAR_MEMBER_FLAGS] |= TAR_MEMBER_UNKNOWN_TYPE;

    /* 名前: pax / GNU の上書きがあればそれを、
     * 無ければ全体用、無ければ prefix + name
     * (prefix が空でなければ '/' でつなぐ。
     * ustar Interchange Format)。 */
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_NAME)) {
        st->member.num64[TAR_MEMBER_NAME_LEN] = st->ov[RD_OV_NEXT].num[OV_NUM_NAME_LEN];
        if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_NAME_TRUNC))
            st->member.num[TAR_MEMBER_FLAGS] |=
                TAR_MEMBER_NAME_TRUNCATED;
    } else if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_NAME)) {
        st->member.num64[TAR_MEMBER_NAME_LEN] = st->ov[RD_OV_GLOBAL].num[OV_NUM_NAME_LEN];
        if (tar_copy_name(st->ptr[RD_PTR_NAME], st->num[POS_NAME_CAP],
            (st->buf + RD_BUF_GLOBAL_NAME),
            st->ov[RD_OV_GLOBAL].num[OV_NUM_NAME_LEN] < 511 ?
            st->ov[RD_OV_GLOBAL].num[OV_NUM_NAME_LEN] : 511) ||
            (st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_NAME_TRUNC))
            st->member.num[TAR_MEMBER_FLAGS] |=
                TAR_MEMBER_NAME_TRUNCATED;
    } else {
        name_len = tar_field_len(b, 100);
        prefix_len = 0;
        if (kind != 0)
            prefix_len = tar_field_len(b + 345, 155);
        if (prefix_len > 0) {
            st->member.num64[TAR_MEMBER_NAME_LEN] =
                prefix_len + 1 + name_len;
            {
                unsigned char *dst;
                size_t pos;
                size_t i;
                dst = st->ptr[RD_PTR_NAME];
                pos = 0;
                for (i = 0; i < prefix_len; i++) {
                    if (pos + 1 < st->num[POS_NAME_CAP])
                        dst[pos] = b[345 + i];
                    pos++;
                }
                if (pos + 1 < st->num[POS_NAME_CAP])
                    dst[pos] = '/';
                pos++;
                for (i = 0; i < name_len; i++) {
                    if (pos + 1 < st->num[POS_NAME_CAP])
                        dst[pos] = b[i];
                    pos++;
                }
                tar_terminate_name(dst, st->num[POS_NAME_CAP],
                    pos);
            }
            if (st->member.num64[TAR_MEMBER_NAME_LEN] >= st->num[POS_NAME_CAP])
                st->member.num[TAR_MEMBER_FLAGS] |=
                    TAR_MEMBER_NAME_TRUNCATED;
        } else {
            st->member.num64[TAR_MEMBER_NAME_LEN] = name_len;
            if (tar_copy_name(st->ptr[RD_PTR_NAME], st->num[POS_NAME_CAP],
                b, name_len))
                st->member.num[TAR_MEMBER_FLAGS] |=
                    TAR_MEMBER_NAME_TRUNCATED;
        }
    }

    /* リンク名: 上書きの優先順位は名前と同じ。
     * linkname 欄は prefix を使えない。 */
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_LINK)) {
        st->member.num64[TAR_MEMBER_LINK_LEN] = st->ov[RD_OV_NEXT].num[OV_NUM_LINK_LEN];
        if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_LINK_TRUNC))
            st->member.num[TAR_MEMBER_FLAGS] |=
                TAR_MEMBER_LINK_TRUNCATED;
    } else if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_LINK)) {
        st->member.num64[TAR_MEMBER_LINK_LEN] = st->ov[RD_OV_GLOBAL].num[OV_NUM_LINK_LEN];
        if (tar_copy_name(st->ptr[RD_PTR_LINK], st->num[POS_LINK_CAP],
            (st->buf + RD_BUF_GLOBAL_LINK),
            st->ov[RD_OV_GLOBAL].num[OV_NUM_LINK_LEN] < 511 ?
            st->ov[RD_OV_GLOBAL].num[OV_NUM_LINK_LEN] : 511) ||
            (st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_LINK_TRUNC))
            st->member.num[TAR_MEMBER_FLAGS] |=
                TAR_MEMBER_LINK_TRUNCATED;
    } else {
        link_len = tar_field_len(b + 157, 100);
        st->member.num64[TAR_MEMBER_LINK_LEN] = link_len;
        if (tar_copy_name(st->ptr[RD_PTR_LINK], st->num[POS_LINK_CAP],
            b + 157, link_len))
            st->member.num[TAR_MEMBER_FLAGS] |=
                TAR_MEMBER_LINK_TRUNCATED;
    }

    /* 数値と所有者名の上書き。全体用を先に、
     * 次メンバー用を後に適用する。size の
     * 上書きはデータの読み取り量にも効く
     * (pax 仕様。ヘッダの size 欄はダミーの
     * ことがある)。 */
    if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_SIZE))
        st->member.num64[TAR_MEMBER_SIZE] = st->ov[RD_OV_GLOBAL].num[OV_NUM_SIZE];
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_SIZE))
        st->member.num64[TAR_MEMBER_SIZE] = st->ov[RD_OV_NEXT].num[OV_NUM_SIZE];
    st->num[NUM_DATA_REMAINING] = st->member.num64[TAR_MEMBER_SIZE];
    st->num[NUM_PAD_REMAINING] =
        (TAR_BLOCK_SIZE -
        (st->member.num64[TAR_MEMBER_SIZE] % TAR_BLOCK_SIZE)) %
        TAR_BLOCK_SIZE;
    if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_MTIME)) {
        st->member.num64[TAR_MEMBER_MTIME] = st->ov[RD_OV_GLOBAL].num[OV_NUM_MTIME];
    }
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_MTIME)) {
        st->member.num64[TAR_MEMBER_MTIME] = st->ov[RD_OV_NEXT].num[OV_NUM_MTIME];
    }
    if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_UID))
        st->member.num[TAR_MEMBER_UID] = st->ov[RD_OV_GLOBAL].num[OV_NUM_UID];
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_UID))
        st->member.num[TAR_MEMBER_UID] = st->ov[RD_OV_NEXT].num[OV_NUM_UID];
    if ((st->ov[RD_OV_GLOBAL].num[OV_NUM_FLAGS] & OV_GID))
        st->member.num[TAR_MEMBER_GID] = st->ov[RD_OV_GLOBAL].num[OV_NUM_GID];
    if ((st->ov[RD_OV_NEXT].num[OV_NUM_FLAGS] & OV_GID))
        st->member.num[TAR_MEMBER_GID] = st->ov[RD_OV_NEXT].num[OV_NUM_GID];

    tar_clear_overrides(&st->ov[RD_OV_NEXT]);
    st->num[ST_MEMBERS_SEEN] = 1;
    return TAR_HEADER;
}

int
tar_read_init(tar_reader *st,
    unsigned char *name_buf, size_t name_cap,
    unsigned char *link_buf, size_t link_cap)
{
    struct tar_reader_impl *impl;

    if (st == NULL || name_buf == NULL ||
        link_buf == NULL || name_cap == 0 ||
        link_cap == 0 || name_cap > 1073741824 ||
        link_cap > 1073741824)
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_reader_impl *)st;
    tar_zero_bytes((unsigned char *)impl, sizeof(*impl));
    impl->ptr[RD_PTR_NAME] = name_buf;
    impl->num[POS_NAME_CAP] = name_cap;
    impl->ptr[RD_PTR_LINK] = link_buf;
    impl->num[POS_LINK_CAP] = link_cap;
    impl->num[ST_PHASE] = RD_HEADER;
    name_buf[0] = 0;
    link_buf[0] = 0;
    return TAR_OK;
}

int
tar_read(tar_reader *st,
    unsigned char *in, size_t in_len, int finish,
    unsigned char *out, size_t out_cap,
    struct tar_read_job *job)
{
    struct tar_reader_impl *impl;
    size_t pos;
    size_t n;
    int r;

    if (st == NULL || job == NULL ||
        (in == NULL && in_len > 0) ||
        (out == NULL && out_cap > 0))
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_reader_impl *)st;
    job->io[TAR_JOB_USED] = 0;
    job->io[TAR_JOB_PRODUCED] = 0;
    if (impl->num[ST_PHASE] == RD_ERROR)
        return impl->num[ST_ERROR];
    if (impl->num[ST_PHASE] == RD_DONE)
        return TAR_STREAM_END;
    pos = 0;
    while (1) {
        if (impl->num[ST_PHASE] == RD_HEADER) {
            n = TAR_BLOCK_SIZE - impl->num[POS_BLOCK_LEN];
            if (n > in_len - pos)
                n = in_len - pos;
            tar_copy_bytes((impl->buf + RD_BUF_BLOCK) + impl->num[POS_BLOCK_LEN],
                in + pos, n);
            impl->num[POS_BLOCK_LEN] += n;
            pos += n;
            if (impl->num[POS_BLOCK_LEN] < TAR_BLOCK_SIZE) {
                job->io[TAR_JOB_USED] = pos;
                if (finish) {
                    /* ゼロブロック1つで終わる
                     * アーカイブも受ける
                     * (自前判断) */
                    if (impl->num[POS_BLOCK_LEN] == 0 &&
                        impl->num[ST_ZERO_BLOCKS] == 1) {
                        impl->num[ST_PHASE] = RD_DONE;
                        return TAR_STREAM_END;
                    }
                    impl->num[ST_PHASE] = RD_ERROR;
                    impl->num[ST_ERROR] = TAR_TRUNCATED;
                    return TAR_TRUNCATED;
                }
                return TAR_NEED_INPUT;
            }
            impl->num[POS_BLOCK_LEN] = 0;
            if (tar_is_zero_block((impl->buf + RD_BUF_BLOCK))) {
                impl->num[ST_ZERO_BLOCKS]++;
                if (impl->num[ST_ZERO_BLOCKS] >= 2) {
                    impl->num[ST_PHASE] = RD_DONE;
                    job->io[TAR_JOB_USED] = pos;
                    return TAR_STREAM_END;
                }
                continue;
            }
            if (impl->num[ST_ZERO_BLOCKS] > 0) {
                impl->num[ST_PHASE] = RD_ERROR;
                impl->num[ST_ERROR] = TAR_FORMAT_ERROR;
                job->io[TAR_JOB_USED] = pos;
                return TAR_FORMAT_ERROR;
            }
            r = tar_parse_header(impl);
            if (r == TAR_HEADER) {
                tar_copy_bytes(
                    (unsigned char *)&job->member,
                    (unsigned char *)&impl->member,
                    sizeof(job->member));
                job->io[TAR_JOB_USED] = pos;
                return TAR_HEADER;
            }
            if (r != TAR_NEED_INPUT) {
                impl->num[ST_PHASE] = RD_ERROR;
                impl->num[ST_ERROR] = r;
                job->io[TAR_JOB_USED] = pos;
                return r;
            }
            /* pax / GNU の付加情報。データ消費へ */
            continue;
        }

        if (impl->num[ST_PHASE] == RD_DATA) {
            if (impl->num[NUM_DATA_REMAINING] == 0) {
                if (impl->num[ST_DATA_KIND] ==
                    DATA_GNU_NAME ||
                    impl->num[ST_DATA_KIND] ==
                    DATA_GNU_LINK)
                    tar_gnu_end(impl);
                if ((impl->num[ST_DATA_KIND] ==
                    DATA_PAX_NEXT ||
                    impl->num[ST_DATA_KIND] ==
                    DATA_PAX_GLOBAL) &&
                    (impl->num[ST_PAX_PHASE] != PAX_LENGTH ||
                    impl->num[ST_PAX_LEN_DIGITS] != 0)) {
                    impl->num[ST_PHASE] = RD_ERROR;
                    impl->num[ST_ERROR] = TAR_FORMAT_ERROR;
                    job->io[TAR_JOB_USED] = pos;
                    return TAR_FORMAT_ERROR;
                }
                impl->num[ST_PHASE] = RD_PAD;
                continue;
            }
            if (pos >= in_len) {
                job->io[TAR_JOB_USED] = pos;
                if (finish) {
                    impl->num[ST_PHASE] = RD_ERROR;
                    impl->num[ST_ERROR] = TAR_TRUNCATED;
                    return TAR_TRUNCATED;
                }
                return TAR_NEED_INPUT;
            }
            n = in_len - pos;
            if ((uint64_t)n > impl->num[NUM_DATA_REMAINING])
                n = (size_t)impl->num[NUM_DATA_REMAINING];
            if (impl->num[ST_DATA_KIND] == DATA_NORMAL) {
                if (out_cap == 0) {
                    /* 読み飛ばし */
                    pos += n;
                    impl->num[NUM_DATA_REMAINING] -= n;
                    continue;
                }
                if (n > out_cap)
                    n = out_cap;
                tar_copy_bytes(out, in + pos, n);
                pos += n;
                impl->num[NUM_DATA_REMAINING] -= n;
                job->io[TAR_JOB_USED] = pos;
                job->io[TAR_JOB_PRODUCED] = n;
                return TAR_DATA;
            }
            /* 付加情報は1バイトずつ核で消費する */
            {
                size_t i;
                for (i = 0; i < n; i++) {
                    if (impl->num[ST_DATA_KIND] ==
                        DATA_GNU_NAME ||
                        impl->num[ST_DATA_KIND] ==
                        DATA_GNU_LINK) {
                        tar_gnu_byte(impl, in[pos + i]);
                    } else {
                        r = tar_pax_byte(impl,
                            in[pos + i]);
                        if (r != TAR_OK) {
                            impl->num[ST_PHASE] = RD_ERROR;
                            impl->num[ST_ERROR] = r;
                            job->io[TAR_JOB_USED] = pos + i + 1;
                            return r;
                        }
                    }
                }
            }
            pos += n;
            impl->num[NUM_DATA_REMAINING] -= n;
            continue;
        }
        if (impl->num[ST_PHASE] == RD_PAD) {
            if (impl->num[NUM_PAD_REMAINING] == 0) {
                impl->num[ST_PHASE] = RD_HEADER;
                impl->num[POS_BLOCK_LEN] = 0;
                if (impl->num[ST_DATA_KIND] == DATA_NORMAL) {
                    job->io[TAR_JOB_USED] = pos;
                    return TAR_MEMBER_END;
                }
                impl->num[ST_DATA_KIND] = DATA_NORMAL;
                continue;
            }
            if (pos >= in_len) {
                job->io[TAR_JOB_USED] = pos;
                if (finish) {
                    impl->num[ST_PHASE] = RD_ERROR;
                    impl->num[ST_ERROR] = TAR_TRUNCATED;
                    return TAR_TRUNCATED;
                }
                return TAR_NEED_INPUT;
            }
            n = in_len - pos;
            if ((uint64_t)n > impl->num[NUM_PAD_REMAINING])
                n = (size_t)impl->num[NUM_PAD_REMAINING];
            /* ゼロ埋めの中身は確かめない
             * (自前判断。仕様はゼロだが、読み
             * 飛ばしで同期は保てる) */
            pos += n;
            impl->num[NUM_PAD_REMAINING] -= n;
            continue;
        }
        job->io[TAR_JOB_USED] = pos;
        return TAR_STREAM_END;
    }
}

/* 八進欄を書く。幅いっぱいのゼロ埋め八進で、
 * 最後は NUL (ustar Interchange Format)。
 * 収まらなければ -1。 */
static int
tar_format_octal(unsigned char *p, size_t width,
    uint64_t value)
{
    size_t i;
    uint64_t limit;

    limit = 1;
    for (i = 0; i + 1 < width; i++)
        limit = limit * 8;
    if (value >= limit)
        return -1;
    p[width - 1] = 0;
    i = width - 1;
    while (i > 0) {
        i--;
        p[i] = (unsigned char)('0' + (value & 7));
        value = value >> 3;
    }
    return 0;
}

int
tar_write_init(tar_writer *st,
    size_t block_size)
{
    struct tar_writer_impl *impl;

    if (st == NULL ||
        (block_size != 0 &&
        block_size % TAR_BLOCK_SIZE != 0))
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_writer_impl *)st;
    tar_zero_bytes((unsigned char *)impl, sizeof(*impl));
    impl->num[WR_NUM_PHASE] = WR_IDLE;
    impl->num[WR_NUM_BLOCK_SIZE] = block_size;
    return TAR_OK;
}

int
tar_write_header(tar_writer *st,
    struct tar_member *member,
    unsigned char *name, size_t name_len,
    unsigned char *link, size_t link_len)
{
    struct tar_writer_impl *impl;
    unsigned char *b;
    size_t i;
    size_t prefix_len;
    size_t rest_pos;
    uint64_t sum;
    int typeflag;

    if (st == NULL || member == NULL ||
        name == NULL || name_len == 0 ||
        (link == NULL && link_len > 0))
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_writer_impl *)st;
    if (impl->num[WR_NUM_PHASE] != WR_IDLE)
        return TAR_INVALID_ARGUMENT;
    typeflag = member->num[TAR_MEMBER_TYPEFLAG];
    if (typeflag == 0)
        typeflag = TAR_TYPE_REGULAR;
    if (typeflag != TAR_TYPE_REGULAR &&
        typeflag != TAR_TYPE_HARDLINK &&
        typeflag != TAR_TYPE_SYMLINK &&
        typeflag != TAR_TYPE_CHARDEV &&
        typeflag != TAR_TYPE_BLOCKDEV &&
        typeflag != TAR_TYPE_DIRECTORY &&
        typeflag != TAR_TYPE_FIFO &&
        typeflag != TAR_TYPE_RESERVED)
        return TAR_INVALID_ARGUMENT;
    if (typeflag != TAR_TYPE_REGULAR &&
        typeflag != TAR_TYPE_RESERVED &&
        member->num64[TAR_MEMBER_SIZE] != 0)
        return TAR_INVALID_ARGUMENT;
    for (i = 0; i < name_len; i++) {
        if (name[i] == 0)
            return TAR_INVALID_ARGUMENT;
    }
    for (i = 0; i < link_len; i++) {
        if (link[i] == 0)
            return TAR_INVALID_ARGUMENT;
    }
    if (link_len > 100)
        return TAR_NAME_TOO_LONG;
    if ((int64_t)member->num64[TAR_MEMBER_MTIME] < 0)
        return TAR_VALUE_TOO_LARGE;

    /* 名前の分割。100 文字までは name 欄へ、
     * それを超えれば '/' の位置で prefix
     * (155 文字まで) と name に分ける
     * (ustar Interchange Format)。分けられ
     * なければ通知して格納しない (POSIX の
     * 規定どおり、黙って切り捨てない)。 */
    prefix_len = 0;
    rest_pos = 0;
    if (name_len > 100) {
        int found;
        found = 0;
        for (i = 1; i < name_len; i++) {
            if (name[i] != '/')
                continue;
            if (i > 155)
                break;
            if (name_len - i - 1 >= 1 &&
                name_len - i - 1 <= 100) {
                prefix_len = i;
                rest_pos = i + 1;
                found = 1;
                break;
            }
        }
        if (!found)
            return TAR_NAME_TOO_LONG;
    }

    b = impl->block;
    tar_zero_bytes(b, TAR_BLOCK_SIZE);
    tar_copy_bytes(b, name + rest_pos,
        name_len - rest_pos);
    if (tar_format_octal(b + 100, 8, member->num[TAR_MEMBER_MODE]) != 0 ||
        tar_format_octal(b + 108, 8, member->num[TAR_MEMBER_UID]) != 0 ||
        tar_format_octal(b + 116, 8, member->num[TAR_MEMBER_GID]) != 0 ||
        tar_format_octal(b + 124, 12, member->num64[TAR_MEMBER_SIZE]) != 0 ||
        tar_format_octal(b + 136, 12,
            (uint64_t)member->num64[TAR_MEMBER_MTIME]) != 0 ||
        tar_format_octal(b + 329, 8,
            0) != 0 ||
        tar_format_octal(b + 337, 8,
            0) != 0)
        return TAR_VALUE_TOO_LARGE;
    b[156] = (unsigned char)typeflag;
    if (link_len > 0)
        tar_copy_bytes(b + 157, link, link_len);
    tar_copy_bytes(b + 257,
        (unsigned char *)"ustar", 5);
    b[262] = 0;
    b[263] = '0';
    b[264] = '0';
    /* uname / gname は空で書く (段0) */
    if (prefix_len > 0)
        tar_copy_bytes(b + 345, name, prefix_len);

    /* チェックサム。欄を空白とみなした単純和で、
     * 6 桁八進 + NUL + 空白で書く (POSIX)。 */
    for (i = 148; i < 156; i++)
        b[i] = ' ';
    sum = 0;
    for (i = 0; i < TAR_BLOCK_SIZE; i++)
        sum += (uint64_t)b[i];
    if (tar_format_octal(b + 148, 7, sum) != 0)
        return TAR_VALUE_TOO_LARGE;
    b[155] = ' ';

    impl->num[WR_NUM_BLOCK_POS] = 0;
    impl->num[WR_NUM_DATA_REMAINING] = member->num64[TAR_MEMBER_SIZE];
    impl->num[WR_NUM_PAD_REMAINING] =
        (TAR_BLOCK_SIZE -
        (member->num64[TAR_MEMBER_SIZE] % TAR_BLOCK_SIZE)) %
        TAR_BLOCK_SIZE;
    impl->num[WR_NUM_PHASE] = WR_HEADER;
    return TAR_OK;
}

int
tar_write_data(tar_writer *st,
    unsigned char *in, size_t in_len,
    size_t *used, unsigned char *out,
    size_t out_cap, size_t *produced)
{
    struct tar_writer_impl *impl;
    size_t pos;
    size_t out_pos;
    size_t n;

    if (st == NULL || used == NULL ||
        produced == NULL ||
        (in == NULL && in_len > 0) ||
        (out == NULL && out_cap > 0))
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_writer_impl *)st;
    *used = 0;
    *produced = 0;
    if (impl->num[WR_NUM_PHASE] == WR_IDLE ||
        impl->num[WR_NUM_PHASE] == WR_FINISH ||
        impl->num[WR_NUM_PHASE] == WR_DONE)
        return TAR_INVALID_ARGUMENT;
    pos = 0;
    out_pos = 0;
    while (1) {
        if (impl->num[WR_NUM_PHASE] == WR_HEADER) {
            n = TAR_BLOCK_SIZE - impl->num[WR_NUM_BLOCK_POS];
            if (n > out_cap - out_pos)
                n = out_cap - out_pos;
            if (n == 0) {
                *used = pos;
                *produced = out_pos;
                impl->num[WR_NUM_TOTAL_WRITTEN] += out_pos;
                return TAR_OUTPUT_FULL;
            }
            tar_copy_bytes(out + out_pos,
                impl->block + impl->num[WR_NUM_BLOCK_POS], n);
            impl->num[WR_NUM_BLOCK_POS] += n;
            out_pos += n;
            if (impl->num[WR_NUM_BLOCK_POS] >= TAR_BLOCK_SIZE)
                impl->num[WR_NUM_PHASE] = WR_DATA;
            continue;
        }
        if (impl->num[WR_NUM_PHASE] == WR_DATA) {
            if (impl->num[WR_NUM_DATA_REMAINING] == 0) {
                impl->num[WR_NUM_PHASE] = WR_PAD;
                continue;
            }
            if (pos >= in_len) {
                *used = pos;
                *produced = out_pos;
                impl->num[WR_NUM_TOTAL_WRITTEN] += out_pos;
                return TAR_NEED_INPUT;
            }
            if (out_pos >= out_cap) {
                *used = pos;
                *produced = out_pos;
                impl->num[WR_NUM_TOTAL_WRITTEN] += out_pos;
                return TAR_OUTPUT_FULL;
            }
            n = in_len - pos;
            if (n > out_cap - out_pos)
                n = out_cap - out_pos;
            if ((uint64_t)n > impl->num[WR_NUM_DATA_REMAINING])
                n = (size_t)impl->num[WR_NUM_DATA_REMAINING];
            tar_copy_bytes(out + out_pos, in + pos, n);
            pos += n;
            out_pos += n;
            impl->num[WR_NUM_DATA_REMAINING] -= n;
            continue;
        }
        /* WR_PAD: 512 バイト境界へのゼロ埋め */
        if (impl->num[WR_NUM_PAD_REMAINING] == 0) {
            impl->num[WR_NUM_PHASE] = WR_IDLE;
            *used = pos;
            *produced = out_pos;
            impl->num[WR_NUM_TOTAL_WRITTEN] += out_pos;
            return TAR_MEMBER_END;
        }
        if (out_pos >= out_cap) {
            *used = pos;
            *produced = out_pos;
            impl->num[WR_NUM_TOTAL_WRITTEN] += out_pos;
            return TAR_OUTPUT_FULL;
        }
        n = out_cap - out_pos;
        if ((uint64_t)n > impl->num[WR_NUM_PAD_REMAINING])
            n = (size_t)impl->num[WR_NUM_PAD_REMAINING];
        tar_zero_bytes(out + out_pos, n);
        out_pos += n;
        impl->num[WR_NUM_PAD_REMAINING] -= n;
    }
}

int
tar_write_finish(tar_writer *st,
    unsigned char *out, size_t out_cap,
    size_t *produced)
{
    struct tar_writer_impl *impl;
    size_t n;
    uint64_t total_after;

    if (st == NULL || produced == NULL ||
        (out == NULL && out_cap > 0))
        return TAR_INVALID_ARGUMENT;
    impl = (struct tar_writer_impl *)st;
    *produced = 0;
    if (impl->num[WR_NUM_PHASE] == WR_DONE)
        return TAR_STREAM_END;
    if (impl->num[WR_NUM_PHASE] == WR_IDLE) {
        /* 終端はゼロブロック2つ。ブロッキング
         * 指定があればその倍数までゼロで埋める
         * (自前判断)。 */
        impl->num[WR_NUM_FINISH_REMAINING] = 2 * TAR_BLOCK_SIZE;
        if (impl->num[WR_NUM_BLOCK_SIZE] > 0) {
            total_after = impl->num[WR_NUM_TOTAL_WRITTEN] +
                impl->num[WR_NUM_FINISH_REMAINING];
            if (total_after % impl->num[WR_NUM_BLOCK_SIZE] != 0)
                impl->num[WR_NUM_FINISH_REMAINING] +=
                    impl->num[WR_NUM_BLOCK_SIZE] -
                    total_after % impl->num[WR_NUM_BLOCK_SIZE];
        }
        impl->num[WR_NUM_PHASE] = WR_FINISH;
    }
    if (impl->num[WR_NUM_PHASE] != WR_FINISH)
        return TAR_INVALID_ARGUMENT;
    if (impl->num[WR_NUM_FINISH_REMAINING] == 0) {
        impl->num[WR_NUM_PHASE] = WR_DONE;
        return TAR_STREAM_END;
    }
    if (out_cap == 0)
        return TAR_OUTPUT_FULL;
    n = out_cap;
    if ((uint64_t)n > impl->num[WR_NUM_FINISH_REMAINING])
        n = (size_t)impl->num[WR_NUM_FINISH_REMAINING];
    tar_zero_bytes(out, n);
    impl->num[WR_NUM_FINISH_REMAINING] -= n;
    impl->num[WR_NUM_TOTAL_WRITTEN] += n;
    *produced = n;
    if (impl->num[WR_NUM_FINISH_REMAINING] == 0) {
        impl->num[WR_NUM_PHASE] = WR_DONE;
        return TAR_STREAM_END;
    }
    return TAR_OUTPUT_FULL;
}
