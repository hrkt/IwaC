/* time.h -- 時刻 (設計は doc/libc.md)
 *
 * 段0 (ls 移植、2026-12-17) では宣言と最小の
 * 実体だけ。壁時計の口 (syscall 32 候補) と
 * 暦変換は段1で入れる。それまで time は 0、
 * localtime は全部 0 の tm を返し、ls -l の
 * 日付は粗い表示になる。
 *
 * clock_gettime は経過時間の計測用 (ktime、
 * 2026-12-19)。CLOCK_MONOTONIC だけ受け付け、
 * OS の uptime (syscall 31、起動以来の
 * ミリ秒) を写す。分解能は 1ms で、tv_nsec は
 * ミリ秒の端数 x 1000000。CLOCK_REALTIME は
 * 壁時計が無いので EINVAL (man/clock_gettime.md)。
 */
#ifndef TIME_H
#define TIME_H

#include <stddef.h>
#include <sys/types.h>

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

struct timespec {
    time_t tv_sec;
    long tv_nsec;
};

int clock_gettime(int clk_id, struct timespec *tp);
time_t time(time_t *t);
struct tm *localtime(time_t *timep);
size_t strftime(char *s, size_t max, char *fmt, struct tm *tm);

#endif
