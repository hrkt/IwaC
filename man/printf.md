# printf - formatted output conversion

## Synopsis

```c
#include <stdio.h>

int printf(char *fmt, ...);
int fprintf(FILE *fp, char *fmt, ...);
int sprintf(char *buf, char *fmt, ...);
int snprintf(char *buf, size_t n, char *fmt, ...);
int vfprintf(FILE *fp, char *fmt, va_list ap);
int vsnprintf(char *buf, size_t n, char *fmt, va_list ap);
```

## Description

fmt の書式に従って引数を整形して出す。printf は
stdout へ、fprintf は fp へ、sprintf と snprintf は
buf へ書く。snprintf は最大で n - 1 文字を書き、
終端に '\0' を置く (n が 0 のときは何も書かない)。

変換指定は % の後に、フラグ、最小幅、精度 (. の後)、
長さ修飾子、変換文字の順で書く。

フラグ:
  -    左詰めにする
  +    符号を常に出す
  空白 符号の代わりに空白を出す
  #    0x / 0X / 先頭の 0 を付ける
  0    空きを 0 で埋める

最小幅と精度は 10 進数か * で書く。* のときは
int の引数から取る。

長さ修飾子 (l / ll / z / j) は受け付けるが、
IwaC の int は 8 バイトのワードなので、どれも
ワード 1 つとして読む。%d に int を渡しても
long を渡しても同じ形になる。

変換文字:
  d, i  符号付き 10 進数
  u     符号なし 10 進数
  x, X  16 進数
  o     8 進数
  c     1 文字
  s     文字列 (精度は最大文字数)
  p     ポインタ (0x 付き 16 進数、NULL は "(null)")
  %     % そのもの

浮動小数点 (%f 等) はまだ無い。

## Return Values

書いた文字数を返す。snprintf は、切り捨てが
無ければ書いたはずの文字数を返す。失敗したら
負の値を返す。

## See Also

fopen(3), puts(3), fmt_scaled(3)

## Standards

POSIX に準拠する。ただし浮動小数点変換 (%f 等)
はまだ無く、その点は未準拠。長さ修飾子の扱いは
IwaC のワード幅に合わせた割り切り (Description
参照)。
