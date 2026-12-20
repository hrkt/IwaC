# iswspace

ワイド文字の分類と大小変換。

## 書式

```c
#include <wctype.h>

int iswalnum(wint_t wc);
int iswalpha(wint_t wc);
int iswblank(wint_t wc);
int iswcntrl(wint_t wc);
int iswdigit(wint_t wc);
int iswgraph(wint_t wc);
int iswlower(wint_t wc);
int iswprint(wint_t wc);
int iswpunct(wint_t wc);
int iswspace(wint_t wc);
int iswupper(wint_t wc);
int iswxdigit(wint_t wc);
wint_t towlower(wint_t wc);
wint_t towupper(wint_t wc);
wctype_t wctype(char *name);
int iswctype(wint_t wc, wctype_t desc);
wctrans_t wctrans(char *name);
wint_t towctrans(wint_t wc, wctrans_t desc);
```

## 説明

分類は現在の LC_CTYPE に従う (man setlocale)。
C ロケールでは ASCII の範囲だけが分類に入り、
128以上のワイド文字はどの分類にも入らない。

C.UTF-8 ロケールでは、範囲表で分類する。

- `iswspace`: ASCII の空白類に加え、Unicode
  White_Space の全集合。全角空白 U+3000 や
  U+00A0 も入る。wc の単語区切りに効く。
- `iswblank`: 空白とタブだけ。全角空白は
  入らない。
- `iswalpha`: ASCII、Latin-1、ギリシャ、
  キリル、ひらがな・カタカナ、漢字、ハングル、
  半角カナなど。
- `iswdigit`: ASCII の 0-9 と全角数字
  U+FF10〜U+FF19。
- `iswlower` / `iswupper`: ASCII、Latin-1、
  全角英字。`towlower` / `towupper` も同じ
  範囲で変換し、それ以外はそのまま返す。
- `iswprint`: 制御文字とサロゲート、範囲外を
  除くほぼ全て。`iswgraph` は print かつ
  非空白、`iswpunct` は graph かつ非英数字。

`wctype` は分類名 ("alpha"、"space" など) から
記述子を引き、`iswctype` で判定する。
`wctrans` / `towctrans` は "tolower" /
"toupper" の名前引き版。未知の名前では0を返す。

## POSIX 準拠と割り切り

- 関数群の形は ISO C / POSIX に沿う。
- 分類表は Unicode 全体の正確な表ではなく、
  日常使いに効く範囲の近似。対象は主に0面
  (BMP) で、2面の漢字拡張 U+20000〜U+2FA1F
  だけ iswalpha に足してある。1面の絵文字は
  iswalpha には入らない。
- 表に無い符号位置は、制御文字・サロゲート・
  範囲外を除き iswprint が真になる (未割り当て
  や私用領域も印字可能として扱う)。
- 表示幅 (wcwidth) はまだ無い。絵文字等の
  幅2の範囲表は次の段の論点。

## 関連

- setlocale (man setlocale)
- mbrtowc (man mbrtowc)
- wc (man wc)
