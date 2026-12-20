/* locale.c -- ロケールとワイド文字
 * (設計は doc/locale-design.md)
 *
 * 実装は C (US-ASCII) と C.UTF-8 の2つだけ。
 * ロケール定義は下の表 locale_defs[] の1行で、
 * カテゴリごとの現在値はその行へのポインタで
 * 持つ。新しいロケールは表に1行足し、必要なら
 * codec / ctype / collate の処理を1組足す形で
 * 増やせる。公開 API は変えない。
 *
 * 参照した仕様:
 * - ISO C: setlocale / localeconv / mblen /
 *   mbtowc / wctomb / mbrtowc / wcrtomb /
 *   mbstowcs / wcstombs / isw* / tow* /
 *   MB_CUR_MAX / EILSEQ
 * - POSIX: LC_* カテゴリ、nl_langinfo(CODESET)、
 *   iswspace 等の分類、複合名の慣習
 * - RFC 3629: UTF-8 の符号化形式
 * 仕様外の判断は「自前判断」と書く。
 */
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include <langinfo.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

/* 文字集合の種類。足すときは番号と処理を1組 */
#define CODEC_ASCII 0
#define CODEC_UTF8 1

/* 分類表の種類 */
#define CTYPE_ASCII 0
#define CTYPE_UTF8 1

/* 照合順序の種類。今はどちらもコードポイント順。
 * strcoll はまだ無いが置き場だけ確保する */
#define COLLATE_CODEPOINT 0

struct locale_def {
    char *name;         /* 正規名 */
    char *alias1;
    char *alias2;
    char *alias3;
    char *codeset;      /* nl_langinfo(CODESET) */
    int mb_max;         /* 1文字の最大バイト数 */
    int codec;
    int ctype;
    int collate;
    struct lconv *conv;
};

/* 数値・通貨の書式は今の2ロケールとも C の値。
 * char 欄の CHAR_MAX は「値なし」(ISO C)。
 * IwaC はファイル範囲の構造体初期化子がまだ
 * 書けないため、表は初回利用時に組み立てる */
static struct lconv c_lconv;

/* ロケール定義の表。ここに1行足すのが
 * 新しいロケールを増やす入口 */
static struct locale_def locale_defs[2];
#define N_LOCALES 2
#define LOCALE_C 0
#define LOCALE_UTF8 1
#define N_CATEGORIES 6

/* カテゴリごとの現在値。既定は C.UTF-8
 * (自前判断。理由は設計メモ) */
static struct locale_def *current[N_CATEGORIES];
static int locale_ready;

/* 引数は8つまで (IwaC の制限) のため、
 * codec / ctype は呼び出し側で入れる */
static void fill_def(struct locale_def *d, char *name,
                     char *a1, char *a2, char *a3,
                     char *codeset, int mb_max) {
    d->name = name;
    d->alias1 = a1;
    d->alias2 = a2;
    d->alias3 = a3;
    d->codeset = codeset;
    d->mb_max = mb_max;
    d->collate = COLLATE_CODEPOINT;
    d->conv = &c_lconv;
}

static void ensure_init(void) {
    int i;
    if (locale_ready)
        return;
    locale_ready = 1;
    c_lconv.decimal_point = ".";
    c_lconv.thousands_sep = "";
    c_lconv.grouping = "";
    c_lconv.int_curr_symbol = "";
    c_lconv.currency_symbol = "";
    c_lconv.mon_decimal_point = "";
    c_lconv.mon_thousands_sep = "";
    c_lconv.mon_grouping = "";
    c_lconv.positive_sign = "";
    c_lconv.negative_sign = "";
    c_lconv.int_frac_digits = CHAR_MAX;
    c_lconv.frac_digits = CHAR_MAX;
    c_lconv.p_cs_precedes = CHAR_MAX;
    c_lconv.p_sep_by_space = CHAR_MAX;
    c_lconv.n_cs_precedes = CHAR_MAX;
    c_lconv.n_sep_by_space = CHAR_MAX;
    c_lconv.p_sign_posn = CHAR_MAX;
    c_lconv.n_sign_posn = CHAR_MAX;
    c_lconv.int_p_cs_precedes = CHAR_MAX;
    c_lconv.int_p_sep_by_space = CHAR_MAX;
    c_lconv.int_n_cs_precedes = CHAR_MAX;
    c_lconv.int_n_sep_by_space = CHAR_MAX;
    c_lconv.int_p_sign_posn = CHAR_MAX;
    c_lconv.int_n_sign_posn = CHAR_MAX;
    fill_def(&locale_defs[LOCALE_C], "C", "POSIX",
             0, 0, "US-ASCII", 1);
    locale_defs[LOCALE_C].codec = CODEC_ASCII;
    locale_defs[LOCALE_C].ctype = CTYPE_ASCII;
    fill_def(&locale_defs[LOCALE_UTF8], "C.UTF-8",
             "C.utf8", "ja_JP.UTF-8", "ja_JP.utf8",
             "UTF-8", 4);
    locale_defs[LOCALE_UTF8].codec = CODEC_UTF8;
    locale_defs[LOCALE_UTF8].ctype = CTYPE_UTF8;
    for (i = 0; i < N_CATEGORIES; i++)
        current[i] = &locale_defs[LOCALE_UTF8];
}

static char *category_name(int cat) {
    switch (cat) {
    case LC_CTYPE: return "LC_CTYPE";
    case LC_NUMERIC: return "LC_NUMERIC";
    case LC_TIME: return "LC_TIME";
    case LC_COLLATE: return "LC_COLLATE";
    case LC_MONETARY: return "LC_MONETARY";
    case LC_MESSAGES: return "LC_MESSAGES";
    }
    return "";
}

static struct locale_def *find_locale(char *name) {
    int i;
    for (i = 0; i < N_LOCALES; i++) {
        struct locale_def *d = &locale_defs[i];
        if (strcmp(name, d->name) == 0)
            return d;
        if (d->alias1 && strcmp(name, d->alias1) == 0)
            return d;
        if (d->alias2 && strcmp(name, d->alias2) == 0)
            return d;
        if (d->alias3 && strcmp(name, d->alias3) == 0)
            return d;
    }
    return 0;
}

/* 複合名 "LC_CTYPE=C;LC_NUMERIC=C.UTF-8;..." の
 * 解析。全部のカテゴリが揃って初めて適用する
 * (途中で失敗したら現在値を壊さない) */
static int parse_composite(char *s,
                           struct locale_def **out) {
    int seen = 0;
    char *p = s;
    while (*p) {
        int cat;
        int len;
        char namebuf[32];
        struct locale_def *d;
        for (cat = 0; cat < N_CATEGORIES; cat++) {
            int nl = strlen(category_name(cat));
            if (strncmp(p, category_name(cat), nl) == 0
                && p[nl] == '=')
                break;
        }
        if (cat >= N_CATEGORIES)
            return 0;
        p += strlen(category_name(cat)) + 1;
        len = 0;
        while (p[len] && p[len] != ';') {
            if (len >= 31)
                return 0;
            namebuf[len] = p[len];
            len++;
        }
        namebuf[len] = 0;
        d = find_locale(namebuf);
        if (!d)
            return 0;
        out[cat] = d;
        seen |= 1 << cat;
        p += len;
        if (*p == ';')
            p++;
    }
    return seen == (1 << N_CATEGORIES) - 1;
}

static char composite_buf[256];

static char *query_all(void) {
    int i;
    int same = 1;
    for (i = 1; i < N_CATEGORIES; i++)
        if (current[i] != current[0])
            same = 0;
    if (same)
        return current[0]->name;
    composite_buf[0] = 0;
    for (i = 0; i < N_CATEGORIES; i++) {
        if (i)
            strcat(composite_buf, ";");
        strcat(composite_buf, category_name(i));
        strcat(composite_buf, "=");
        strcat(composite_buf, current[i]->name);
    }
    return composite_buf;
}

/* ISO C setlocale。locale が NULL なら問い合わせ、
 * 空文字列なら環境から (環境変数の実体が無い間は
 * C.UTF-8。自前判断)。未知の名前は NULL を返し
 * 現在値を変えない */
char *setlocale(int category, char *locale) {
    ensure_init();
    struct locale_def *d;
    int i;
    if (category != LC_ALL
        && (category < 0 || category >= N_CATEGORIES))
        return 0;
    if (!locale) {
        if (category == LC_ALL)
            return query_all();
        return current[category]->name;
    }
    if (locale[0] == 0)
        locale = "C.UTF-8";
    if (category == LC_ALL
        && strchr(locale, '=') != 0) {
        struct locale_def *out[N_CATEGORIES];
        if (!parse_composite(locale, out))
            return 0;
        for (i = 0; i < N_CATEGORIES; i++)
            current[i] = out[i];
        return query_all();
    }
    d = find_locale(locale);
    if (!d)
        return 0;
    if (category == LC_ALL) {
        for (i = 0; i < N_CATEGORIES; i++)
            current[i] = d;
    } else {
        current[category] = d;
    }
    return d->name;
}

struct lconv *localeconv(void) {
    ensure_init();
    return current[LC_NUMERIC]->conv;
}

char *nl_langinfo(nl_item item) {
    ensure_init();
    if (item == CODESET)
        return current[LC_CTYPE]->codeset;
    if (item == RADIXCHAR)
        return current[LC_NUMERIC]->conv->decimal_point;
    return "";
}

int __mb_cur_max(void) {
    ensure_init();
    return current[LC_CTYPE]->mb_max;
}

/* wchar.c 向けの内部口。現在の LC_CTYPE の
 * codec / ctype 番号を返す */
int __locale_codec(void) {
    ensure_init();
    return current[LC_CTYPE]->codec;
}

int __locale_ctype_kind(void) {
    ensure_init();
    return current[LC_CTYPE]->ctype;
}
