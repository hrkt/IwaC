/* stddef.h -- libc の基本の型 (設計は doc/libc.md)
 *
 * LP64 なので size_t / ptrdiff_t は
 * long 幅 (8 バイト) にする。
 */
#ifndef STDDEF_H
#define STDDEF_H

#define NULL 0

typedef unsigned long size_t;
typedef long ptrdiff_t;

#endif
