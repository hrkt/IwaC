#!/bin/sh
# build.sh -- iwac 本体 (ホスト用) のビルド
#
# 本体は src/ の断片 (01-head.c 〜 07-main.c と 02b-decl.c、02c-fpconv.c、03-genstmt.c、03b-genfp.c、03c-regplan.c) に分かれている。
# 番号順に連結して1つの翻訳単位 (iwac_all.c) にしてから
# gcc でコンパイルする。各断片は src/iwac.h を
# #include するので、連結側では -I src で見つけさせる
# (2回目以降は include guard で消える)。
# iwac 自身にコンパイルさせるとき (セルフホスト) も、
# 複数ファイル入力で同じ並びを渡せば同じ意味になる。
#
# 使い方: ./build.sh   → ./iwac ができる
# コンパイラは $CC で差し替えられる (既定は gcc)
set -e
cd "$(dirname "$0")"

CC=${CC:-gcc}
echo "build: CC=$CC"
cat src/0*.c > iwac_all.c
"$CC" -std=c11 -Wall -Wextra -O2 -I src -o iwac iwac_all.c
echo "build: iwac を作りました"
