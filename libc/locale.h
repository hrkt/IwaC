/* locale.h -- ロケール (設計は doc/locale-design.md)
 *
 * 実装は C (US-ASCII) と C.UTF-8 の2つだけ。
 * 表の差し替えで他のロケールを足せる形にして
 * ある (実体は libc/locale.c)。
 * 既定は C.UTF-8 (ISO C の「開始時は C」から
 * の意図的な逸脱。理由は設計メモ)。
 */
#ifndef LOCALE_H
#define LOCALE_H

/* カテゴリ定数。#define の上限 (256) を圧迫
 * しないよう enum で持つ */
enum {
    LC_CTYPE = 0,
    LC_NUMERIC = 1,
    LC_TIME = 2,
    LC_COLLATE = 3,
    LC_MONETARY = 4,
    LC_MESSAGES = 5,
    LC_ALL = 6
};

/* localeconv の戻り値 (ISO C)。数値・通貨の
 * 書式は今の2ロケールでは C の値のまま */
struct lconv {
    char *decimal_point;
    char *thousands_sep;
    char *grouping;
    char *int_curr_symbol;
    char *currency_symbol;
    char *mon_decimal_point;
    char *mon_thousands_sep;
    char *mon_grouping;
    char *positive_sign;
    char *negative_sign;
    char int_frac_digits;
    char frac_digits;
    char p_cs_precedes;
    char p_sep_by_space;
    char n_cs_precedes;
    char n_sep_by_space;
    char p_sign_posn;
    char n_sign_posn;
    char int_p_cs_precedes;
    char int_p_sep_by_space;
    char int_n_cs_precedes;
    char int_n_sep_by_space;
    char int_p_sign_posn;
    char int_n_sign_posn;
};

char *setlocale(int category, char *locale);
struct lconv *localeconv(void);

#endif
