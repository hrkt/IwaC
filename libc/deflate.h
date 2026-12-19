/* deflate.h -- DEFLATE 伸長・圧縮と gzip 包みの核
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、将来カーネルや kfs のような OS 層
 * でも使える形を設計条件にする。gzip / gunzip /
 * zcat は核の利用者であり、副産物として薄く置く。
 *
 * 参照仕様: RFC 1951 (DEFLATE) §2、§3.1.1、
 * §3.2.1-§3.2.7、§3.3。RFC 1952 (gzip) §2.1、
 * §2.2、§2.3、§2.3.1、§2.3.1.1、§2.3.1.2、§4。
 * 公開仕様を基準にクリーンルームで自作した。
 * zlib / gzip / BusyBox 等の実装ソースや既存
 * ヘッダは参照していない。RFC 付録のサンプル
 * コードも写していない。
 * 対応テスト: D0-01 から D0-36、D1-01 から
 * D1-18 (doc/compression-design.md)。
 *
 * 依存関係 (自前判断): 核は FILE、malloc、errno、
 * グローバルな可変状態に依存しない。deflate.c は
 * このヘッダだけを取り込み、libc の他の関数も
 * 呼ばない。状態構造体と 32KB の辞書窓は呼び
 * 出し側が用意し、入力・出力バッファも呼び手が
 * 所有する。カーネルへ持ち込むときの置き場所
 * (共通コード共有か複製か) は未決の論点として
 * 設計メモに残す。
 */
#ifndef DEFLATE_H
#define DEFLATE_H

#include <stddef.h>
#include <stdint.h>

/* RFC 1951 §2: 後方参照の距離は最大 32,768 */
#define DEFLATE_WINDOW_SIZE 32768

/* 圧縮側の調整点 (自前判断)。圧縮率は段1では
 * 追い込まず、後からチューニングできるよう
 * 調整点をここへ集める。
 * BLOCK_SIZE: 一度に溜めて 1 ブロックとして
 *   符号化する入力の大きさ。stored ブロックの
 *   上限 65,535 (RFC 1951 §3.2.4) 以下に置く。
 * HASH_BITS: 3 バイト列を引くハッシュ表の
 *   大きさ (2 の HASH_BITS 乗)。
 * MAX_CHAIN: 一致探索で辿る候補の数の既定値。
 *   設定構造体で呼び出しごとに変えられる。 */
#define DEFLATE_DEFLATE_BLOCK_SIZE 16384
#define DEFLATE_DEFLATE_HASH_BITS 13
#define DEFLATE_DEFLATE_HASH_SIZE \
    (1 << DEFLATE_DEFLATE_HASH_BITS)
#define DEFLATE_DEFLATE_MAX_CHAIN 32

/* 戻り値の列挙 (自前判断)。errno には寄せない。
 * NEED_INPUT: 渡された入力を使い切り、続きが要る。
 *   produced が 0 でなくても返りうる。
 * OUTPUT_FULL: 出力先に空きが無く進めない。
 * STREAM_END: 形式の終わりまで読み切った。
 *   raw DEFLATE では BFINAL ブロックの終端符号を
 *   読んだ時点。gzip では finish を真にして呼び、
 *   最後のメンバーのトレーラまで読み、余分な
 *   バイトが無いことを確かめた時点。
 * FORMAT_ERROR: 仕様に反する入力。
 * CHECKSUM_ERROR: CRC32 / ISIZE / FHCRC 不一致。
 * TRUNCATED: finish を真にしたのに入力が途中で
 *   切れている。
 * INVALID_ARGUMENT: 呼び出し側の約束違反。 */
#define DEFLATE_NEED_INPUT 1
#define DEFLATE_OUTPUT_FULL 2
#define DEFLATE_STREAM_END 3
#define DEFLATE_FORMAT_ERROR (-1)
#define DEFLATE_CHECKSUM_ERROR (-2)
#define DEFLATE_TRUNCATED (-3)
#define DEFLATE_INVALID_ARGUMENT (-4)

/* raw DEFLATE 伸長の状態。呼び出し側が確保し、
 * window には DEFLATE_WINDOW_SIZE バイトの
 * 辞書窓を渡す。区間単位の伸長では、区間ごとに
 * init し直して独立に伸長できる。辞書を事前に
 * 与える場合は init の直後に dictionary を呼ぶ。
 * 中身は不透明で、呼び出し側は確保だけして
 * 触らない。IwaC の構造体メンバ総数の上限に
 * 当たらないための形でもある (実測)。 */
struct deflate_inflate {
    uint64_t opaque[2048];
};

/* gzip 包みの伸長状態。raw の核を内側に持ち、
 * ヘッダ・任意欄・トレーラ・複数メンバーを
 * 状態機械で読む。window の約束は raw と同じ。
 * 中身は不透明。 */
struct gzip_inflate {
    uint64_t opaque[2048];
};

/* 圧縮側の作業領域。呼び出し側が確保して渡す。
 * 大きいので小さいスタックには置かないこと。
 * 中身は不透明で、利用者は触らない (IwaC の
 * 構造体メンバ総数の上限に当たらないための形
 * でもある。実測)。大きさは入力ブロック、
 * 32KB の履歴、記号列、一致探索の表の合計。 */
struct deflate_deflate_work {
    uint64_t opaque[26624];
};

/* raw DEFLATE 圧縮の状態。固定 Huffman
 * ブロック (RFC 1951 §3.2.6) と、縮まない
 * ブロックへの無圧縮ブロック (§3.2.4) の
 * 逃げ道を持つ。動的 Huffman は段2。
 * 中身は不透明で、呼び出し側は確保だけして
 * 触らない。IwaC の構造体メンバ総数の上限に
 * 当たらないための形でもある (実測)。 */
struct deflate_deflate {
    uint64_t opaque[32];
};

/* gzip 包みの圧縮状態。raw の核を内側に持ち、
 * ヘッダとトレーラを状態機械で書く。中身は
 * 不透明で、呼び出し側は確保だけする。 */
struct gzip_deflate {
    uint64_t opaque[48];
};

int deflate_inflate_init(struct deflate_inflate *st,
    unsigned char *window);
int deflate_inflate_dictionary(struct deflate_inflate *st,
    unsigned char *dict, size_t len);

/* 入力を少しずつ渡し、出力を少しずつ受け取る。
 * finish は「これ以上入力は来ない」ことの宣言で、
 * 途中で切れた入力を TRUNCATED と判定するために
 * 使う。used には消費した入力バイト数、produced
 * には書いた出力バイト数を返す。入力はビット列の
 * 先読みのため、形式の終わりより先のバイトまで
 * 消費しうる。その分は STREAM_END の後に
 * deflate_inflate_leftover で取り戻せる。 */
int deflate_inflate(struct deflate_inflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);
size_t deflate_inflate_leftover(struct deflate_inflate *st,
    unsigned char *out, size_t cap);

int gzip_inflate_init(struct gzip_inflate *st,
    unsigned char *window);
int gzip_inflate(struct gzip_inflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);

/* max_chain は一致探索で辿る候補の上限で、
 * 0 なら DEFLATE_DEFLATE_MAX_CHAIN。大きいほど
 * 遅く、圧縮率は良くなる方向の調整点。 */
int deflate_deflate_init(struct deflate_deflate *st,
    struct deflate_deflate_work *work, int max_chain);
int deflate_deflate_dictionary(struct deflate_deflate *st,
    unsigned char *dict, size_t len);

/* 入力を少しずつ渡し、出力を少しずつ受け取る。
 * finish は「これ以上入力は来ない」ことの宣言で、
 * 最後のブロックに BFINAL を付けて閉じるために
 * 使う。finish を真にしない間、ブロック分
 * (DEFLATE_DEFLATE_BLOCK_SIZE) 溜まるまで入力は
 * 内部に保持され、出力は出ないことがある。
 * 区間単位の圧縮では、区間ごとに init し直して
 * finish を真にして閉じれば独立したストリーム
 * になる。同じ入力と同じ設定では同じ出力になる
 * (決定的。自前判断)。 */
int deflate_deflate(struct deflate_deflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);

/* mtime と name はヘッダに入れる元ファイルの
 * 更新時刻と名前 (NULL なら名前なし)。名前の
 * 文字列はストリームが終わるまで呼び出し側が
 * 保持する。入れるかどうかは呼び手の判断で、
 * 核は渡されたものをそのまま書く (自前判断)。 */
int gzip_deflate_init(struct gzip_deflate *st,
    struct deflate_deflate_work *work,
    uint32_t mtime, unsigned char *name,
    int max_chain);
int gzip_deflate(struct gzip_deflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);

/* CRC-32。RFC 1952 §2.3.1 が指す ISO 3309 /
 * ITU-T V.42 の CRC-32。crc は 0 から始め、
 * 分割して更新できる。表を持たずビット単位で
 * 計算する形は、グローバル状態と大きな初期化子
 * を避ける自前判断。 */
uint32_t deflate_crc32(uint32_t crc,
    unsigned char *buf, size_t len);

#endif
