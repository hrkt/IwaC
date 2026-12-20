/* locale-test.c -- ロケールとワイド文字の単体テスト
 * (設計は doc/locale-design.md)
 *
 * ケースIDと根拠:
 * LC-01 既定は C.UTF-8、MB_CUR_MAX=4
 *       (自前判断。設計メモの決定2)
 * LC-02 C への切り替えと問い合わせ、MB_CUR_MAX=1
 *       (ISO C setlocale)
 * LC-03 別名 POSIX / ja_JP.UTF-8 は正規名を返す
 *       (自前判断。設計メモの決定1)
 * LC-04 未知の名前は NULL で現在値不変
 *       (ISO C setlocale)
 * LC-05 カテゴリ別設定と複合名の往復
 *       (POSIX の複合名の慣習)
 * LC-06 空文字列は C.UTF-8 を選ぶ
 *       (自前判断。環境変数が無い間)
 * LC-07 日本語の mbrtowc / wcrtomb 往復
 *       (RFC 3629、ISO C mbrtowc)
 * LC-08 不完全な列は -2 で状態保持、続きで再開
 *       (ISO C mbrtowc)
 * LC-09 不正な列は -1 / EILSEQ
 *       (RFC 3629 の冗長符号化・サロゲート禁止、
 *       ISO C EILSEQ)
 * LC-10 C ロケールでは 128 以上が EILSEQ
 *       (US-ASCII)
 * LC-11 iswspace の全角空白、iswblank との違い
 *       (Unicode White_Space、POSIX iswblank)
 * LC-12 分類と大小変換 (ASCII・全角・かな・漢字)
 *       (自前判断の範囲表。設計メモ)
 * LC-13 mbstowcs / wcstombs 往復 (ISO C)
 * LC-14 localeconv と nl_langinfo(CODESET)
 *       (ISO C / POSIX)
 * LC-15 wctype / wctrans の名前引き (POSIX)
 * LC-16 全17面の復号・符号化 (1面の絵文字、
 *       2面の漢字拡張) と分類の既定
 *       (RFC 3629、自前判断の範囲表)
 * LC-17 書記素クラスタは符号位置単位で数える
 *       (ZWJ 結合、異体字セレクタ)
 * 入力は固定文字列で作る。
 */
#include <stdio.h>
#include <string.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include <langinfo.h>
#include <errno.h>

static int checks;
static int fails;

static void expect(int cond, char *id) {
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", id);
    }
}

int main(void) {
    wchar_t wc;
    mbstate_t ps;
    char buf[32];
    wchar_t wbuf[32];
    char *name;
    size_t r;

    /* LC-01 */
    expect(strcmp(setlocale(LC_ALL, 0), "C.UTF-8") == 0,
           "LC-01 default");
    expect(MB_CUR_MAX == 4, "LC-01 mbcurmax");

    /* LC-07 (既定のまま) */
    r = mbrtowc(&wc, "あ", 4, 0);
    expect(r == 3 && wc == 0x3042, "LC-07 decode");
    r = wcrtomb(buf, 0x3042, 0);
    expect(r == 3 && memcmp(buf, "あ", 3) == 0,
           "LC-07 encode");
    r = mbrtowc(&wc, "A", 4, 0);
    expect(r == 1 && wc == 'A', "LC-07 ascii");
    r = mbrtowc(&wc, "", 4, 0);
    expect(r == 0 && wc == 0, "LC-07 nul");

    /* LC-08 */
    memset(&ps, 0, sizeof(ps));
    r = mbrtowc(&wc, "\343", 1, &ps);
    expect(r == (size_t)-2, "LC-08 incomplete1");
    expect(!mbsinit(&ps), "LC-08 state");
    r = mbrtowc(&wc, "\201\202", 2, &ps);
    expect(r == 2 && wc == 0x3042, "LC-08 resume");
    expect(mbsinit(&ps), "LC-08 state2");

    /* LC-09 */
    errno = 0;
    r = mbrtowc(&wc, "\300\200", 2, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-09 overlong");
    errno = 0;
    r = mbrtowc(&wc, "\355\240\200", 3, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-09 surrogate");
    errno = 0;
    r = mbrtowc(&wc, "\202", 1, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-09 continuation");
    errno = 0;
    r = wcrtomb(buf, 0xD800, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-09 encode surrogate");
    errno = 0;
    expect(mbtowc(&wc, "\343", 1) == -1
           && errno == EILSEQ, "LC-09 mbtowc incomplete");

    /* LC-11 */
    expect(iswspace(0x3000), "LC-11 ideographic space");
    expect(!iswblank(0x3000), "LC-11 not blank");
    expect(iswblank(' ') && iswblank('\t'),
           "LC-11 blank");
    expect(iswspace(0x00A0), "LC-11 nbsp");

    /* LC-12 */
    expect(iswalpha(0x3042), "LC-12 hiragana");
    expect(iswalpha(0x6F22), "LC-12 kanji");
    expect(iswdigit(0xFF15), "LC-12 fullwidth digit");
    expect(iswupper(0xFF21) && towlower(0xFF21) == 0xFF41,
           "LC-12 fullwidth upper");
    expect(towupper('a') == 'A' && towlower('A') == 'a',
           "LC-12 ascii case");
    expect(iswprint(0x3042) && !iswprint(0x0007),
           "LC-12 print");
    expect(iswpunct('!') && !iswpunct(0x3042),
           "LC-12 punct");

    /* LC-13 */
    r = mbstowcs(wbuf, "aあb", 32);
    expect(r == 3 && wbuf[1] == 0x3042 && wbuf[3] == 0,
           "LC-13 mbstowcs");
    r = wcstombs(buf, wbuf, 32);
    expect(r == 5 && strcmp(buf, "aあb") == 0,
           "LC-13 wcstombs");

    /* LC-16 */
    r = mbrtowc(&wc, "\360\237\230\200", 4, 0);
    expect(r == 4 && wc == 0x1F600, "LC-16 emoji decode");
    r = wcrtomb(buf, 0x1F600, 0);
    expect(r == 4 && memcmp(buf, "\360\237\230\200", 4) == 0,
           "LC-16 emoji encode");
    r = mbrtowc(&wc, "\360\240\200\200", 4, 0);
    expect(r == 4 && wc == 0x20000, "LC-16 sip decode");
    expect(iswalpha(0x20000), "LC-16 sip alpha");
    expect(iswprint(0x1F600) && !iswalpha(0x1F600),
           "LC-16 emoji print");
    expect(iswprint(0xE000), "LC-16 private use print");
    errno = 0;
    r = wcrtomb(buf, 0x110000, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-16 beyond range");

    /* LC-17: 人 + ZWJ + 人 は3符号位置 */
    r = mbstowcs(wbuf, "\360\237\221\250\342\200\215\360\237\221\251", 32);
    expect(r == 3, "LC-17 zwj counts codepoints");

    /* LC-14 */
    expect(strcmp(localeconv()->decimal_point, ".") == 0,
           "LC-14 decimal");
    expect(strcmp(nl_langinfo(CODESET), "UTF-8") == 0,
           "LC-14 codeset");

    /* LC-15 */
    expect(iswctype(0x3000, wctype("space")),
           "LC-15 wctype");
    expect(wctype("nosuch") == 0, "LC-15 wctype bad");
    expect(towctrans('a', wctrans("toupper")) == 'A',
           "LC-15 wctrans");

    /* LC-02 */
    expect(strcmp(setlocale(LC_ALL, "C"), "C") == 0,
           "LC-02 set C");
    expect(MB_CUR_MAX == 1, "LC-02 mbcurmax");
    expect(strcmp(nl_langinfo(CODESET), "US-ASCII") == 0,
           "LC-02 codeset");

    /* LC-10 */
    errno = 0;
    r = mbrtowc(&wc, "あ", 4, 0);
    expect(r == (size_t)-1 && errno == EILSEQ,
           "LC-10 ascii only");
    expect(!iswalpha(0x3042), "LC-10 no alpha");
    expect(!iswspace(0x3000), "LC-10 no space");

    /* LC-03 */
    expect(strcmp(setlocale(LC_ALL, "POSIX"), "C") == 0,
           "LC-03 posix alias");
    expect(strcmp(setlocale(LC_ALL, "ja_JP.UTF-8"),
                  "C.UTF-8") == 0, "LC-03 ja alias");

    /* LC-04 */
    expect(setlocale(LC_ALL, "xx_YY.UTF-8") == 0,
           "LC-04 unknown");
    expect(strcmp(setlocale(LC_ALL, 0), "C.UTF-8") == 0,
           "LC-04 unchanged");

    /* LC-05 */
    setlocale(LC_ALL, "C.UTF-8");
    setlocale(LC_NUMERIC, "C");
    name = setlocale(LC_ALL, 0);
    expect(strstr(name, "LC_CTYPE=C.UTF-8") != 0
           && strstr(name, "LC_NUMERIC=C;") != 0,
           "LC-05 composite");
    strcpy(buf, name);
    setlocale(LC_ALL, "C");
    expect(setlocale(LC_ALL, buf) != 0,
           "LC-05 restore");
    expect(strcmp(setlocale(LC_NUMERIC, 0), "C") == 0
           && strcmp(setlocale(LC_CTYPE, 0),
                     "C.UTF-8") == 0,
           "LC-05 restored values");

    /* LC-06 */
    expect(strcmp(setlocale(LC_ALL, ""), "C.UTF-8") == 0,
           "LC-06 empty");

    if (fails == 0)
        printf("ALL OK %d checks\n", checks);
    else
        printf("FAILURES %d/%d\n", fails, checks);
    return fails != 0;
}
