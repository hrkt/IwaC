/* util.h -- OpenBSD の小物 (設計は doc/libc.md)
 *
 * fmt_scaled は数を人間向けに短く表示する:
 * 1024 で割りながら K/M/G/T/P/E の単位を付け、
 * 有効数字3桁に収める (ls -h と同じ考え方)。
 */
#ifndef UTIL_H
#define UTIL_H

#define FMT_SCALED_STRSIZE 7

int fmt_scaled(long long number, char *result);

#endif
