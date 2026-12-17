/* time.c -- 時刻の最小実体 (設計は doc/libc.md)
 *
 * 段0 (ls 移植、2026-12-17)。壁時計の口と
 * 暦変換は段1。それまで time は 0、localtime
 * は全部 0 の tm、strftime は ls が使う書式
 * (%b %e %H:%M / %b %e  %Y 等) を 0 の tm で
 * 組むだけ。日付表示は粗くなる。
 */
#include <time.h>
#include <string.h>

time_t time(time_t *t) {
    if (t)
        *t = 0;
    return 0;
}

static struct tm tm_zero;

struct tm *localtime(time_t *timep) {
    return &tm_zero;
}

static char *month_name(int mon) {
    if (mon == 0) return "Jan";
    if (mon == 1) return "Feb";
    if (mon == 2) return "Mar";
    if (mon == 3) return "Apr";
    if (mon == 4) return "May";
    if (mon == 5) return "Jun";
    if (mon == 6) return "Jul";
    if (mon == 7) return "Aug";
    if (mon == 8) return "Sep";
    if (mon == 9) return "Oct";
    if (mon == 10) return "Nov";
    return "Dec";
}

/* %b %e %H:%M %Y %% と空白・記号だけ受ける */
size_t strftime(char *s, size_t max, char *fmt, struct tm *tm) {
    size_t n;
    int i;
    char num[16];
    n = 0;
    i = 0;
    while (fmt[i] && n + 1 < max) {
        if (fmt[i] != '%') {
            s[n] = fmt[i];
            n = n + 1;
            i = i + 1;
            continue;
        }
        i = i + 1;
        if (fmt[i] == 'b') {
            char *m;
            int k;
            m = month_name(tm->tm_mon);
            for (k = 0; m[k] && n + 1 < max; k++) {
                s[n] = m[k];
                n = n + 1;
            }
        } else if (fmt[i] == 'e') {
            int d;
            d = tm->tm_mday;
            if (n + 1 < max) {
                s[n] = d >= 10 ? '0' + d / 10 : ' ';
                n = n + 1;
            }
            if (n + 1 < max) {
                s[n] = '0' + d % 10;
                n = n + 1;
            }
        } else if (fmt[i] == 'H' || fmt[i] == 'M') {
            int d;
            d = fmt[i] == 'H' ? tm->tm_hour : tm->tm_min;
            if (n + 1 < max) {
                s[n] = '0' + d / 10;
                n = n + 1;
            }
            if (n + 1 < max) {
                s[n] = '0' + d % 10;
                n = n + 1;
            }
        } else if (fmt[i] == 'Y') {
            int y;
            int k;
            y = tm->tm_year + 1900;
            num[0] = '0' + (y / 1000) % 10;
            num[1] = '0' + (y / 100) % 10;
            num[2] = '0' + (y / 10) % 10;
            num[3] = '0' + y % 10;
            num[4] = 0;
            for (k = 0; num[k] && n + 1 < max; k++) {
                s[n] = num[k];
                n = n + 1;
            }
        } else if (fmt[i] == '%') {
            s[n] = '%';
            n = n + 1;
        } else if (fmt[i]) {
            s[n] = fmt[i];
            n = n + 1;
        }
        if (fmt[i])
            i = i + 1;
    }
    if (max > 0)
        s[n] = 0;
    return n;
}
