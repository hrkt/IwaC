/* libgen.h -- パスの末尾と親 (POSIX)
 *
 * basename / dirname は POSIX の形。
 * 実体は libc/libgen.c (自作)。引数は
 * 書き換えず、静的バッファへのポインタを
 * 返す割り切り (man/basename.md 参照)。
 */
#ifndef LIBGEN_H
#define LIBGEN_H

char *basename(char *path);
char *dirname(char *path);

#endif
