/* stdio.h -- 標準入出力 (設計は doc/libc.md)
 *
 * 段1 は printf 一族と puts / putchar。
 * 段2 で FILE を足した: stdin / stdout /
 * stderr、fopen / fclose / fread / fwrite /
 * fgetc / fputc / fgets / fputs / fprintf /
 * fflush / ferror / feof / fseek / ftell。
 * 目安は wc を移植するのに足りる最低限。
 *
 * %d はワード 1 つを読む (IwaC の int は
 * 8 バイト)。長さ修飾子 (l / ll / z / j) は
 * 受け付けて、どれもワードとして扱う。
 *
 * FILE の中身はここに見えている (malloc が
 * まだ無いので、実体は stdio.c の静的な表)。
 * 利用者は中身に触らない約束。
 */
#ifndef STDIO_H
#define STDIO_H

#include <stddef.h>
#include <sys/cdefs.h>
#include <stdarg.h>

#define EOF -1
#define BUFSIZ 512

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

struct FILE {
    int fd;
    int flags;      /* 下の FILE_* の組み合わせ */
    char *buf;      /* バッファ (静的な表の中) */
    long cap;       /* バッファの大きさ */
    long pos;       /* 読み: 次の位置 / 書き: 使用量 */
    long len;       /* 読み: 有効なバイト数 */
};

typedef struct FILE FILE;

/* 実体は stdio.c の表。ファイル範囲の初期化子
 * がアドレス定数を受けないので、BSD と同じく
 * マクロで表の要素を指す */
/* 仮定義で宣言する (errno.h の注記参照) */
FILE __file_table[8];
#define stdin (&__file_table[0])
#define stdout (&__file_table[1])
#define stderr (&__file_table[2])

FILE *fopen(char *path, char *mode);
/* fdopen は POSIX。既に開いている fd を FILE で包む。
 * fclose で fd も閉じる (wc 最新版の移植で追加) */
FILE *fdopen(int fd, char *mode);
/* 実体は libc/file.c (man/fileops.md)。
 * rename は通常ファイルのコピー+unlink、
 * ディレクトリは EXDEV */
int rename(char *oldpath, char *newpath);
int remove(char *path);
FILE *freopen(char *path, char *mode, FILE *fp);
int fclose(FILE *fp);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *fp);
size_t fwrite(void *ptr, size_t size, size_t nmemb, FILE *fp);
int fgetc(FILE *fp);
int getc(FILE *fp);
int getchar(void);
char *fgets(char *s, int size, FILE *fp);
long getline(char **lineptr, size_t *n, FILE *fp);
char *fgetln(FILE *fp, size_t *lenp);
int fputc(int c, FILE *fp);
int fputs(char *s, FILE *fp);
int fflush(FILE *fp);
int ferror(FILE *fp);
void rewind(FILE *fp);
int feof(FILE *fp);
int fseek(FILE *fp, long offset, int whence);
long ftell(FILE *fp);
int fileno(FILE *fp);
void clearerr(FILE *fp);
void setbuf(FILE *fp, char *buf);
int setvbuf(FILE *fp, char *buf, int mode, size_t size);
int fseeko(FILE *fp, long offset, int whence);
long ftello(FILE *fp);

int printf(char *fmt, ...);
int fprintf(FILE *fp, char *fmt, ...);
int vfprintf(FILE *fp, char *fmt, va_list ap);
int snprintf(char *buf, size_t n, char *fmt, ...);
int sprintf(char *buf, char *fmt, ...);
int vsnprintf(char *buf, size_t n, char *fmt, va_list ap);
/* 実体は strdup.c (malloc が要るため分けた) */
int vasprintf(char **strp, char *fmt, va_list ap);
int asprintf(char **strp, char *fmt, ...);
int puts(char *s);
int putchar(int c);

#endif
