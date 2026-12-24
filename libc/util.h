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
/* 名前から番号への引き (chmod 束移植
 * 2026-12-24 で追加)。固定表の逆引きで、
 * root は 0、user は 1000、それ以外は -1 */
int uid_from_user(char *name, uid_t *uid);
int gid_from_group(char *name, gid_t *gid);
/* ファイルフラグの文字列化。フラグ自体が
 * 無いので常に空文字列 */
char *fflagstostr(unsigned long flags);
/* フラグ文字列の解析 (chmod 束移植で追加)。
 * 既知の名前だけ受けてビットを立てるが、
 * フラグの実体が無いので chflagsat は
 * EOPNOTSUPP になる。未知の名前は -1 で、
 * *stringp はその名前の位置を指す */
int strtofflags(char **stringp, unsigned long *setp,
                unsigned long *clrp);

#endif
