/* wchar.h -- ワイド文字 (設計は doc/locale-design.md)
 *
 * wchar_t は Unicode コードポイントそのもの。
 * 変換は現在の LC_CTYPE に従う (C は US-ASCII、
 * C.UTF-8 は UTF-8)。MB_CUR_MAX は現在の
 * ロケールに応じた式。
 */
#ifndef WCHAR_H
#define WCHAR_H

#include <stddef.h>

typedef int wchar_t;
typedef int wint_t;

#define WEOF (-1)
#define MB_LEN_MAX 4

int __mb_cur_max(void);
#define MB_CUR_MAX __mb_cur_max()

/* 変換の途中経過。不完全な列を跨いで再開する
 * ための状態で、中身は呼び出し側が触らない。
 * ゼロで初期化すれば初期状態になる */
typedef struct {
    int count;      /* 溜めたバイト数 */
    int expected;   /* 必要なバイト数 */
    int value;      /* 組み立て中のコードポイント */
    int minimum;    /* 冗長符号化の検出用 */
} mbstate_t;

int mblen(char *s, size_t n);
int mbtowc(wchar_t *pwc, char *s, size_t n);
int wctomb(char *s, wchar_t wc);
size_t mbrtowc(wchar_t *pwc, char *s, size_t n,
               mbstate_t *ps);
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
size_t mbsrtowcs(wchar_t *dst, char **src,
                 size_t len, mbstate_t *ps);
size_t wcsrtombs(char *dst, wchar_t **src,
                 size_t len, mbstate_t *ps);
size_t mbstowcs(wchar_t *dst, char *src, size_t n);
size_t wcstombs(char *dst, wchar_t *src, size_t n);
int mbsinit(mbstate_t *ps);

#endif
