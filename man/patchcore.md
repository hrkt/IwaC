# patchcore(3)

## 名前

patchcore - パッチの解析と適用の核

## 書式

```
#include <patchcore.h>

int patch_parse(unsigned char *text, size_t len,
    struct patch_parse_job *job);

int patch_apply(struct patch_line *target,
    size_t target_len, struct patch_file *file,
    struct patch_hunk *hunks,
    struct patch_line *lines,
    struct patch_apply_job *job);
```

構造体の詳細は `libc/patchcore.h` を参照。

## 説明

パッチ本文を、ファイル単位のパッチと hunk の
列へ解析し (`patch_parse`)、対象の行列へ
適用する (`patch_apply`)。解析結果はパッチ
本文へのゼロコピー参照で返り、適用結果は対象
本文とパッチ本文への参照の行列で返る。

主成果物はこの核そのものである。libc 相当の
道具として、更新パッケージの適用やエディタの
部品、OS 層でも使える形を設計条件にする。
patch コマンド (man patch) は核の利用者で
あり副産物。

参照仕様は POSIX の patch ユーティリティ仕様
と、unified / normal 形式および git diff
拡張ヘッダの公開記述で、クリーンルームで
自作した。既存 patch の実装ソースは参照して
いない。

段0の形式は unified と normal。git 拡張
ヘッダは読み飛ばしと作成・削除判定まで受け、
rename / copy / binary patch / symlink /
引用パスは未対応として、ファイル単位パッチに
印と理由を付けて返す (黙って無視しない)。
context / ed 形式は段1以降・移植側の範囲。

照合は、期待位置から近い順に走査し、同距離
では小さい位置を選ぶ決定的規則 (自前判断)。
fuzz は文脈行だけを両端から落とし、削除行は
常に照合する。落とした文脈は対象側の行を
そのまま残す。合わない hunk は reject として
数え、他の hunk の適用は続ける。hunk ごとに
結果・offset・fuzz が残る。

## 作業領域と所有権

核は FILE、malloc、errno、ファイルシステム、
グローバルな可変状態に依存しない。解析結果の
置き場 (ファイル・hunk・行の配列) と適用結果の
置き場は呼び出し側が用意する。置き場に
NULL / 0 を渡して必要件数だけ先に取る使い方が
できる。対象ファイル全体とパッチ全体をメモリに
載せる前提である。

## 戻り値

- `PATCH_OK` 成功
- `PATCH_BUFFER_TOO_SMALL` 置き場不足
  (必要件数が job に入る)
- `PATCH_PARSE_ERROR` 形式の壊れ
  (`error_line` に行番号)
- `PATCH_INVALID_ARGUMENT` 約束違反

## 準拠と割り切り

POSIX の関数ではない。libc 相当の自作の道具
として置く。対応テストは test/patchcore-test.c
(核単体) と test/patch-host.py (ホスト diff /
git diff との相互運用) で、ケースの根拠は
doc/patch-inventory.md にある。
