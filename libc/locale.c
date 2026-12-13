/* locale.c -- ロケールの受け口 (設計は doc/libc.md)
 *
 * "C" ロケールだけ。何を頼まれても "C" を
 * 返す (空文字列は環境から、の約束も含めて
 * 常に "C")。
 */
#include <locale.h>

char *setlocale(int category, char *locale) {
    return "C";
}
