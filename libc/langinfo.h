/* langinfo.h -- ロケール情報 (設計は doc/locale-design.md)
 *
 * 実体があるのは CODESET だけ。その他の項目は
 * 空文字列を返す (割り切りは man setlocale)。
 */
#ifndef LANGINFO_H
#define LANGINFO_H

typedef int nl_item;

#define CODESET 1
#define D_T_FMT 2
#define D_FMT 3
#define T_FMT 4
#define AM_STR 5
#define PM_STR 6
#define DAY_1 7
#define MON_1 8
#define RADIXCHAR 9
#define THOUSEP 10
#define YESEXPR 11
#define NOEXPR 12
#define CRNCYSTR 13

char *nl_langinfo(nl_item item);

#endif
