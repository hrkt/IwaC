/* sys/param.h -- BSD の互換ヘッダ (設計は doc/libc.md)
 *
 * BSD のユーザーランドが当たり前に include する
 * ヘッダ。移植先の互換層として、足りない定義を
 * ここで補う (OpenSSH portable や gnulib と
 * 同じ考え方)。
 */
#ifndef SYS_PARAM_H
#define SYS_PARAM_H

/* ブロック読みの大きさの目安 (BSD の MAXBSIZE) */
#define MAXBSIZE 8192

/* BSD の短い型名 */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;

/* 本来は関数マクロだが、iwac はまだ関数マクロを
 * 読めないので、同じ名前の関数として用意する */
long MAX(long a, long b);
long MIN(long a, long b);

#endif
