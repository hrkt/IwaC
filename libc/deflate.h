/* deflate.h -- DEFLATE 伸長と gzip 包みの核
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、将来カーネルや kfs のような OS 層
 * でも使える形を設計条件にする。gunzip / zcat は
 * 核の最初の利用者であり、副産物として薄く置く。
 *
 * 参照仕様: RFC 1951 (DEFLATE) §2、§3.1.1、
 * §3.2.1-§3.2.7、§3.3。RFC 1952 (gzip) §2.1、
 * §2.2、§2.3、§2.3.1、§2.3.1.1、§2.3.1.2、§4。
 * 公開仕様を基準にクリーンルームで自作した。
 * zlib / gzip / BusyBox 等の実装ソースや既存
 * ヘッダは参照していない。RFC 付録のサンプル
 * コードも写していない。
 * 対応テスト: D0-01 から D0-36
 * (doc/compression-design.md)。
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

/* Huffman 表。counts は符号長ごとの記号数、
 * symbols は符号長順・記号順に並べた記号列、
 * first_code / first_index は正準符号の復号用。
 * 中身は核の作業領域で、利用者は触らない。 */
struct deflate_huffman {
    int counts[16];
    int first_code[16];
    int first_index[16];
    int symbols[288];
};

/* raw DEFLATE 伸長の状態。呼び出し側が確保し、
 * window には DEFLATE_WINDOW_SIZE バイトの
 * 辞書窓を渡す。区間単位の伸長では、区間ごとに
 * init し直して独立に伸長できる。辞書を事前に
 * 与える場合は init の直後に dictionary を呼ぶ。 */
struct deflate_inflate {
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

/* gzip 包みの伸長状態。raw の核を内側に持ち、
 * ヘッダ・任意欄・トレーラ・複数メンバーを
 * 状態機械で読む。window の約束は raw と同じ。 */
struct gzip_inflate {
    struct deflate_inflate inflate;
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

/* CRC-32。RFC 1952 §2.3.1 が指す ISO 3309 /
 * ITU-T V.42 の CRC-32。crc は 0 から始め、
 * 分割して更新できる。表を持たずビット単位で
 * 計算する形は、グローバル状態と大きな初期化子
 * を避ける自前判断。 */
uint32_t deflate_crc32(uint32_t crc,
    unsigned char *buf, size_t len);

#endif
