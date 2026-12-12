/* stdio.h -- 標準入出力 (設計は doc/libc.md)
 *
 * 段1 は printf 一族と puts / putchar。
 * FILE (fopen / fread 等) は段2 で足す。
 * %d はワード 1 つを読む (IwaC の int は
 * 8 バイト)。長さ修飾子 (l / ll / z / j) は
 * 受け付けて、どれもワードとして扱う。
 */
#ifndef STDIO_H
#define STDIO_H

#include <stddef.h>
#include <stdarg.h>

#define EOF -1

int printf(char *fmt, ...);
int snprintf(char *buf, size_t n, char *fmt, ...);
int sprintf(char *buf, char *fmt, ...);
int vsnprintf(char *buf, size_t n, char *fmt, va_list ap);
int puts(char *s);
int putchar(int c);

#endif
