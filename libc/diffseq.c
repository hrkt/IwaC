/* diffseq.c -- 列の差分 (Myers) の核
 *
 * 参照仕様: Myers (1986) の公開情報。最短編集列
 * を求める O(ND) 算法と、中央の蛇 (middle
 * snake) で分割する線形空間版を使う。公開仕様を
 * 基準にクリーンルームで自作した。既存 diff の
 * 実装ソースや内部構造の解説は参照していない。
 * 対応テスト: test/diffseq-test.c (ケース ID と
 * 根拠は doc/diff-inventory.md)。
 *
 * 形の約束 (自前判断): FILE・malloc・errno・
 * グローバル可変状態に依存せず、このファイルは
 * diffseq.h だけを取り込む。作業領域は呼び出し
 * 側供給で、フロンティア配列2本と分割スタック
 * をその中に置く。再帰は明示スタックに置き換え、
 * スタック消費を一定にする。
 */
#include <diffseq.h>

/* 分割スタックの深さの上限。中央の蛇で割るため
 * 深さは編集距離の対数程度に収まる見込みで、
 * これは安全側の上限 (自前判断)。超えたら
 * WORK_TOO_SMALL を返す。 */
#define DIFFSEQ_MAX_DEPTH 128

struct frame {
    uint32_t a0;
    uint32_t a1;
    uint32_t b0;
    uint32_t b1;
    uint32_t x1;
    uint32_t y1;
    uint32_t x2;
    uint32_t y2;
    uint32_t suffix;
    uint32_t stage;
};

struct ctx {
    uint32_t *a;
    uint32_t *b;
    struct diffseq_op *ops;
    size_t ops_cap;
    size_t ops_len;
    int32_t *vf;
    int32_t *vb;
    int32_t offset;
    struct frame *stack;
    size_t sp;
    uint32_t last_kind;
    uint32_t last_a_pos;
    uint32_t last_a_len;
    uint32_t last_b_pos;
    uint32_t last_b_len;
    int have_last;
};

size_t
diffseq_work_words(size_t a_len, size_t b_len)
{
    size_t frontier;
    /* フロンティア2本: 各 3*(a_len+b_len)+5 個の
     * int32。対角線 k の範囲は後ろ向き探索で
     * delta の分だけずれるため、和の1.5倍まで
     * 要る。分割スタック: frame 128 個。 */
    frontier = 6 * (a_len + b_len) + 10;
    return (frontier + 1) / 2 +
        DIFFSEQ_MAX_DEPTH * (sizeof(struct frame) / 8) +
        2;
}

/* 編集演算を1件出す。隣り合う同種はまとめる。
 * 置き場が足りなくても件数は数え続ける。 */
static void
emit(struct ctx *c, uint32_t kind, uint32_t a_pos,
    uint32_t a_len, uint32_t b_pos, uint32_t b_len)
{
    struct diffseq_op *op;

    if (a_len == 0 && b_len == 0)
        return;
    if (c->have_last && c->last_kind == kind &&
        c->last_a_pos + c->last_a_len == a_pos &&
        c->last_b_pos + c->last_b_len == b_pos) {
        c->last_a_len += a_len;
        c->last_b_len += b_len;
        if (c->ops_len - 1 < c->ops_cap) {
            op = c->ops + (c->ops_len - 1);
            op->a_len = c->last_a_len;
            op->b_len = c->last_b_len;
        }
        return;
    }
    if (c->ops_len < c->ops_cap) {
        op = c->ops + c->ops_len;
        op->kind = kind;
        op->a_pos = a_pos;
        op->a_len = a_len;
        op->b_pos = b_pos;
        op->b_len = b_len;
    }
    c->ops_len++;
    c->last_kind = kind;
    c->last_a_pos = a_pos;
    c->last_a_len = a_len;
    c->last_b_pos = b_pos;
    c->last_b_len = b_len;
    c->have_last = 1;
}

/* 中央の蛇を探す。a[a0..a1) と b[b0..b1) の
 * 部分問題で、前向き探索と後ろ向き探索を
 * 編集距離 D を増やしながら進め、フロンティア
 * が重なった所の蛇 (x1,y1)-(x2,y2) を相対座標で
 * 返す。蛇の前後を再帰的に解くと最短編集列に
 * なる (論文の線形空間版)。
 *
 * 対角線 k = x - y でフロンティアを持つ。
 * vf[k] は D 回の編集で到達できる最大の x、
 * vb[k] は残り D 回の編集で終端へ行ける最小の
 * x。どちらも蛇 (一致の連続) を進んだ後の値。
 * 同点の選び方は自前判断で、前向きは削除を
 * 優先し、後ろ向きは小さい x を優先する。 */
static int
find_middle(struct ctx *c, struct frame *f)
{
    uint32_t a0;
    uint32_t a1;
    uint32_t b0;
    uint32_t b1;

    a0 = f->a0;
    a1 = f->a1;
    b0 = f->b0;
    b1 = f->b1;
    int32_t n;
    int32_t m;
    int32_t delta;
    int32_t maxd;
    int32_t d;
    int32_t k;
    int32_t x;
    int32_t y;
    int32_t x1;
    int32_t y1;
    int32_t off;
    int32_t *vf;
    int32_t *vb;

    n = (int32_t)(a1 - a0);
    m = (int32_t)(b1 - b0);
    delta = n - m;
    maxd = (n + m + 1) / 2;
    off = c->offset;
    vf = c->vf;
    vb = c->vb;
    vf[1 + off] = 0;
    for (d = 0; d <= maxd; d++) {
        /* 前向き */
        for (k = -d; k <= d; k += 2) {
            if (k == -d || (k != d &&
                vf[k - 1 + off] < vf[k + 1 + off]))
                x = vf[k + 1 + off];
            else
                x = vf[k - 1 + off] + 1;
            y = x - k;
            x1 = x;
            y1 = y;
            while (x < n && y < m &&
                c->a[a0 + x] == c->b[b0 + y]) {
                x++;
                y++;
            }
            vf[k + off] = x;
            if (delta % 2 != 0 && d >= 1 &&
                k >= delta - (d - 1) &&
                k <= delta + (d - 1) &&
                vf[k + off] >= vb[k + off]) {
                f->x1 = a0 + (uint32_t)x1;
                f->y1 = b0 + (uint32_t)y1;
                f->x2 = a0 + (uint32_t)x;
                f->y2 = b0 + (uint32_t)y;
                return 0;
            }
        }
        /* 後ろ向き */
        for (k = delta - d; k <= delta + d; k += 2) {
            if (d == 0)
                x = n;
            else if (k == delta - d)
                x = vb[k + 1 + off] - 1;
            else if (k == delta + d)
                x = vb[k - 1 + off];
            else if (vb[k + 1 + off] - 1 <
                vb[k - 1 + off])
                x = vb[k + 1 + off] - 1;
            else
                x = vb[k - 1 + off];
            y = x - k;
            x1 = x;
            y1 = y;
            while (x > 0 && y > 0 &&
                c->a[a0 + x - 1] == c->b[b0 + y - 1]) {
                x--;
                y--;
            }
            vb[k + off] = x;
            if (delta % 2 == 0 && k >= -d && k <= d &&
                vf[k + off] >= vb[k + off]) {
                f->x1 = a0 + (uint32_t)x;
                f->y1 = b0 + (uint32_t)y;
                f->x2 = a0 + (uint32_t)x1;
                f->y2 = b0 + (uint32_t)y1;
                return 0;
            }
        }
    }
    /* ここへは来ないはず。来たら呼び出し側で
     * エラーにする (無限ループにしない)。 */
    return -1;
}

static int
push(struct ctx *c, uint32_t a0, uint32_t a1,
    uint32_t b0, uint32_t b1)
{
    struct frame *f;

    if (c->sp >= DIFFSEQ_MAX_DEPTH)
        return DIFFSEQ_WORK_TOO_SMALL;
    f = c->stack + c->sp;
    c->sp++;
    f->a0 = a0;
    f->a1 = a1;
    f->b0 = b0;
    f->b1 = b1;
    f->x1 = 0;
    f->y1 = 0;
    f->x2 = 0;
    f->y2 = 0;
    f->suffix = 0;
    f->stage = 0;
    return DIFFSEQ_OK;
}

int
diffseq(uint32_t *a, size_t a_len, uint32_t *b,
    size_t b_len, struct diffseq_job *job)
{
    struct ctx c;
    struct frame *f;
    uint32_t p;
    uint32_t s;
    size_t frontier;
    int r;

    if (job == NULL || job->work == NULL)
        return DIFFSEQ_INVALID_ARGUMENT;
    if (a_len > 0 && a == NULL)
        return DIFFSEQ_INVALID_ARGUMENT;
    if (b_len > 0 && b == NULL)
        return DIFFSEQ_INVALID_ARGUMENT;
    if (job->ops_cap > 0 && job->ops == NULL)
        return DIFFSEQ_INVALID_ARGUMENT;
    /* 座標は uint32_t で持つ。上限は安全側に
     * 2^30 要素までとする (自前判断)。 */
    if (a_len > 1073741824 || b_len > 1073741824)
        return DIFFSEQ_INVALID_ARGUMENT;
    if (job->work_words <
        diffseq_work_words(a_len, b_len))
        return DIFFSEQ_WORK_TOO_SMALL;

    c.a = a;
    c.b = b;
    c.ops = job->ops;
    c.ops_cap = job->ops_cap;
    c.ops_len = 0;
    frontier = 3 * (a_len + b_len) + 5;
    c.vf = (int32_t *)job->work;
    c.vb = (int32_t *)job->work + frontier;
    c.offset = (int32_t)(frontier / 2);
    c.stack = (struct frame *)((int32_t *)job->work +
        2 * frontier);
    c.sp = 0;
    c.have_last = 0;

    r = push(&c, 0, (uint32_t)a_len, 0,
        (uint32_t)b_len);
    if (r != DIFFSEQ_OK)
        return r;
    while (c.sp > 0) {
        f = c.stack + (c.sp - 1);
        if (f->stage == 0) {
            /* 共通接頭辞・接尾辞の切り落とし。
             * 正しさを変えない前処理で、少しだけ
             * 違う入力の探索範囲を縮める
             * (自前判断)。 */
            p = 0;
            while (f->a0 + p < f->a1 &&
                f->b0 + p < f->b1 &&
                c.a[f->a0 + p] == c.b[f->b0 + p])
                p++;
            if (p > 0) {
                emit(&c, DIFFSEQ_EQUAL, f->a0, p,
                    f->b0, p);
                f->a0 += p;
                f->b0 += p;
            }
            s = 0;
            while (f->a1 - s > f->a0 &&
                f->b1 - s > f->b0 &&
                c.a[f->a1 - s - 1] ==
                c.b[f->b1 - s - 1])
                s++;
            f->suffix = s;
            f->a1 -= s;
            f->b1 -= s;
            if (f->a0 == f->a1 && f->b0 == f->b1) {
                f->stage = 3;
            } else if (f->a0 == f->a1) {
                emit(&c, DIFFSEQ_INSERT, f->a0, 0,
                    f->b0, f->b1 - f->b0);
                f->stage = 3;
            } else if (f->b0 == f->b1) {
                emit(&c, DIFFSEQ_DELETE, f->a0,
                    f->a1 - f->a0, f->b0, 0);
                f->stage = 3;
            } else {
                if (find_middle(&c, f) != 0)
                    return DIFFSEQ_WORK_TOO_SMALL;
                f->stage = 1;
                r = push(&c, f->a0, f->x1, f->b0,
                    f->y1);
                if (r != DIFFSEQ_OK)
                    return r;
            }
        } else if (f->stage == 1) {
            if (f->x2 > f->x1)
                emit(&c, DIFFSEQ_EQUAL, f->x1,
                    f->x2 - f->x1, f->y1,
                    f->y2 - f->y1);
            f->stage = 3;
            r = push(&c, f->x2, f->a1, f->y2, f->b1);
            if (r != DIFFSEQ_OK)
                return r;
        } else {
            if (f->suffix > 0)
                emit(&c, DIFFSEQ_EQUAL, f->a1,
                    f->suffix, f->b1, f->suffix);
            c.sp--;
        }
    }
    job->ops_len = c.ops_len;
    if (c.ops_len > job->ops_cap)
        return DIFFSEQ_BUFFER_TOO_SMALL;
    return DIFFSEQ_OK;
}
