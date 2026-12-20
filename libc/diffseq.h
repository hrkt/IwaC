/* diffseq.h -- 列の差分 (Myers) の核
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、将来エディタやマージ道具、OS 層
 * でも使える形を設計条件にする。diff コマンドは
 * 核の利用者であり、副産物として薄く置く
 * (doc/diff-inventory.md)。
 *
 * 参照仕様: Eugene W. Myers, "An O(ND)
 * Algorithm and Its Variations" (Algorithmica,
 * 1986) の公開情報。最長共通部分列と最短編集列
 * の双対、O(ND) 時間の算法、O(N) 空間の線形
 * 空間版 (中央の蛇で分割する refinement) を
 * 基準にした。公開仕様を基準にクリーンルームで
 * 自作した。BSD 系 diff や GNU diff 等の実装
 * ソースや内部構造の解説は参照していない。
 * POSIX の diff ユーティリティ仕様はコマンド側
 * (userland/own/diff) の参照先で、核は形式を
 * 知らない。
 *
 * 依存関係 (自前判断): 核は FILE、malloc、errno、
 * グローバルな可変状態に依存しない。diffseq.c は
 * このヘッダだけを取り込み、libc の他の関数も
 * 呼ばない。作業領域は呼び出し側が用意し、
 * 入力列と出力の編集列も呼び手が所有する。
 */
#ifndef DIFFSEQ_H
#define DIFFSEQ_H

#include <stddef.h>
#include <stdint.h>

/* 編集演算の種別 (自前判断)。範囲で持つ。
 * EQUAL: a と b の両方にある区間。
 * DELETE: a にだけある区間 (b_len は 0)。
 * INSERT: b にだけある区間 (a_len は 0)。
 * 削除と挿入が隣り合う所が「変更」になる。
 * 順序は削除が先とは限らないので、整形する側は
 * 連続する非 EQUAL をまとめて扱うこと。 */
#define DIFFSEQ_EQUAL 0
#define DIFFSEQ_DELETE 1
#define DIFFSEQ_INSERT 2

/* 戻り値の列挙 (自前判断)。errno には寄せない。
 * BUFFER_TOO_SMALL: 編集列の置き場が足りない。
 *   ops_len には必要件数を返す。
 * WORK_TOO_SMALL: 作業領域が足りない。
 *   diffseq_work_words で必要量を取ること。
 * INVALID_ARGUMENT: 呼び出し側の約束違反。 */
#define DIFFSEQ_OK 0
#define DIFFSEQ_BUFFER_TOO_SMALL (-1)
#define DIFFSEQ_WORK_TOO_SMALL (-2)
#define DIFFSEQ_INVALID_ARGUMENT (-3)

struct diffseq_op {
    uint32_t kind;
    uint32_t a_pos;
    uint32_t a_len;
    uint32_t b_pos;
    uint32_t b_len;
};

/* 呼び出し側が用意する出力と作業領域。
 * ops / ops_cap は編集列の置き場、ops_len は
 * 結果の件数 (置き場不足のときは必要件数)、
 * work / work_words は作業領域。 */
struct diffseq_job {
    struct diffseq_op *ops;
    size_t ops_cap;
    size_t ops_len;
    uint64_t *work;
    size_t work_words;
};

/* 作業領域の必要量 (uint64_t の個数)。
 * フロンティア配列2本と分割スタックの分で、
 * 入力長の和に比例する (線形空間)。 */
size_t diffseq_work_words(size_t a_len, size_t b_len);

/* ID 列 a と b の最短編集列を求める。
 *
 * 要素の同一性は呼び出し側が決める。行を比較
 * するなら、同一行に同じ ID を振って (intern)
 * から渡す。核は整数比較だけを行う。
 *
 * 編集列は ops へ範囲演算の列として書く。隣り
 * 合う同種の演算はまとめる。ops_cap が足りない
 * 場合は書ける分まで書いて BUFFER_TOO_SMALL を
 * 返し、job->ops_len に必要件数を入れる。最悪の
 * 件数は a_len + b_len + 1 で足りる。
 *
 * work は diffseq_work_words 以上の大きさの
 * 作業領域。呼び出しの間だけ使われ、内容は
 * 残らない。
 *
 * 同じ入力では同じ編集列になる (決定的)。
 * 同点の選び方 (前向き探索で削除と挿入の
 * どちらを先に寄せるか等) は自前判断で、
 * 仕様では決まらない。編集列の長さ (削除と
 * 挿入の要素数の和) は最小であることを
 * 約束する。
 *
 * 時間は O((a_len + b_len) * D)。D は最短編集列
 * の長さ。差分が小さい入力で速く、全く違う
 * 入力では二乗に近づく (論文の算法の性質)。
 */
int diffseq(uint32_t *a, size_t a_len,
    uint32_t *b, size_t b_len,
    struct diffseq_job *job);

#endif
