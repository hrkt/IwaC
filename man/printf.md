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
  #    0x / 0X / 先頭の 0 を付ける。浮動小数点では
       小数点を必ず出し、%g / %G では末尾の 0 も残す
  0    空きを 0 で埋める (浮動小数点では符号と
       0x の後ろに入る。inf / nan には効かない)

最小幅と精度は 10 進数か * で書く。* のときは
int の引数から取る。

長さ修飾子 (h / hh / l / ll / z / j / t / q) は
受け付ける。整数変換は引数の置き場
(8 バイトのスロット) をそのまま読む。
LP64 で int (4 バイト) は符号拡張、
unsigned int はゼロ拡張した正規形で渡るので、
%d / %u でも %ld / %lu / %zu でも同じ形で
読める。%hd / %hhd の切り詰めはしない。
浮動小数点変換は
double を読む (%lf も同じ)。long double は無い。

変換文字:
  d, i  符号付き 10 進数
  u     符号なし 10 進数
  x, X  16 進数
  o     8 進数
  c     1 文字
  s     文字列 (精度は最大文字数)
  p     ポインタ (0x 付き 16 進数、NULL は "(nil)")
  %     % そのもの
  f, F  浮動小数点、固定小数点表記 (123.456)
  e, E  浮動小数点、指数表記 (1.234560e+02)
  g, G  浮動小数点、%e と %f の短い方
  a, A  浮動小数点、16 進表記 (0x1.8p+0)

浮動小数点変換の精度は、%f / %F / %e / %E では
小数点以下の桁数、%g / %G では有効数字の桁数
(0 は 1 として扱う)、%a / %A では 16 進小数部の
桁数を表す。省略時の精度は %f / %e / %g が 6、
%a は正確に表せるだけ出す。

%g / %G は、有効数字に丸めた後の指数 X が
-4 <= X < 精度 のとき %f 形、それ以外は %e 形に
なり、末尾の 0 と小数点は落とす (# のときは残す)。
指数部は少なくとも 2 桁出す。

変換は double の正確な 10 進展開から丸める
(最近接偶数)。精度を大きくしても正確な展開の
範囲 (整数部最大 309 桁、小数部最大約 1074 桁)
までは正確で、それを超えた分は 0 で埋める。
無限大は inf / INF、非数は nan / NAN と出し、
符号フラグはこれらにも付く。負のゼロは
-0.000000 のように符号を出す。

変換の核は libc/fmt_float.c にある。printf を
使うプログラムは stdio.c と一緒にリンクする
(設計は doc/printf-float.md)。

## Return Values

書いた文字数を返す。snprintf は、切り捨てが
無ければ書いたはずの文字数を返す。失敗したら
負の値を返す。

## See Also

fopen(3), puts(3), fmt_scaled(3)

## Standards

POSIX に準拠する。浮動小数点変換 (%f / %e / %g /
%a と大文字形) も含む。割り切りは次の点。
長さ修飾子の扱いは引数の置き場の幅に
合わせたもの (Description 参照)。long double (%Lf 等) は
無い。ロケールの小数点文字は常に '.' で、
桁区切り (') は無い。
