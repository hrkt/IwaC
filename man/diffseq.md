# diffseq(3)

## 名前

diffseq - 列の最短編集列を求める核

## 書式

```
#include <diffseq.h>

size_t diffseq_work_words(size_t a_len, size_t b_len);

struct diffseq_job {
    struct diffseq_op *ops;
    size_t ops_cap;
    size_t ops_len;
    uint64_t *work;
    size_t work_words;
};

int diffseq(uint32_t *a, size_t a_len,
    uint32_t *b, size_t b_len,
    struct diffseq_job *job);
```

## 説明

ID 列 `a` と `b` の最短編集列を求め、範囲
演算の列として `ops` へ書く。演算の種別は
`DIFFSEQ_EQUAL` (両方にある区間)、
`DIFFSEQ_DELETE` (a にだけある区間)、
`DIFFSEQ_INSERT` (b にだけある区間) で、
隣り合う同種の演算はまとめる。削除と挿入が
隣り合う所が「変更」になる。順序は削除が先と
は限らないので、整形する側は連続する非
EQUAL をまとめて扱うこと。

要素の同一性は呼び出し側が決める。行を比べる
なら、同一行に同じ ID を振って (intern) から
渡す。核は整数比較だけを行い、行以外の列
(トークン列、レコード列) にもそのまま使える。

主成果物はこの核そのものである。libc 相当の
道具として、エディタやマージ道具、OS 層でも
使える形を設計条件にする。diff コマンド
(man diff) は核の利用者であり副産物。

算法は Myers の O(ND) 算法の線形空間版
(中央の蛇で分割する refinement)。参照は
Eugene W. Myers, "An O(ND) Algorithm and Its
Variations" (Algorithmica, 1986) の公開情報で、
クリーンルームで自作した。既存 diff の実装
ソースは参照していない。

時間は O((a_len + b_len) * D)。D は最短編集列
の長さ。差分が小さい入力で速く、全く違う
入力では二乗に近づく。空間は入力長の和に
比例する (線形空間)。

## 作業領域と所有権

核は FILE、malloc、errno、グローバルな可変
状態に依存しない。`work` は
`diffseq_work_words(a_len, b_len)` 以上の
大きさの作業領域を呼び出し側が用意する。
フロンティア配列と分割スタックをその中に
置き、呼び出しの間だけ使う。入力列と編集列の
置き場も呼び手が所有する。

編集列の最悪の件数は `a_len + b_len + 1` で
足りる。`ops_cap` が足りない場合は書ける分
まで書いて `DIFFSEQ_BUFFER_TOO_SMALL` を返し、
`job->ops_len` に必要件数を入れる。

## 戻り値

- `DIFFSEQ_OK` 成功
- `DIFFSEQ_BUFFER_TOO_SMALL` 編集列の置き場不足
- `DIFFSEQ_WORK_TOO_SMALL` 作業領域不足
- `DIFFSEQ_INVALID_ARGUMENT` 約束違反
  (NULL、要素数が 2^30 を超える等)

同じ入力では同じ編集列になる (決定的)。
同点の選び方は自前判断で、仕様では決まらない。
編集列の長さ (削除と挿入の要素数の和) は
最小であることを約束する。

## 準拠と割り切り

POSIX の関数ではない。libc 相当の自作の道具
として置く。対応テストは test/diffseq-test.c
(核単体) と test/diff-host.py (ホスト diff との
相互運用) で、ケースの根拠は
doc/diff-inventory.md にある。
