/* string.h -- 文字列とメモリ (設計は doc/libc.md) */
#ifndef STRING_H
#define STRING_H

#include <stddef.h>

size_t strlen(char *s);
char *strcpy(char *dst, char *src);
char *strncpy(char *dst, char *src, size_t n);
char *strcat(char *dst, char *src);
char *strncat(char *dst, char *src, size_t n);
int strcmp(char *a, char *b);
int strncmp(char *a, char *b, size_t n);
char *strchr(char *s, int c);
char *strrchr(char *s, int c);
/* 実体は strdup.c (malloc が要るため分けた) */
char *strdup(char *s);
char *strndup(char *s, size_t n);
size_t strspn(char *s, char *accept);
size_t strcspn(char *s, char *reject);
char *strsep(char **stringp, char *delim);
char *strstr(char *haystack, char *needle);
void bzero(void *s, size_t n);
char *strpbrk(char *s, char *accept);
void *memcpy(void *dst, void *src, size_t n);
void *memmove(void *dst, void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(void *a, void *b, size_t n);
size_t strlcpy(char *dst, char *src, size_t size);
size_t strlcat(char *dst, char *src, size_t size);
/* モードを "-rwxr-xr-x " の形 (12 バイト) にする */
void strmode(int mode, char *bp);

#endif
