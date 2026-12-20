# bignum(3)

## 名前

bignum — 符号付き多倍長整数の核

## 書式

```c
#include <bignum.h>

struct bigint {
    int sign;       /* -1 / 0 / +1 */
    int len;        /* 使用リム数 */
    int cap;        /* limb の容量 */
    uint32_t *limb; /* 呼び出し側所有 */
};
```

## 説明

多倍長計算の主成果物の下層。基数 `10^9` の
リム、符号・絶対値形式、リトルエンディアン。
正規化を保つ: 最上位リムは非ゼロ、ゼロは
`len = 0` で `sign = 0`。

基数を10の冪にしたのは、上層の10進小数
(man decnum) の scale 調整と10進文字列変換を
容易にし、リム同士の積に繰り上がりを足しても
64ビットに収まるため。`libc/fmt_float.c` の
基数とも揃う。算法は筆算で、乗算の高速化
(Karatsuba 法等) は段2候補として
`doc/bignum-inventory.md` に残す。

FILE・malloc・errno・グローバル可変状態に
依存しない。置き場 (リム列) と作業領域は
呼び出し側が供給する。カーネルや kfs のような
OS 層でも使える形を狙う。

主要関数:

- 初期化・複写: `bn_init`、`bn_zero`、
  `bn_copy`、`bn_set_long`、`bn_to_long`、
  `bn_is_zero`
- 比較・符号: `bn_cmp`、`bn_cmp_abs`、
  `bn_neg`、`bn_abs`、`bn_digits10`
- 四則: `bn_add`、`bn_sub`、`bn_mul`、
  `bn_divmod` (商と剰余。どちらかは NULL 可、
  両方 NULL は不可。作業量は `bn_divmod_work`)
- べき乗・平方根: `bn_pow`、`bn_sqrt`
  (作業量は `bn_pow_work` / `bn_sqrt_work`)
- 小さい数との演算: `bn_mul_small`、
  `bn_add_small`、`bn_divmod_small`
  (小さい数の絶対値は `10^9` 以下)
- 10の冪: `bn_shift10` (`10^k` 倍)、
  `bn_trunc10` (`10^k` で切り捨て)
- 文字列変換: `bn_from_string`、
  `bn_to_string` (基数2–36、数字は `0-9`、
  `A-Z`、小文字も読む)

除算の商はゼロ方向へ切り捨て、剰余の符号は
被除数に従う。べき乗の指数は非負整数で、
`0^0 = 1`。平方根は整数平方根 (切り捨て) で、
負数はエラー。

## 容量・作業領域・重なり

容量不足のときは `BN_CAPACITY` を返し、
`need` が NULL でなければ「確保すれば足りる
リム数」を書き戻す。出力先は壊さない。
作業領域不足も同じ戻り値で、`need` には
出力先と作業領域のどちらにも使える上限を書く。
一部の演算では `need` は必要量そのものではなく
十分な上限である。呼び出し側は `need` まで
伸ばして再試行すればよい。

出力先は入力と同じ構造体でよい (重なりを許す)。
`bn_divmod` の商と剰余は互いに重なっては
ならない。リム列が部分的にだけ重なる形は
約束しない。

## 戻り値

- `BN_OK` (0) — 成功
- `BN_CAPACITY` — 容量不足 (`need` 参照)
- `BN_INVALID` — 引数が不正
- `BN_DIV_ZERO` — 0除算
- `BN_NEGATIVE` — 負数の平方根
- `BN_FORMAT` — 文字列に数字が無い

## 準拠と割り切り

- POSIX の関数ではない。API の形は自前判断で、
  既存核 (deflate / diffseq / patchcore /
  tarcore) の約束に倣う
- 設計・実装はクリーンルーム
  (`doc/clean-room.md`)。参照は公開仕様と
  教科書的な算法のみで、既存の多倍長実装の
  ソースは参照していない
- 上層は man decnum、利用者は man dc。
  bc は段1で同じ小数層の利用者として足す
- 対応テストは `test/bignum-test.c`
  (BN-01〜BN-24) と `test/bignum-host.py`
  (BH-01、BH-02)。設計経緯は
  `doc/bignum-inventory.md`
