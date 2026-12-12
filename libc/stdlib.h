/* stdlib.h -- 汎用ユーティリティ (設計は doc/libc.md)
 *
 * 段1 は atoi / abs / exit。malloc 一族は段2。
 * abs はワード幅 (IwaC の int は 8 バイト)。
 */
#ifndef STDLIB_H
#define STDLIB_H

#include <stddef.h>

int atoi(char *s);
int abs(int v);
void exit(int status);

#endif
