/* stddef.h -- libc の基本の型 (設計は doc/libc.md)
 *
 * IwaC の素の int は 8 バイトのワードなので、
 * size_t / ptrdiff_t もワード幅にする。
 */
#ifndef STDDEF_H
#define STDDEF_H

#define NULL 0

typedef unsigned long size_t;
typedef long ptrdiff_t;

#endif
