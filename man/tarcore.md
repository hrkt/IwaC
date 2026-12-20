# tarcore(3)

## 名前

tarcore - tar 形式の読み書きの核

## 書式

```
#include <tarcore.h>

int tar_read_init(tar_reader *st,
    unsigned char *name_buf, size_t name_cap,
    unsigned char *link_buf, size_t link_cap);
int tar_read(tar_reader *st,
    unsigned char *in, size_t in_len, int finish,
    unsigned char *out, size_t out_cap,
    struct tar_read_job *job);

int tar_write_init(tar_writer *st,
    size_t block_size);
int tar_write_header(tar_writer *st,
    struct tar_member *member,
    unsigned char *name, size_t name_len,
    unsigned char *link, size_t link_len);
int tar_write_data(tar_writer *st,
    unsigned char *in, size_t in_len,
    size_t *used, unsigned char *out,
    size_t out_cap, size_t *produced);
int tar_write_finish(tar_writer *st,
    unsigned char *out, size_t out_cap,
    size_t *produced);
```

構造体の詳細は `libc/tarcore.h` を参照。

## 説明

tar アーカイブを 512 バイトブロック単位の
ストリーミングで読み書きする。アーカイブ
全体もメンバー全体もメモリに載せない。

主成果物はこの核そのものである。libc 相当の
道具として、OS 層 (カーネルや kfs) でも
使える形を設計条件にする。tar コマンド
(man tar) は核の利用者であり副産物。

参照仕様は POSIX pax ユーティリティ仕様の
ustar Interchange Format と pax Interchange
Format、`<tar.h>` の typeflag 定数で、
クリーンルームで自作した。既存 tar 実装の
ソースは参照していない。

書きは ustar のみ。名前は 100 文字まで
そのまま、それを超えれば `/` の位置で
prefix (155 文字まで) と name に分ける。
分けられなければ `TAR_NAME_TOO_LONG` を返し、
黙って切り捨てない。数値は八進欄に収まる
範囲だけ書き、収まらなければ
`TAR_VALUE_TOO_LARGE`。

読みは ustar に加えて、pax 拡張ヘッダ
(typeflag `x` / `g` の path / linkpath /
size / mtime / uid / gid)、GNU 形式の
長い名前 (typeflag `L` / `K`)、base-256
数値、magic 無しの旧形式、符号付き
チェックサムも受ける。付加情報は核の中で
次のメンバーへ適用してから返す。未知の
typeflag は印を付けて返し、size 分の
データとして読み飛ばせる。

tar.gz は、tar 核の出力を gzip 圧縮核
(man deflate) の入力へ、gzip 伸長核の
出力を tar 核の入力へ、呼び出し側の配管で
直接つないで組む。外部の gzip プロセスを
パイプで呼ぶ形ではなく、ライブラリの中で
直接つなぐ BSD 系の位置づけである。核自体は
圧縮の概念を持たない。

## 作業領域と所有権

核は FILE、malloc、errno、ファイルシステム、
グローバルな可変状態に依存しない。状態
(`tar_reader` / `tar_writer`) と名前・
リンク名のバッファ、入出力バッファは
呼び出し側が用意する。名前がバッファに
収まらない場合は切り詰めて印
(`TAR_MEMBER_NAME_TRUNCATED`) を付け、
本来の長さを返す。名前バッファの内容は
次の `tar_read` 呼び出しまで有効。

`tar_read` はイベントを1つずつ返す:
`TAR_HEADER` (メンバー開始)、`TAR_DATA`
(データの刻み)、`TAR_MEMBER_END`、
`TAR_STREAM_END` (終端ゼロブロック2つ)、
`TAR_NEED_INPUT`。出力先の容量が0の
呼び出しではデータを捨てて読み飛ばす。
終端の後ろの入力は消費しない。

`tar_write_header` でヘッダを受け付け、
`tar_write_data` でヘッダ・データ・
ゼロ埋めを少しずつ出し、`TAR_MEMBER_END`
で1メンバーが終わる。`tar_write_finish` は
終端ゼロブロックと、ブロッキング指定が
あればその倍数までのゼロ埋めを出す。
同じメンバー列からは同じバイト列が出る
(決定的)。

## 戻り値

- `TAR_OK` 成功 (書き側のヘッダ受付)
- `TAR_NEED_INPUT` 入力の続きが要る
- `TAR_OUTPUT_FULL` 出力先に空きが無い
- `TAR_HEADER` / `TAR_DATA` /
  `TAR_MEMBER_END` / `TAR_STREAM_END`
  読み側のイベント
- `TAR_FORMAT_ERROR` 形式の壊れ
- `TAR_CHECKSUM_ERROR` チェックサム不一致
- `TAR_TRUNCATED` 入力が途中で切れている
- `TAR_INVALID_ARGUMENT` 約束違反
- `TAR_NAME_TOO_LONG` ustar に収まらない名前
- `TAR_VALUE_TOO_LARGE` 八進欄に収まらない数値

## 準拠と割り切り

POSIX の関数ではない。libc 相当の自作の
道具として置く。形式は POSIX pax 仕様の
ustar / pax Interchange Format に準拠する
範囲で読み書きする。割り切りは次のとおり。

- 書きは ustar のみ。pax 拡張ヘッダと
  base-256 は書かない (段1以降の論点)
- uname / gname と devmajor / devminor は
  保持せず、書き側では空・0で書く
- pax の mtime 小数部は読んで捨てる
  (秒まで保持)
- pax の適用キーワードは path / linkpath /
  size / mtime / uid / gid のみ。それ以外は
  読み飛ばす
- `<tar.h>` の定数ヘッダは別に置かず、
  定数は `tarcore.h` に含める

対応テストは test/tarcore-test.c (核単体、
T0-01 から T0-24) と test/tar-host.py
(ホスト tar との相互運用) で、設計の
経緯は doc/tar-inventory.md にある。
