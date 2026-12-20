/* tarcore.h -- tar 形式の読み書きの核
 *
 * 主成果物はこの核そのものである。libc 相当の
 * 道具として、将来カーネルや kfs のような OS 層
 * でも使える形を設計条件にする。tar コマンドは
 * 核の利用者であり、副産物として薄く置く
 * (doc/tar-inventory.md)。
 *
 * 参照仕様: POSIX (Open Group Base
 * Specifications Issue 8) の pax ユーティリティ
 * 仕様にある ustar Interchange Format と pax
 * Interchange Format (拡張ヘッダ typeflag
 * 'x' / 'g'、キーワードレコードの形)、
 * <tar.h> の typeflag 定数。GNU 形式の長い
 * 名前 (typeflag 'L' / 'K') と base-256 数値は
 * 公開記述の範囲で読む側だけ受ける。現在の
 * POSIX に tar ユーティリティ自体の仕様は無く、
 * コマンドの顔は歴史的な慣習として扱う。
 * 公開仕様を基準にクリーンルームで自作した。
 * BSD 系 tar、GNU tar、libarchive 等の実装
 * ソースや内部構造の解説は参照していない。
 * 対応テスト: T0-01 から T0-24
 * (test/tarcore-test.c)。
 *
 * 依存関係 (自前判断): 核は FILE、malloc、
 * errno、ファイルシステム、グローバルな可変
 * 状態に依存しない。tarcore.c はこのヘッダ
 * だけを取り込み、libc の他の関数も呼ばない。
 * 状態構造体と名前・リンク名のバッファは
 * 呼び出し側が用意し、入出力バッファも
 * 呼び手が所有する。512 バイトブロック単位の
 * ストリーミングで、アーカイブ全体もメンバー
 * 全体もメモリに載せない。
 *
 * 圧縮との組み方 (自前判断): 核は圧縮の概念を
 * 持たない。tar.gz は、tar 核の出力を gzip
 * 圧縮核 (deflate.h) の入力へ、gzip 伸長核の
 * 出力を tar 核の入力へ、呼び出し側の配管で
 * 直接つないで組む。外部の gzip プロセスを
 * パイプで呼ぶ形ではなく、ライブラリの中で
 * 直接つなぐ BSD 系の位置づけである。
 */
#ifndef TARCORE_H
#define TARCORE_H

#include <stddef.h>
#include <stdint.h>

/* ustar の論理レコードの大きさ (POSIX pax
 * 仕様、ustar Interchange Format)。 */
#define TAR_BLOCK_SIZE 512

/* 戻り値の列挙 (自前判断)。errno には寄せない。
 * OK: 書き側のヘッダ受付の成功。
 * NEED_INPUT: 渡された入力を使い切り、続きが
 *   要る (読み側)。書き側では、メンバーの
 *   データがまだ足りない。
 * OUTPUT_FULL: 出力先に空きが無く進めない。
 * HEADER: メンバーのヘッダを読んだ。member と
 *   名前・リンク名バッファが有効になる。
 * DATA: メンバーのデータを produced バイト
 *   出力へ写した。
 * MEMBER_END: メンバーのデータと 512 バイト
 *   境界へのゼロ埋めまで終わった。
 * STREAM_END: 終端のゼロブロック2つを読んだ
 *   (読み側)、または書き終えた (書き側)。
 * FORMAT_ERROR: 仕様に反する入力・値。
 * CHECKSUM_ERROR: ヘッダのチェックサム不一致。
 * TRUNCATED: finish を真にしたのに入力が
 *   途中で切れている。
 * INVALID_ARGUMENT: 呼び出し側の約束違反。
 * NAME_TOO_LONG: ustar の name / prefix /
 *   linkname に収まらない (書き側)。
 * VALUE_TOO_LARGE: 八進欄に収まらない数値
 *   (書き側)。 */
#define TAR_OK 0
#define TAR_NEED_INPUT 1
#define TAR_OUTPUT_FULL 2
#define TAR_HEADER 3
#define TAR_DATA 4
#define TAR_MEMBER_END 5
#define TAR_STREAM_END 6
#define TAR_FORMAT_ERROR (-1)
#define TAR_CHECKSUM_ERROR (-2)
#define TAR_TRUNCATED (-3)
#define TAR_INVALID_ARGUMENT (-4)
#define TAR_NAME_TOO_LONG (-5)
#define TAR_VALUE_TOO_LARGE (-6)

/* typeflag の値 (POSIX <tar.h> と pax 仕様。
 * 'L' / 'K' は GNU 形式の公開記述)。
 * 読み側では '\0' を TAR_TYPE_REGULAR に
 * 正規化して返す。'x' / 'g' / 'L' / 'K' は
 * 核の中で次のメンバーへ適用してから返す
 * ため、HEADER としては現れない。 */
#define TAR_TYPE_REGULAR '0'
#define TAR_TYPE_HARDLINK '1'
#define TAR_TYPE_SYMLINK '2'
#define TAR_TYPE_CHARDEV '3'
#define TAR_TYPE_BLOCKDEV '4'
#define TAR_TYPE_DIRECTORY '5'
#define TAR_TYPE_FIFO '6'
#define TAR_TYPE_RESERVED '7'
#define TAR_TYPE_PAX_EXTENDED 'x'
#define TAR_TYPE_PAX_GLOBAL 'g'
#define TAR_TYPE_GNU_LONGNAME 'L'
#define TAR_TYPE_GNU_LONGLINK 'K'

/* member.num[TAR_MEMBER_FLAGS] の印 (自前判断)。
 * NAME_TRUNCATED / LINK_TRUNCATED: 名前・
 *   リンク名が呼び出し側バッファに収まらず、
 *   バッファには切り詰めた分だけが入る。
 *   len は本来の長さを持つ。
 *   黙って切り捨てた名前で展開しないよう、
 *   呼び手はこの印を見て判断すること。
 * UNKNOWN_TYPE: 知らない typeflag。POSIX の
 *   規定どおり size 分のデータを持つものと
 *   して読み飛ばせる形で返す。 */
#define TAR_MEMBER_NAME_TRUNCATED 1
#define TAR_MEMBER_LINK_TRUNCATED 2
#define TAR_MEMBER_UNKNOWN_TYPE 4
#define TAR_MEMBER_NAME_LEN 2
#define TAR_MEMBER_LINK_LEN 3
#define TAR_MEMBER_MODE 0
#define TAR_MEMBER_UID 1
#define TAR_MEMBER_GID 2
#define TAR_MEMBER_TYPEFLAG 3
#define TAR_MEMBER_FLAGS 4
#define TAR_MEMBER_SIZE 0
#define TAR_MEMBER_MTIME 1

/* メンバー1つのヘッダ情報。名前とリンク名は
 * ここには入らず、読み側では init で渡した
 * バッファへ、書き側では tar_write_header の
 * 引数で渡す (自前判断。pax の path は長さ
 * 無制限のため、容量は呼び手が決める)。
 * num64[TAR_MEMBER_NAME_LEN] /
 * num64[TAR_MEMBER_LINK_LEN] は NUL 終端を含まない
 * 本来の長さ。mtime は秒で、負の値も読める
 * (base-256 / pax)。pax の mtime 小数部は
 * 読んで捨てる。uname / gname と devmajor /
 * devminor は段0では保持せず、書き側では
 * 空・0で書く (所有者名とデバイスの復元は
 * 範囲外のため。自前判断)。size はデータの
 * バイト数で、通常ファイル以外では原則0。
 * num64 は size / mtime / 名前長 / リンク名長、
 * num は mode / uid / gid / typeflag / flags
 * を添字で持つ (構造体メンバの合計上限に
 * 当たらないため)。 */
struct tar_member {
    uint64_t num64[4];
    uint32_t num[5];
};

/* 読み側・書き側の状態。呼び出し側が確保し、
 * 名前とリンク名のバッファを init で渡す。
 * 中身は不透明で、呼び出し側は確保だけして
 * 触らない (deflate.h と同じ形。読み書きで
 * 同じ大きさの不透明領域を共用するのは、
 * IwaC の構造体メンバ総数の上限に当たらない
 * ためでもある)。 */
struct tar_state {
    uint64_t opaque[1024];
};
typedef struct tar_state tar_reader;
typedef struct tar_state tar_writer;

/* 読み側を初期化する。name_buf / link_buf は
 * 容量 name_cap / link_cap (NUL 終端の分を
 * 含む) のバッファで、HEADER のたびに名前と
 * リンク名が NUL 終端で入る。収まらない
 * 場合は切り詰めて印を付ける (上記)。
 * バッファはストリームの間、呼び手が保持する。 */
int tar_read_init(tar_reader *st,
    unsigned char *name_buf, size_t name_cap,
    unsigned char *link_buf, size_t link_cap);

/* tar_read の結果の置き場 (自前判断。引数の
 * 数を抑える形でもある)。 */
#define TAR_JOB_USED 0
#define TAR_JOB_PRODUCED 1

struct tar_read_job {
    size_t io[2];
    struct tar_member member;
};

/* 入力を少しずつ渡し、イベントを1つずつ
 * 受け取る。finish は「これ以上入力は来ない」
 * ことの宣言で、途中で切れた入力を TRUNCATED
 * と判定するために使う。job->io[TAR_JOB_USED] には消費した
 * 入力バイト数、job->io[TAR_JOB_PRODUCED] には DATA で
 * 写したバイト数、HEADER では job->member に
 * ヘッダ情報が入る。HEADER / MEMBER_END /
 * STREAM_END のときは入力が残ることがある。
 *
 * HEADER の後、データは DATA で out へ写る。
 * out_cap が0の呼び出しではデータを捨てて
 * 読み飛ばす (一覧や、展開しないメンバーの
 * 読み飛ばし用)。データが終わると
 * MEMBER_END を返し、次の HEADER へ進む。
 * 終端のゼロブロック2つで STREAM_END を返し、
 * その先の入力は消費しない (ブロッキングの
 * ゼロ埋めの確認は呼び手の判断)。
 *
 * pax 拡張 ('x' / 'g') と GNU 長い名前
 * ('L' / 'K') は核の中で読み、次のメンバーへ
 * 適用する。'g' の値は以降の全メンバーへ、
 * 'x' の値は次のメンバーだけへ効く。
 * 適用するキーワードは path / linkpath /
 * size / mtime / uid / gid。
 * それ以外は読み飛ばす (自前判断)。 */
int tar_read(tar_reader *st,
    unsigned char *in, size_t in_len, int finish,
    unsigned char *out, size_t out_cap,
    struct tar_read_job *job);

/* 書き側を初期化する。block_size は物理
 * ブロッキングの大きさで、512 の倍数か0。
 * 0なら終端はゼロブロック2つ (1024 バイト)
 * だけ、指定があれば終端でその倍数まで
 * ゼロで埋める (自前判断。歴史的な既定は
 * 10240)。書きは ustar のみで、pax 拡張
 * ヘッダや base-256 は書かない。 */
int tar_write_init(tar_writer *st,
    size_t block_size);

/* メンバーのヘッダを受け付ける。name /
 * link は長さ付きで、NUL 終端は要らない。
 * member の len / flags は
 * 見ない。名前は 100 文字までそのまま、
 * それを超えれば '/' の位置で prefix
 * (155 文字まで) と name に分ける。分けられ
 * なければ TAR_NAME_TOO_LONG。リンク名は
 * 100 文字まで。数値が八進欄に収まらなければ
 * TAR_VALUE_TOO_LARGE。時刻や所有者は渡された
 * 値をそのまま書く (決定的。自前判断)。
 * 受け付けた後は tar_write_data でヘッダと
 * データとゼロ埋めを出す。 */
int tar_write_header(tar_writer *st,
    struct tar_member *member,
    unsigned char *name, size_t name_len,
    unsigned char *link, size_t link_len);

/* ヘッダ・データ・ゼロ埋めを少しずつ出す。
 * in はメンバーのデータで、member.size
 * バイトちょうど渡すこと。used / produced は
 * 消費・生成バイト数。データとゼロ埋めが
 * 終わると TAR_MEMBER_END を返す。size が0の
 * メンバーでは in_len 0 で呼ぶ。出力先に
 * 空きが無ければ TAR_OUTPUT_FULL、データが
 * まだ足りなければ TAR_NEED_INPUT。 */
int tar_write_data(tar_writer *st,
    unsigned char *in, size_t in_len,
    size_t *used, unsigned char *out,
    size_t out_cap, size_t *produced);

/* 終端のゼロブロック (とブロッキングの
 * ゼロ埋め) を少しずつ出す。書き終えると
 * TAR_STREAM_END。メンバーの途中では呼べない。 */
int tar_write_finish(tar_writer *st,
    unsigned char *out, size_t out_cap,
    size_t *produced);

#endif
