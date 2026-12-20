# mbrtowc

マルチバイト文字とワイド文字の相互変換。

## 書式

```c
#include <wchar.h>

size_t mbrtowc(wchar_t *pwc, char *s, size_t n,
               mbstate_t *ps);
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
int mblen(char *s, size_t n);
int mbtowc(wchar_t *pwc, char *s, size_t n);
int wctomb(char *s, wchar_t wc);
size_t mbsrtowcs(wchar_t *dst, char **src, size_t len,
                mbstate_t *ps);
size_t wcsrtombs(char *dst, wchar_t **src, size_t len,
                 mbstate_t *ps);
size_t mbstowcs(wchar_t *dst, char *src, size_t n);
size_t wcstombs(char *dst, wchar_t *src, size_t n);
int mbsinit(mbstate_t *ps);
```

## 説明

変換は現在の LC_CTYPE に従う (man setlocale)。
C ロケールでは US-ASCII、C.UTF-8 では UTF-8
(RFC 3629) で、ワイド文字は Unicode
コードポイントそのもの。`MB_CUR_MAX` は現在の
ロケールで1文字の最大バイト数 (C で1、
C.UTF-8 で4)。

`mbrtowc` は `s` の先頭の1文字を復号し、
消費したバイト数を返す。ヌル文字では0を返す。

- 不完全な列 (正しい接頭辞だがバイトが
  足りない) では `(size_t)-2` を返し、
  `ps` に途中経過を保持する。続きのバイトを
  渡せば再開できる。`ps` が NULL なら内部の
  状態を使う。`s` が NULL なら状態を初期化
  して0を返す。
- 不正な列では `(size_t)-1` を返し、errno に
  EILSEQ を入れる。冗長符号化 (overlong)、
  サロゲート U+D800〜U+DFFF、U+10FFFF 超え、
  継続バイト単独は不正。C ロケールでは
  128以上のバイトが不正になる。

`wcrtomb` は逆変換で、書いたバイト数を返す。
範囲外のワイド文字 (負数、サロゲート、
U+10FFFF 超え、C ロケールで128以上) では
`(size_t)-1` / EILSEQ。`s` が NULL なら状態を
初期化して1を返す。

`mblen` / `mbtowc` / `wctomb` は状態なし版。
不完全な列は mbtowc では -1 / EILSEQ になる。

`mbsrtowcs` / `wcsrtombs` は文字列全体の変換で、
変換した文字数 (終端のヌルを除く) を返す。
不正な列では `(size_t)-1` / EILSEQ で、`*src` は
止まった位置を指す。`mbstowcs` / `wcstombs` は
その状態なし版。

`mbsinit` は状態が初期状態なら非0を返す。
`mbstate_t` はゼロで初期化すれば初期状態に
なる。

## POSIX 準拠と割り切り

- 形と戻り値は ISO C / POSIX に沿う。
- 状態を跨いだ再開で mbrtowc が返すのは、
  その呼び出しで消費したバイト数だけ。
- 復号・符号化は U+0000〜U+10FFFF の全17面
  (絵文字のある1面、漢字拡張のある2面を含む)
  をカバーする。サロゲートと U+10FFFF 超えは
  不正。
- 結合文字や書記素クラスタは数え分けない
  (1コードポイント = 1文字)。ZWJ 結合絵文字や
  異体字セレクタも構成符号位置の個数だけ数える。

## 関連

- setlocale (man setlocale)
- iswspace (man iswspace)
