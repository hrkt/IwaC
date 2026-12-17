/* ctype.h -- 文字の分類と変換 (設計は doc/libc.md) */
#ifndef CTYPE_H
#define CTYPE_H

int isdigit(int c);
int isxdigit(int c);
int isblank(int c);
int isgraph(int c);
int ispunct(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int islower(int c);
int isupper(int c);
int tolower(int c);
int toupper(int c);
int isprint(int c);
int iscntrl(int c);
int isascii(int c);
int toascii(int c);

#endif
