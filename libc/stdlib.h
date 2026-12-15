/* stdlib.h -- 汎用ユーティリティ (設計は doc/libc.md)
 *
 * atoi / abs / exit と malloc 一族。
 * malloc の土台は KosabaOS の匿名 mmap
 * (sys/mman.h)。
 * abs はワード幅 (IwaC の int は 8 バイト)。
 */
#ifndef STDLIB_H
#define STDLIB_H

#include <stddef.h>

int atoi(char *s);
long strtol(char *s, char **endptr, int base);
long strtoll(char *s, char **endptr, int base);
int abs(int v);
void exit(int status);

/* BSD のプログラム名の受け口。実体は __progname
 * (err.h) で、スタートアップが argv[0] を入れる */
char *getprogname(void);
void setprogname(char *name);
void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

#endif
