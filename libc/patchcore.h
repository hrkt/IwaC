/* patchcore.h -- パッチ解析と適用の核
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、更新パッケージの適用やエディタの
 * 部品でも使える形を設計条件にする。patch
 * コマンドは核の利用者であり、副産物として
 * 薄く置く (doc/patch-inventory.md)。
 *
 * 参照仕様: POSIX の patch ユーティリティ仕様
 * (形式の自動判定、hunk の走査と fuzz、逆適用、
 * 作成・削除、終了ステータスの考え方) と、
 * unified / normal 形式および git diff 拡張
 * ヘッダの公開記述。公開仕様を基準に
 * クリーンルームで自作した。BSD 系 patch や
 * GNU patch 等の実装ソースや内部構造の解説は
 * 参照していない。
 *
 * 依存関係 (自前判断): 核は FILE、malloc、errno、
 * ファイルシステム、グローバルな可変状態に
 * 依存しない。patchcore.c はこのヘッダだけを
 * 取り込み、libc の他の関数も呼ばない。解析
 * 結果はパッチ本文へのゼロコピー参照で返し、
 * 適用結果は対象本文とパッチ本文への参照の列で
 * 返す。作業領域と出力の置き場は呼び出し側が
 * 用意する。対象ファイル全体とパッチ全体を
 * メモリに載せる前提である。
 */
#ifndef PATCHCORE_H
#define PATCHCORE_H

#include <stddef.h>
#include <stdint.h>

/* 形式 (自前判断)。段0は unified と normal。
 * context / ed 形式は段1以降・移植側の範囲。 */
#define PATCH_FORMAT_UNIFIED 1
#define PATCH_FORMAT_NORMAL 2

/* パッチ行の種別。対象行・出力行では使わない。 */
#define PATCH_LINE_CONTEXT 0
#define PATCH_LINE_DELETE 1
#define PATCH_LINE_INSERT 2

/* ファイル単位パッチの印。 */
#define PATCH_FILE_CREATE 1
#define PATCH_FILE_DELETE 2
#define PATCH_FILE_MODE_CHANGE 4
#define PATCH_FILE_UNSUPPORTED 8

/* 未対応の理由。黙って無視せず呼び手へ返す。 */
#define PATCH_UNSUPPORTED_NONE 0
#define PATCH_UNSUPPORTED_RENAME 1
#define PATCH_UNSUPPORTED_COPY 2
#define PATCH_UNSUPPORTED_BINARY 3
#define PATCH_UNSUPPORTED_SYMLINK 4
#define PATCH_UNSUPPORTED_QUOTED_PATH 5

/* hunk の結果。 */
#define PATCH_HUNK_PENDING 0
#define PATCH_HUNK_APPLIED 1
#define PATCH_HUNK_REJECTED 2

/* 戻り値の列挙 (自前判断)。errno には寄せない。 */
#define PATCH_OK 0
#define PATCH_BUFFER_TOO_SMALL (-1)
#define PATCH_PARSE_ERROR (-2)
#define PATCH_INVALID_ARGUMENT (-3)

/* 本文へのゼロコピー参照。len はバイト数で、
 * 終端の NUL は含まない。 */
struct patch_span {
    unsigned char *ptr;
    size_t len;
};

/* 1行。text は改行を含まない本文で、
 * has_newline が改行の有無を持つ。改行の有無は
 * 行の同一性に含める (末尾改行なしの往復)。 */
struct patch_line {
    struct patch_span text;
    int has_newline;
    int kind;
};

/* hunk 1つ。old_pos / new_pos は0始まりの
 * 開始位置に正規化したもの (unified で件数0の
 * とき開始行が「直前の行」を指す約束と、normal
 * の追加命令の約束を吸収する)。old_start /
 * new_start はパッチに書かれた元の開始行で、
 * reject の書き出しに使う。first_line /
 * line_count は解析結果の行配列への範囲。
 * status / offset / fuzz は適用で埋まる。 */
struct patch_hunk {
    uint32_t old_start;
    uint32_t old_count;
    uint32_t new_start;
    uint32_t new_count;
    uint32_t old_pos;
    uint32_t new_pos;
    size_t first_line;
    size_t line_count;
    int status;
    int32_t offset;
    int fuzz;
};

/* ファイル単位のパッチ1つ。名前はパッチ本文への
 * 参照で、時刻部分は除く。名前が無い形式
 * (normal) では len が0になる。old_mode /
 * new_mode は git ヘッダ由来で、不明なら0。 */
struct patch_file {
    int format;
    int flags;
    int unsupported;
    struct patch_span old_name;
    struct patch_span new_name;
    uint32_t old_mode;
    uint32_t new_mode;
    size_t first_hunk;
    size_t hunk_count;
};

/* 解析の出力と置き場。置き場が足りない場合は
 * PATCH_BUFFER_TOO_SMALL を返し、各 *_len に
 * 必要件数を入れる。置き場に NULL / 0 を渡して
 * 件数だけ先に取る使い方ができる。
 * error_line は解析エラーの行番号 (1始まり)。 */
struct patch_parse_job {
    struct patch_file *files;
    size_t files_cap;
    size_t files_len;
    struct patch_hunk *hunks;
    size_t hunks_cap;
    size_t hunks_len;
    struct patch_line *lines;
    size_t lines_cap;
    size_t lines_len;
    size_t error_line;
};

/* パッチ本文を解析する。本文の前後の、パッチと
 * して読めない行は読み飛ばす (POSIX の前提)。
 * ただし形式として読み始めた後の壊れは
 * PATCH_PARSE_ERROR にする。rename / copy /
 * binary patch 等の未対応は、該当ファイルに
 * PATCH_FILE_UNSUPPORTED と理由を付けて返し、
 * 解析自体は続ける。 */
int patch_parse(unsigned char *text, size_t len,
    struct patch_parse_job *job);

/* 適用の出力と設定。out は出力行の置き場で、
 * 足りなければ PATCH_BUFFER_TOO_SMALL と
 * 必要件数を返す。reverse は逆適用、max_fuzz は
 * 文脈を落とす上限 (既定の顔は2)。applied /
 * rejected は hunk 数の集計。 */
struct patch_apply_job {
    struct patch_line *out;
    size_t out_cap;
    size_t out_len;
    int reverse;
    int max_fuzz;
    size_t applied;
    size_t rejected;
};

/* 対象行列へ、ファイル単位パッチ1つ分を適用する。
 *
 * 照合は、期待位置 (hunk の開始位置に前 hunk
 * までのずれを加えた所) から近い順に走査し、
 * 同距離では小さい位置を選ぶ決定的規則
 * (自前判断)。fuzz は文脈行だけを両端から
 * 落とし、削除行は常に照合する。落とした文脈は
 * 対象側の行をそのまま残す。合わない hunk は
 * reject として数え、他の hunk の適用は続ける。
 * 出力は、適用できた hunk を反映した全体の
 * 行列である。 */
int patch_apply(struct patch_line *target,
    size_t target_len, struct patch_file *file,
    struct patch_hunk *hunks,
    struct patch_line *lines,
    struct patch_apply_job *job);

#endif
