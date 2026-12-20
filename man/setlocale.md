# setlocale

ロケール (言語・文字集合の約束) を切り替える。

## 書式

```c
#include <locale.h>

char *setlocale(int category, char *locale);
struct lconv *localeconv(void);
```

```c
#include <langinfo.h>

char *nl_langinfo(nl_item item);
```

## 説明

実装しているロケールは2つだけ。

- `C` (別名 `POSIX`): US-ASCII。1バイト1文字で、
  128以上のバイトは文字として認めない。
- `C.UTF-8` (別名 `C.utf8`、`ja_JP.UTF-8`、
  `ja_JP.utf8`): UTF-8。ワイド文字は Unicode
  コードポイントそのもの。

別名で指定しても、戻り値は正規名 (`C` /
`C.UTF-8`) になる。

カテゴリは `LC_CTYPE`、`LC_NUMERIC`、`LC_TIME`、
`LC_COLLATE`、`LC_MONETARY`、`LC_MESSAGES` と、
全部を指す `LC_ALL`。カテゴリごとに独立に
切り替えられる。`locale` が NULL なら現在の
設定の問い合わせで、カテゴリ間で混ざっている
場合は `LC_CTYPE=C.UTF-8;LC_NUMERIC=C;...` の
複合名を返す。複合名はそのまま
`setlocale(LC_ALL, ...)` へ渡して復元できる。

未知の名前では NULL を返し、現在の設定は
変わらない。

既定のロケールは `C.UTF-8`。`locale` が空文字列
(`""`) の場合も `C.UTF-8` を選ぶ。環境変数
(LANG / LC_*) はまだ読まない。

`localeconv` は数値・通貨の書式を返す。今の
2ロケールではどちらも C ロケールの値
(小数点 "."、桁区切りなし、通貨欄は空) で、
printf の小数点も "." のまま変わらない。

`nl_langinfo(CODESET)` は現在の LC_CTYPE の
文字集合名 ("US-ASCII" / "UTF-8") を返す。
その他の項目は空文字列を返す。

設計は doc/locale-design.md。ロケール定義は
表の1行で、他のロケールは表の差し替えで
足せる形にしてある。

## POSIX 準拠と割り切り

- setlocale / localeconv / nl_langinfo の形は
  ISO C / POSIX に沿う。
- 既定ロケールが C でなく C.UTF-8 なのは
  意図的な逸脱。日本語を日常使いする OS で、
  環境変数との接続 (段2) がまだ無いため。
- 空文字列で環境変数 (LANG / LC_*) を読まない
  のも同じ理由。環境変数の実体は入った
  (man getenv) が、接続は段2で行う。
- 数値・通貨・時刻の書式はロケールで
  変わらない。照合順序 (strcoll) は無い。

## 関連

- mbrtowc (man mbrtowc)
- iswspace (man iswspace)
- wc (man wc)
