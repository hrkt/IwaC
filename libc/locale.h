/* locale.h -- ロケール (設計は doc/libc.md)
 *
 * ロケールは "C" だけ。setlocale は受け口
 * だけ用意して、常に "C" を返す。移植元の
 * setlocale(LC_ALL, "") がそのまま書ける
 * ようにするための最小形。
 */
#ifndef LOCALE_H
#define LOCALE_H

#define LC_ALL 6
#define LC_COLLATE 3
#define LC_CTYPE 0
#define LC_MONETARY 4
#define LC_NUMERIC 1
#define LC_TIME 2

char *setlocale(int category, char *locale);

#endif
