/* sys/types.h -- 基本型 (設計は doc/libc.md) */
#ifndef SYS_TYPES_H
#define SYS_TYPES_H

#include <sys/cdefs.h>

#include <stddef.h>
/* BSD の sys/types.h は int64_t 等も見せる。
 * wc 最新版 (OpenBSD v1.32) は stdint.h を
 * 直接 include せずに int64_t を使う */
#include <stdint.h>
/* バイト順の名前も見せる。BSD では
 * sys/param.h 経由が正式だが、Berkeley DB
 * 1.85 の hash_page.c は sys/param.h を
 * include せずに BYTE_ORDER を使う
 * (2026-12-25) */
#include <machine/endian.h>

typedef long off_t;
typedef long time_t;
typedef long ino_t;
typedef int mode_t;
typedef int nlink_t;
typedef long blkcnt_t;
typedef int uid_t;
typedef int pid_t;
typedef int gid_t;
typedef long dev_t;
typedef char *caddr_t;  /* BSD の汎用アドレス型
                         * (Berkeley DB 1.85 が使う) */

/* BSD の短い型名 (sys/param.h にも同じ定義がある) */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef unsigned char u_int8_t;
typedef unsigned short u_int16_t;
typedef unsigned int u_int32_t;
typedef unsigned long u_int64_t;

/* デバイス番号の分解 (ls -l の表示用) */
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#define major(x) ((int)(((x) >> 8) & 0xff))
#define minor(x) ((int)((x) & 0xff))

#endif
