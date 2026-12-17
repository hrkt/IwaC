/* sys/types.h -- 基本型 (設計は doc/libc.md) */
#ifndef SYS_TYPES_H
#define SYS_TYPES_H

#include <sys/cdefs.h>

#include <stddef.h>

typedef long off_t;
typedef long time_t;
typedef long ino_t;
typedef int mode_t;
typedef int nlink_t;
typedef long blkcnt_t;
typedef int uid_t;
typedef int gid_t;
typedef long dev_t;

/* デバイス番号の分解 (ls -l の表示用) */
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#define major(x) ((int)(((x) >> 8) & 0xff))
#define minor(x) ((int)((x) & 0xff))

#endif
