/* stdlib.h -- 汎用ユーティリティ (設計は doc/libc.md)
 *
 * atoi / abs / exit。malloc 一族は後の段。
 * abs はワード幅 (IwaC の int は 8 バイト)。
 */
#ifndef STDLIB_H
#define STDLIB_H

#include <stddef.h>

int atoi(char *s);
int abs(int v);
void exit(int status);

#endif
