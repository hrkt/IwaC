/* stdint.h -- 幅の決まった整数型 (設計は doc/libc.md)
 *
 * IwaC の幅つき型 (int32 等) への別名。
 * 8 ビットの綴りが無いので int8_t / uint8_t は
 * char (符号なし 1 バイト) に寄せる。
 */
#ifndef STDINT_H
#define STDINT_H

typedef char int8_t;
typedef int16 int16_t;
typedef int32 int32_t;
typedef int64 int64_t;
typedef char uint8_t;
typedef uint16 uint16_t;
typedef uint32 uint32_t;
typedef uint64 uint64_t;
typedef int64 intptr_t;
typedef uint64 uintptr_t;
typedef int64 intmax_t;
typedef uint64 uintmax_t;

#endif
