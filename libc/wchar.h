/* wchar.h -- ワイド文字の互換ヘッダ (設計は doc/libc.md)
 *
 * 文字はバイトのまま扱う割り切り。mbtowc / mblen
 * は 1 バイトを 1 文字として返し、UTF-8 の
 * 日本語はバイト単位で数える。
 */
#ifndef WCHAR_H
#define WCHAR_H

#include <stddef.h>

typedef int wchar_t;
typedef int wint_t;

#define MB_CUR_MAX 1

int mbtowc(wchar_t *pwc, char *s, size_t n);
int mblen(char *s, size_t n);

#endif
