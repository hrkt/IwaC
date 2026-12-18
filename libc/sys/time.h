/* sys/time.h -- BSD の互換ヘッダ (設計は
 * doc/libc.md)
 *
 * cp / mv が include する。時刻の型は
 * time.h の struct timespec と、ここでの
 * struct timeval。壁時計はまだ無い。
 */
#ifndef SYS_TIME_H
#define SYS_TIME_H

#include <time.h>

struct timeval {
    long tv_sec;
    long tv_usec;
};

#endif
