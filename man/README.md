# man ページ

libc の関数の仕様を、使う側から見た形で書く場所。
ソースのコメントは「なぜこう書いたか」、こちらは
「どう使うか・何が返るか」を書く。

書式は KosabaOS の man がそのまま表示する
プレーンテキスト (share/man/<name>.txt) に合わせる。
rootfs へ持っていけば実機でも `man printf` と引ける。

- printf.txt — printf 一族
- fopen.txt — FILE 入出力

残り: malloc 一族、stat、getopt、err/warn、
fmt_scaled、string、ctype、open/read/write。
