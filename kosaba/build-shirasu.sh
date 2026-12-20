#!/bin/sh
# build-shirasu.sh -- 小容量版の iwac「shirasu」をビルドする
#
# この小容量版の名前は「shirasu」(2026-11-03 に命名)。
#
# 標準の iwac.elf はデータが大きく、データ領域が
# 1MB 級しかないボード (K210 の KosabaOS はデータ
# 1MB) には入らない。実機 (Sipeed Maix Dock / K210)
# で Hello World を達成したときに使われた容量縮小の
# 構成 (2026-11-03、KosabaOS 側で実証) を、正式な
# ビルドとして固定するのがこのスクリプト。
# コンパイルできるのは「小さいプログラム」だけに
# なる (hello.c 級をボード上でコンパイルするための
# 構成で、iwac 自身のセルフコンパイルは frag /
# 標準構成の仕事)。
#
# v65 から、容量は実行時のプリセットで選ぶ
# (doc/malloc-caps.md)。上限は src/01-head.c の
# caps_apply() にプリセット (shirasu / frag / std /
# big) として置かれ、表は起動時に malloc する。
# ビルド時のソース書き換え (旧来の sed 適用と件数
# チェック) は廃止した。本体 (../src/) はそのまま
# 組み、実機側のメモリ供給は kosaba_lib.c の
# アリーナ malloc で、大きさは -DARENA_BYTES で
# 渡す。shirasu のピーク実測 (v65、ホストでの
# wrap 実測) は約351KB → ARENA_BYTES = 389,120。
# 既定では std から始めて、入らなければ小さい
# プリセットへ自動で落ちる (setup_tables の自動
# 適合。段2まで含めて判定する)。この ELF は
# アリーナが shirasu 用の大きさなので、実機では
# 自動適合で shirasu に落ちて動く。
#
# 使い方:
#   ./kosaba/build-shirasu.sh
#     → kosaba/iwac-shirasu.elf ができる
#   作る前に、ホスト版 iwac で examples/hello-kosaba.c
#   を std と --caps shirasu でコンパイルし、出力が
#   一致することを確かめる (容量だけが違うことの確認)。
#
# ツール選択は build-kosaba.sh と同じ順 ($CC、隣の
# KosabaOS の tools、システムの riscv gcc)。ホスト版の
# ビルドには別に $HOSTCC (既定 gcc) を使う。
set -e
cd "$(dirname "$0")"

if [ -z "$CC" ] && [ -x "../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc" ]; then
    CC="../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc"
fi
CC=${CC:-riscv64-linux-gnu-gcc}
HOSTCC=${HOSTCC:-gcc}
echo "build-shirasu: CC=$CC HOSTCC=$HOSTCC"

WORK=shirasu-build
rm -rf "$WORK"
mkdir -p "$WORK"

# ホスト版 iwac を1つ作る (上限は実行時に選ぶ)
cat ../src/0*.c > "$WORK/iwac_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -I ../src -o "$WORK/iwac" "$WORK/iwac_all.c"

# 容量だけが違うことの確認: 同じ入力からは同じ出力
"$WORK/iwac" --kosaba ../examples/hello-kosaba.c > "$WORK/hello-std.elf"
"$WORK/iwac" --kosaba --caps shirasu ../examples/hello-kosaba.c > "$WORK/hello-shirasu.elf"
if ! cmp -s "$WORK/hello-std.elf" "$WORK/hello-shirasu.elf"; then
    echo "build-shirasu: 標準と shirasu でコンパイル結果が違います。止まります" >&2
    exit 1
fi
echo "build-shirasu: 標準と shirasu で hello-kosaba.c の出力が一致"

# KosabaOS 用の ELF を組む (アリーナは shirasu のピークに合わせる)
"$CC" -march=rv64gc -mabi=lp64 -mcmodel=medany -ffreestanding \
    -nostdlib -no-pie -Wl,--build-id=none -O2 \
    -DARENA_BYTES=389120 \
    -I ../src -T kosaba.ld -o iwac-shirasu.elf "$WORK/iwac_all.c" kosaba_lib.c kosaba_crt.S
echo "build-shirasu: iwac-shirasu.elf を作りました"
