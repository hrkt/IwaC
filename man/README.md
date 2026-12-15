# man ページ

libc の関数の仕様を、使う側から見た形で書く場所。
ソースのコメントは「なぜこう書いたか」、こちらは
「どう使うか・何が返るか」を書く。

書式は roff ではなく Markdown にする。GitHub で
そのまま読めて、KosabaOS の man が素のまま表示
しても読める形を保つ (見出しとコードブロック程度)。

- [printf.md](printf.md) — printf 一族
- [fopen.md](fopen.md) — FILE 入出力

残り: malloc 一族、stat、getopt、err/warn、
fmt_scaled、string、ctype、open/read/write。
