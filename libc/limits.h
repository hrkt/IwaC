/* limits.h -- 型の範囲 (設計は doc/libc.md)
 *
 * IwaC の int / long はどちらも 8 バイトの
 * ワードなので、範囲は 64 ビット分ある。
 * リテラルで書けない大きな値は、式で書く。
 */
#ifndef LIMITS_H
#define LIMITS_H

#define CHAR_BIT 8
#define SCHAR_MAX 127
#define SCHAR_MIN (-128)
#define UCHAR_MAX 255
#define CHAR_MAX 127
#define CHAR_MIN (-128)
#define SHRT_MAX 32767
#define SHRT_MIN (-32768)
#define USHRT_MAX 65535
#define INT_MAX 2147483647
#define INT_MIN (-2147483647 - 1)
/* 10進リテラルでは書けない大きさなので
 * 16進で書く (chmod 移植 2026-12-24)。キャストの
 * 形だと #if の式で評価できない (Berkeley DB の
 * db.h が #if UINT_MAX > 65535 と書く) ため、
 * 接尾辞 U の形にする (前方 typedef 2026-12-25) */
#define UINT_MAX 0xffffffffU
#define LONG_MAX ((1 << 62) * 2 - 1)
#define LONG_MIN (-((1 << 62) * 2 - 1) - 1)
#define ULONG_MAX ((unsigned long)-1)
#define SIZE_T_MAX ULONG_MAX
#define SSIZE_MAX LONG_MAX
#define LLONG_MAX LONG_MAX
#define LLONG_MIN LONG_MIN
#define ULLONG_MAX ULONG_MAX
#define _POSIX2_LINE_MAX 2048
#define PATH_MAX 1024
#define IOV_MAX 1024

#endif
