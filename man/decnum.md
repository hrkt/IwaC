# decnum(3)

## 名前

decnum — 10進小数の層 (整数 + scale)

## 書式

```c
#include <decnum.h>

struct decnum {
    struct bigint v; /* man bignum */
    int scale;
};
```

## 説明

多倍長計算の主成果物の上層。実際の値は
`v / 10^scale` で、scale を保持する
(例: `1.50` の scale は2、ゼロも scale を
持ちうる)。POSIX bc ユーティリティ仕様
Operations の scale 規則をここに一度だけ書き、
dc (man dc) と将来の bc (段1) が同じ規則を
共有する。

scale 規則 (正確でない結果はゼロ方向へ
切り捨てる):

- 加減算: `max(a, b)`、切り捨てなし
- 乗算: `min(a+b, max(scale, a, b))`
- 除算: `scale`
- 剰余: `a/b` を scale で計算し、
  `a - (a/b)*b` を `max(scale+b, a)` で計算
- べき乗: 指数が非負なら
  `min(a*指数, max(scale, a))`、負なら scale。
  指数は整数
- 平方根: `max(a, scale)`

a, b は被演算子の scale、scale は呼び出し側が
渡す現在の scale 設定。

主要関数:

- 初期化・複写: `dec_init`、`dec_copy`、
  `dec_set_long`、`dec_is_zero`
- 比較・長さ: `dec_cmp` (作業領域不要)、
  `dec_length` (有効10進桁数。ゼロは1、
  `0.001` は1、`1.2300` は5)、`dec_neg`
- 四則: `dec_add`、`dec_sub`、`dec_mul`、
  `dec_div`、`dec_mod`、`dec_divmod`
  (商と剰余を一度に返す。dc の `~` 用)
- べき乗・平方根: `dec_pow`、`dec_sqrt`
- scale 調整・整数化: `dec_rescale`
  (増やす場合はゼロを足し、減らす場合は
  切り捨て)、`dec_to_long` (整数部を切り捨て)
- 文字列変換: `dec_parse`、`dec_format`

## 文字列変換

`dec_parse` は `[_-]? 数字列 [. 数字列]` の形を
基数2–16で読む。数字は `0-9` と `A-F` (値
10–15) で、基数以上でもそのまま使う
(切り詰めをしない自前判断)。基数10では
scale は小数部桁数そのもの。基数が10以外では、
小数部を10進へ直した値の scale を小数部桁数の
4倍とし、そこで切り捨てる (自前判断。
2/4/8/16進では正確)。読んだ文字数を `used` へ
書く。

`dec_format` は基数2–99で書く。整数部がゼロで
scale が正なら先頭ゼロを出さない (例: `.5`)。
小数部は scale 桁をその基数で出し、足りない分は
ゼロ埋め、余りは切り捨てる。基数17以上では
各桁を10進で書き、空白で区切る (自前判断)。
長い数の折り返しはしない。

## 容量・作業領域・重なり

下層 (man bignum) と同じ約束。FILE・malloc・
errno・グローバル可変状態に依存せず、置き場と
作業領域は呼び出し側供給。容量不足は
`BN_CAPACITY` を返し、`need` へ確保すれば
足りる量 (上限) を書き戻し、出力先を壊さない。
出力先と入力の重なりを許す。

## 準拠と割り切り

- POSIX の関数ではない。scale 規則は POSIX bc
  Operations に準拠し、API の形と基数変換の
  細部は自前判断 (上記)
- 設計・実装はクリーンルーム
  (`doc/clean-room.md`)。既存の bc/dc や
  多倍長実装のソースは参照していない
- 下層は man bignum、利用者は man dc。
  `libc/fmt_float.c` の基数 `10^9` の素地を
  核へ寄せる整理は段2の論点として残す
- 対応テストは `test/bignum-test.c`
  (DN-01〜DN-18) と `test/bignum-host.py`
  (BH-01、BH-03)。設計経緯は
  `doc/bignum-inventory.md`
