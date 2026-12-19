# deflate(3)

## 名前

deflate_inflate, gzip_inflate, deflate_deflate,
gzip_deflate, deflate_crc32 -
DEFLATE / gzip 伸長・圧縮の核

## 書式

```c
#include <deflate.h>

int deflate_inflate_init(struct deflate_inflate *st,
    unsigned char *window);
int deflate_inflate_dictionary(struct deflate_inflate *st,
    unsigned char *dict, size_t len);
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
int deflate_deflate_init(struct deflate_deflate *st,
    struct deflate_deflate_work *work, int max_chain);
int deflate_deflate_dictionary(
    struct deflate_deflate *st,
    unsigned char *dict, size_t len);
int deflate_deflate(struct deflate_deflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);
int gzip_deflate_init(struct gzip_deflate *st,
    struct deflate_deflate_work *work,
    uint32_t mtime, unsigned char *name,
    int max_chain);
int gzip_deflate(struct gzip_deflate *st,
    unsigned char *in, size_t in_len, int finish,
    size_t *used, unsigned char *out, size_t out_cap,
    size_t *produced);
uint32_t deflate_crc32(uint32_t crc,
    unsigned char *buf, size_t len);
```

## 説明

主成果物はこの核そのものである。libc 相当の
道具として、将来カーネルや kfs のような OS 層
でも使える形を設計条件にしている。
gzip / gunzip / zcat は核の利用者であり
副産物として薄く置く。

核は FILE、malloc、errno、グローバルな
可変状態に依存しない。`libc/deflate.c` は
`deflate.h` だけを取り込み、libc の他の
関数も呼ばない。状態構造体と 32KB の辞書窓
(`DEFLATE_WINDOW_SIZE` バイト) は呼び出し側が
用意し、入力・出力バッファも呼び手が所有する。
圧縮側の作業領域 `struct deflate_deflate_work`
も呼び出し側が用意する。
カーネルへ持ち込むときの置き場所 (共通コード
共有か複製か) は未決の論点として設計メモ
(doc/compression-design.md) に残す。

`deflate_inflate` は raw DEFLATE (RFC 1951) を
伸長する。無圧縮・固定 Huffman・動的 Huffman
の全ブロック形式を受ける。`gzip_inflate` は
gzip 包み (RFC 1952) を読み、任意欄
(FEXTRA / FNAME / FCOMMENT / FHCRC) を
読み飛ばし、複数メンバーの連結を全部伸長し、
CRC32 と ISIZE を照合する。

呼び方はストリーミングで、入力を少しずつ
渡し、出力を少しずつ受け取る。`finish` は
「これ以上入力は来ない」ことの宣言で、
途中で切れた入力を判定するために使う。
`used` には消費した入力バイト数、`produced`
には書いた出力バイト数が返る。

状態構造体は数 KB あるので、小さいスタック
ではなく静的領域や確保した領域に置くこと。

区間単位の伸長ができる。区間ごとに
`deflate_inflate_init` し直せば独立に伸長
でき、前の区間の末尾を辞書として渡す場合は
init の直後に `deflate_inflate_dictionary` を
呼ぶ。

raw DEFLATE では、ビット列の先読みのため
形式の終わりより先のバイトまで消費しうる。
`DEFLATE_STREAM_END` の後に
`deflate_inflate_leftover` で取り戻せる。

`deflate_deflate` は raw DEFLATE を圧縮する
(段1)。固定 Huffman ブロックと、縮まない
ブロックへの無圧縮ブロックの逃げ道だけを
出し、動的 Huffman は段2。入力はブロック分
(`DEFLATE_DEFLATE_BLOCK_SIZE` バイト) 溜まるか
`finish` が宣言されるまで内部に保持され、
出力が出ないことがある。同じ入力と同じ設定
では同じ出力になる (決定的)。

圧縮率の調整点は `deflate.h` の定数と設定
構造体に集めてある。ブロックの大きさ
(`DEFLATE_DEFLATE_BLOCK_SIZE`)、ハッシュ表の
大きさ (`DEFLATE_DEFLATE_HASH_BITS`)、一致探索
で辿る候補の上限 (init の `max_chain`、既定
`DEFLATE_DEFLATE_MAX_CHAIN`) が調整点で、
段1では圧縮率を追い込んでいない。実測は
`test/deflate-measure.py` で、題材の固定方法と
合わせて設計メモに残す。

`gzip_deflate` は gzip 包みを書く。ヘッダの
元ファイル名と時刻は init で渡されたものを
そのまま書き、渡されなければ名前なし・
時刻 0 になる。名前の文字列はストリームが
終わるまで呼び出し側が保持すること。

区間単位の圧縮ができる。区間ごとに
`deflate_deflate_init` し直して `finish` を
真にして閉じれば独立したストリームになり、
前の区間の末尾を辞書として渡す場合は init の
直後に `deflate_deflate_dictionary` を呼ぶ
(伸長側にも同じ辞書を渡す)。

`deflate_crc32` は RFC 1952 が指す CRC-32。
`crc` は 0 から始め、分割して更新できる。

## 戻り値

- `DEFLATE_NEED_INPUT`: 入力を使い切り、
  続きが要る。出力が返る場合もある
- `DEFLATE_OUTPUT_FULL`: 出力先に空きが無い
- `DEFLATE_STREAM_END`: 終わりまで読み切った。
  gzip では `finish` を真にして呼び、余分な
  バイトが無いことを確かめた時点
- `DEFLATE_FORMAT_ERROR`: 仕様に反する入力
- `DEFLATE_CHECKSUM_ERROR`: CRC32 / ISIZE /
  FHCRC の不一致
- `DEFLATE_TRUNCATED`: `finish` を真にしたのに
  入力が途中で切れている
- `DEFLATE_INVALID_ARGUMENT`: 呼び出し側の
  約束違反

エラーは状態に残り、以後の呼び出しでも
同じ値が返る。初期化関数は成功で 0 を返す。

## 準拠と割り切り

POSIX の関数ではない。参照仕様は RFC 1951
(DEFLATE) と RFC 1952 (gzip) で、公開仕様を
基準にクリーンルームで自作した。zlib 互換の
顔は作っていない。

割り切り:

- 圧縮は段1まで (固定 Huffman)。動的
  Huffman と圧縮レベルは段2
- zlib 形式 (RFC 1950) の包みは見送り。
  核の上に薄く載る形で段2に回す
- CRC32 / ISIZE / FHCRC の照合は、RFC の
  最低限より厳しい自前判断。壊れた入力を
  黙って通さないため
- 末尾の余分なバイトはエラーにする
- CRC32 は表を持たずビット単位で計算する。
  速度が問題になったら実測してから変える
