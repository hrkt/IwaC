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
#include <sys/types.h>

/* MB_CUR_MAX は現在の LC_CTYPE に応じた式
 * (実体は libc/locale.c)。mbtowc / mblen の
 * 宣言は wchar.h */
int __mb_cur_max(void);
#define MB_CUR_MAX __mb_cur_max()
int mbtowc(int *pwc, char *s, size_t n);
int mblen(char *s, size_t n);
int wctomb(char *s, int wc);

/* pwd 移植 (2026-12-24) で追加 */
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

int atoi(char *s);
long strtol(char *s, char **endptr, int base);
long strtoll(char *s, char **endptr, int base);
unsigned long strtoul(char *s, char **endptr, int base);
unsigned long strtoull(char *s, char **endptr, int base);
int abs(int v);
void exit(int status);
/* 異常終了 (C17)。実体は libc/abort.c。
 * Berkeley DB 1.85 が内部の矛盾で呼ぶ */
void abort(void);

/* BSD のプログラム名の受け口。実体は __progname
 * (err.h) で、スタートアップが argv[0] を入れる */
char *getprogname(void);
void setprogname(char *name);
/* 環境変数 (実体は libc/env.c、man getenv)。
 * environ は libc が所有する表で、起動時に
 * envp (入口 a2) を写す。putenv は POSIX と
 * 違い写しを取る割り切り (man に明記)。
 * strtonum は OpenBSD の範囲つき変換。
 * getbsize はブロック大きさの目安 (512 固定) */
extern char **environ;
char *getenv(char *name);
int setenv(char *name, char *value, int overwrite);
int unsetenv(char *name);
int putenv(char *string);
int clearenv(void);
long long strtonum(char *nptr, long long minval,
                   long long maxval, char **errstrp);
char *getbsize(int *headerlenp, long *blocksizep);
void *reallocarray(void *optr, size_t nmemb, size_t size);
void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

/* cp/mv/rm/mkdir/rmdir 移植 (2026-12-19) で追加。
 * 実体は libc/file.c。realpath は字句的な
 * 正規化のみ (リンクが無いため)。
 * setmode/getmode は BSD のモード文字列解析で、
 * 8進と [ugoa][+-=][rwxXst] の範囲。
 * arc4random_buf は暗号用途には使えない
 * 簡易な乱数 (rm -P の上書き用) */
char *realpath(char *path, char *resolved);
void *setmode(char *mode_str);
mode_t getmode(void *set, mode_t mode);
void arc4random_buf(void *buf, size_t nbytes);

/* 一時ファイル (POSIX)。実体は libc/file.c。
 * template の末尾の XXXXXX を置き換えて
 * O_CREAT | O_EXCL で作り、fd を返す。
 * Berkeley DB 1.85 が一時ファイルに使う
 * (man/mkstemp.md、2026-12-25) */
int mkstemp(char *template);

#endif
