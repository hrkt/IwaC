/* wctype.h -- ワイド文字の分類 (設計は doc/locale-design.md)
 *
 * 分類は現在の LC_CTYPE の範囲表で決める。
 * UTF-8 ロケールでは全角空白 U+3000 が
 * iswspace に入る (iswblank には入らない)。
 */
#ifndef WCTYPE_H
#define WCTYPE_H

#include <wchar.h>

typedef int wctype_t;
typedef int wctrans_t;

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

#endif
