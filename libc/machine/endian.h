/* machine/endian.h -- バイト順 (設計は doc/libc.md)
 *
 * BSD の置き場。対象は RISC-V で、KosabaOS が
 * 動く構成はリトルエンディアン固定なので
 * BYTE_ORDER は LITTLE_ENDIAN。値は BSD の
 * 慣習どおり 1234 / 4321 / 3412 で、ファイル
 * 形式に書かれる値 (Berkeley DB の lorder 等)
 * と比べるための名前。POSIX には無い。
 * Berkeley DB 1.85 対応 (2026-12-25) で追加。
 */
#ifndef MACHINE_ENDIAN_H
#define MACHINE_ENDIAN_H

#define LITTLE_ENDIAN 1234
#define BIG_ENDIAN 4321
#define PDP_ENDIAN 3412
#define BYTE_ORDER LITTLE_ENDIAN

#endif
