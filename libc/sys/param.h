/* sys/param.h -- BSD の互換ヘッダ (設計は doc/libc.md)
 *
 * BSD のユーザーランドが当たり前に include する
 * ヘッダ。移植先の互換層として、足りない定義を
 * ここで補う (OpenSSH portable や gnulib と
 * 同じ考え方)。
 */
#ifndef SYS_PARAM_H
#define SYS_PARAM_H

#include <sys/cdefs.h>
#include <machine/endian.h>

/* ブロック読みの大きさの目安 (BSD の MAXBSIZE) */
#define MAXBSIZE 8192

/* パスの最大長 (BSD の MAXPATHLEN)。
 * limits.h の PATH_MAX と同じ 1024 で、
 * 末尾の NUL を含む長さとして扱う。
 * Berkeley DB 1.85 が char path[MAXPATHLEN]
 * と書く (2026-12-25) */
#define MAXPATHLEN 1024

/* BSD の短い型名 */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

#define howmany(x, y) (((x) + ((y) - 1)) / (y))

#endif
