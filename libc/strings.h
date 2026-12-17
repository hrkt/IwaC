/* strings.h -- BSD の文字列小物 (設計は doc/libc.md) */
#ifndef STRINGS_H
#define STRINGS_H

#include <stddef.h>

int strcasecmp(char *a, char *b);
int strncasecmp(char *a, char *b, size_t n);

#endif
