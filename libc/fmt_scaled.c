/* fmt_scaled.c -- 人間向けの数表示 (util.h)
 *
 * OpenBSD の fmt_scaled と同じ形: 1024 で
 * 割りながら単位を付け、有効数字3桁に収める。
 * 結果は最大で FMT_SCALED_STRSIZE 文字
 * (終端の '\0' を含む)。
 *
 * 例: 512 -> "512", 1536 -> "1.5K",
 *     1048576 -> "1.0M", 123456789 -> "118M"
 */
#include <util.h>
#include <stdio.h>

int fmt_scaled(long long number, char *result)
{
    char *units;
    long long divisor;
    long long tenths;
    int unit;
    int sign;
    int i;

    units = " KMGTPE";
    sign = 0;
    if (number < 0) {
        sign = 1;
        number = -number;
    }
    unit = 0;
    divisor = 1;
    while (number / divisor >= 1024 && unit < 6) {
        divisor = divisor * 1024;
        unit = unit + 1;
    }
    if (unit == 0) {
        if (sign)
            sprintf(result, "-%lld", number);
        else
            sprintf(result, "%lld", number);
        return 0;
    }
    /* 単位で割った値を10倍して四捨五入する */
    tenths = (number * 10 + divisor / 2) / divisor;
    if (tenths >= 10000 && unit < 6) {
        unit = unit + 1;
        divisor = divisor * 1024;
        tenths = (number * 10 + divisor / 2) / divisor;
    }
    i = unit;
    if (tenths >= 1000) {
        /* 整数部3桁: 小数は出さない */
        long long whole;
        whole = (tenths + 5) / 10;
        if (sign)
            sprintf(result, "-%lld%c", whole, units[i]);
        else
            sprintf(result, "%lld%c", whole, units[i]);
    } else {
        if (sign)
            sprintf(result, "-%lld.%lld%c", tenths / 10,
                tenths % 10, units[i]);
        else
            sprintf(result, "%lld.%lld%c", tenths / 10,
                tenths % 10, units[i]);
    }
    return 0;
}
