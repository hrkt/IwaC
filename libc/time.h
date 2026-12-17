/* time.h -- 時刻 (設計は doc/libc.md)
 *
 * 段0 (ls 移植、2026-12-17) では宣言と最小の
 * 実体だけ。壁時計の口 (syscall 32 候補) と
 * 暦変換は段1で入れる。それまで time は 0、
 * localtime は全部 0 の tm を返し、ls -l の
 * 日付は粗い表示になる。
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

time_t time(time_t *t);
struct tm *localtime(time_t *timep);
size_t strftime(char *s, size_t max, char *fmt, struct tm *tm);

#endif
