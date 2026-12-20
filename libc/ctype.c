/* ctype.c -- 文字の分類と変換 (設計は doc/libc.md) */
#include <ctype.h>

int isdigit(int c) {
    return c >= 48 && c <= 57;
}

int islower(int c) {
    return c >= 97 && c <= 122;
}

int isupper(int c) {
    return c >= 65 && c <= 90;
}

int isalpha(int c) {
    return islower(c) || isupper(c);
}

int isalnum(int c) {
    return isalpha(c) || isdigit(c);
}

int isspace(int c) {
    return c == 32 || (c >= 9 && c <= 13);
}

int tolower(int c) {
    if (isupper(c))
        return c + 32;
    return c;
}

int toupper(int c) {
    if (islower(c))
        return c - 32;
    return c;
}

int iscntrl(int c) {
    return c < 32 || c == 127;
}

int isascii(int c) {
    return c >= 0 && c < 128;
}

int toascii(int c) {
    return c & 127;
}

int isprint(int c) {
    return c >= 32 && c < 127;
}

/* iswblank 等のワイド文字分類は libc/locale.c
 * (設計は doc/locale-design.md) */

int isxdigit(int c) {
    return isdigit(c) || (c >= 97 && c <= 102) ||
           (c >= 65 && c <= 70);
}

int isblank(int c) {
    return c == 32 || c == 9;
}

int isgraph(int c) {
    return c > 32 && c < 127;
}

int ispunct(int c) {
    return isgraph(c) && !isalnum(c);
}
