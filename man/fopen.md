# fopen - stream open functions

## Synopsis

```c
#include <stdio.h>

FILE *fopen(char *path, char *mode);
FILE *fdopen(int fd, char *mode);
int fclose(FILE *fp);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *fp);
size_t fwrite(void *ptr, size_t size, size_t nmemb, FILE *fp);
int fgetc(FILE *fp);
int getc(FILE *fp);
int getchar(void);
char *fgets(char *s, int size, FILE *fp);
int fputc(int c, FILE *fp);
int putchar(int c);
int fputs(char *s, FILE *fp);
int puts(char *s);
int fflush(FILE *fp);
int ferror(FILE *fp);
int feof(FILE *fp);
void clearerr(FILE *fp);
int fileno(FILE *fp);
void setbuf(FILE *fp, char *buf);
int fseek(FILE *fp, long offset, int whence);
long ftell(FILE *fp);
void rewind(FILE *fp);

extern FILE *stdin, *stdout, *stderr;
```

## Description

fopen は path のファイルを開いて FILE を返す。
fdopen は既に開いている fd を FILE で包む。
fclose で fd も閉じる。失敗したら fd は閉じない。
mode と fd の開き方は照合しない (割り切り)。
mode は "r" (読む)、"w" (作って書く。あれば
空にする)、"a" (追記) のどれかで、末尾の "b" は
受け付けて無視する。開ける FILE の数は同時に
8 つまで (stdin / stdout / stderr を含む)。

stdout は行バッファ、stderr はバッファなし。
setbuf(fp, NULL) でバッファなしにできる。

fread / fwrite は size バイトの要素を nmemb 個
読み書きし、読み書きできた要素数を返す。

fgetc / getc は 1 文字読んで返し、終端か失敗で
EOF (-1) を返す。fgets は改行まで (含む) を
最大で size - 1 文字読み、終端に '\0' を置く。

ferror はエラー表示、feof は終端表示を返す。
clearerr は両方を消す。fileno は相手の fd を返す。

fseek の whence は SEEK_SET / SEEK_CUR / SEEK_END。
ftell は現在の位置を返す。rewind は位置を
先頭へ戻し、エラー表示を消す。

## Return Values

fopen は失敗したら NULL を返し、errno を設定する。
fclose / fflush / fseek は成功で 0、失敗で EOF か
-1 を返す。

## See Also

printf(3), open(2), stat(2)

## Standards

POSIX に準拠する。ただし開ける FILE の数の上限
(8 つ) と、mode の "+" の扱いの細部は実装の
割り切り (Description 参照)。
