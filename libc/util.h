/* util.h -- OpenBSD の小物 (設計は doc/libc.md)
 *
 * fmt_scaled は数を人間向けに短く表示する:
 * 1024 で割りながら K/M/G/T/P/E の単位を付け、
 * 有効数字3桁に収める (ls -h と同じ考え方)。
 */
#ifndef UTIL_H
#define UTIL_H

#include <sys/types.h>

#define FMT_SCALED_STRSIZE 7

int fmt_scaled(long long number, char *result);

/* 名前の引き (pwcache 相当)。ユーザの実体が
 * 無い間は固定表: 0 は root、1000 は user、
 * それ以外は数字の文字列 */
char *user_from_uid(uid_t uid, int nouser);
char *group_from_gid(gid_t gid, int nogroup);
/* ファイルフラグの文字列化。フラグ自体が
 * 無いので常に空文字列 */
char *fflagstostr(unsigned long flags);

#endif
