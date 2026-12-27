#!/bin/sh
# build-frag.sh -- 断片プロファイルの iwac をビルドする (段6)
#
# 段6 (小メモリでのセルフホスト、doc/linking.md) の作戦A:
# iwac の断片1つを訳すのに要る容量で iwac 自身を動かし、
# 断片同士を nori でつないでセルフホストする構成。
# shirasu (小さいプログラム用) では iwac 自身の断片は
# 訳せないので、実測した断片ピークに余裕を乗せた
# 「frag」プリセットを使う。
#
# v65 から、容量は実行時のプリセットで選ぶ
# (doc/malloc-caps.md)。上限は src/01-head.c の
# caps_apply() にプリセット (shirasu / frag / std /
# big) として置かれ、表は起動時に malloc する。
# ビルド時のソース書き換え (旧来の sed 適用と件数
# チェック) は廃止した: ホストで小さいプリセットで
# 動くバイナリが、そのまま実機のビルドになる。
# 実機側のメモリ供給は kosaba_lib.c のアリーナ
# malloc で、大きさは -DARENA_BYTES で渡す。
# frag のピーク実測 (v65、ホストでの wrap 実測):
#   段1 (前処理) 約381KB / 段2 (解析・生成) 約877KB
#   → ARENA_BYTES = 917,504 (ピーク + 約40KB)
# その後 cap の引き上げ (ノード・命令・ソース) に
# アリーナが追随せず、ピークは 1,133,776 バイト
# (2026-12-26 wrap 実測、全断片で同じ) まで増えて
# 917,504 を超え、通常の形では固定点が回らなく
# なった (doc/int-width-design.md 段4)。本人の
# 「アリーナを広げよう」で ARENA_BYTES =
# 1,310,720 (ピーク + 約177KB) へ広げた
# 既定では std から始めて、入らなければ小さい
# プリセットへ自動で落ちる (setup_tables の自動
# 適合。段2まで含めて判定する)。この ELF は
# アリーナが frag 用の大きさなので、実機では
# 自動適合で frag に落ちて動く。
#
# 実測のピーク (TU = 断片 (iwac.h 込み)、std での
# --stats、v65):
#   ノード 9,719 (02-parse) / 変数 736 (03-gen) /
#   命令 21,653 (03-gen、peephole 後。生成の瞬間
#   ピークは 21,680) / 再配置 2,151 (03-gen)
#   v65 で frag の上限はこの実測に合わせて
#   引き上げた: ノード 9,216 → 10,240、
#   変数 640 → 768、命令 21,504 → 22,528。
#   上限を超えた命令は v65 から asm_overflow の
#   印で確実にエラーになる (旧来は peephole で
#   減った後の数だけを見ていたため、超えた分が
#   静かに落ちることがあった)。
#
# 使い方:
#   ./kosaba/build-frag.sh               → kosaba/iwac-frag.elf (riscv64)
#   ARCH=arm64 ./kosaba/build-frag.sh    → kosaba/iwac-frag.elf (arm64)
#   作る前に、ホスト版 iwac で全断片を std と
#   --caps frag でオブジェクト化し、出力が一致
#   することを確かめる (容量だけが違うことの確認)。
set -e
cd "$(dirname "$0")"

LC_ALL=C
export LC_ALL

ARCH=${ARCH:-riscv64}
if [ "$ARCH" = "arm64" ]; then
    if [ -z "$CC" ]; then
        if [ -x "../../tools/aarch64-gcc/bin/aarch64-none-elf-gcc" ]; then
            CC="../../tools/aarch64-gcc/bin/aarch64-none-elf-gcc"
        elif [ -x "../../../kosaba-os/tools/aarch64-gcc/bin/aarch64-none-elf-gcc" ]; then
            CC="../../../kosaba-os/tools/aarch64-gcc/bin/aarch64-none-elf-gcc"
        fi
    fi
    CC=${CC:-aarch64-linux-gnu-gcc}
    ARCH_FLAGS="-march=armv8-a -Wl,--no-warn-rwx-segments -Wl,-z,max-page-size=4096"
    IWAC_ARCH_FLAG="--arch arm64"
elif [ "$ARCH" = "riscv64" ]; then
    if [ -z "$CC" ]; then
        if [ -x "../../tools/riscv-gcc/bin/riscv-none-elf-gcc" ]; then
            CC="../../tools/riscv-gcc/bin/riscv-none-elf-gcc"
        elif [ -x "../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc" ]; then
            CC="../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc"
        fi
    fi
    CC=${CC:-riscv64-linux-gnu-gcc}
    ARCH_FLAGS="-march=rv64gc -mabi=lp64 -mcmodel=medany"
    IWAC_ARCH_FLAG=""
else
    echo "build-frag: 未対応の ARCH=$ARCH (riscv64 / arm64)" >&2
    exit 1
fi
HOSTCC=${HOSTCC:-gcc}
echo "build-frag: ARCH=$ARCH CC=$CC HOSTCC=$HOSTCC"

WORK=frag-build
rm -rf "$WORK"
mkdir -p "$WORK"

# ホスト版 iwac を1つ作る (上限は実行時に選ぶ)
cat ../src/0*.c > "$WORK/iwac_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -I ../src -o "$WORK/iwac" "$WORK/iwac_all.c"

# 容量だけが違うことの確認: 全断片のオブジェクトが
# std と frag で一致すること (断片プロファイルの本分)
mkdir -p "$WORK/objs"
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    "$WORK/iwac" --kosaba $IWAC_ARCH_FLAG --elf ../src/$f.c > "$WORK/objs/$f-std.eo"
    "$WORK/iwac" --kosaba $IWAC_ARCH_FLAG --elf --caps frag ../src/$f.c > "$WORK/objs/$f-frag.eo"
    if ! cmp -s "$WORK/objs/$f-std.eo" "$WORK/objs/$f-frag.eo"; then
        echo "build-frag: $f のオブジェクトが std と frag で違います。止まります" >&2
        exit 1
    fi
done
"$WORK/iwac" --kosaba $IWAC_ARCH_FLAG --elf ../kosaba/kosaba_rt.c > "$WORK/objs/rt-std.eo"
"$WORK/iwac" --kosaba $IWAC_ARCH_FLAG --elf --caps frag ../kosaba/kosaba_rt.c > "$WORK/objs/rt-frag.eo"
if ! cmp -s "$WORK/objs/rt-std.eo" "$WORK/objs/rt-frag.eo"; then
    echo "build-frag: rt のオブジェクトが std と frag で違います。止まります" >&2
    exit 1
fi
echo "build-frag: 全断片のオブジェクトが std と frag で一致"

# KosabaOS 用の ELF を組む (アリーナは frag のピークに合わせる)
"$CC" $ARCH_FLAGS -ffreestanding \
    -nostdlib -no-pie -Wl,--build-id=none -O2 \
    -DARENA_BYTES=1310720 \
    -I ../src -T kosaba.ld -o iwac-frag.elf "$WORK/iwac_all.c" kosaba_lib.c kosaba_crt.S
echo "build-frag: iwac-frag.elf を作りました"

# 段6 の判定: データセグメントが 1.5MB 未満か。
# 元は K210 のデータ領域 1MB が狙いだったが、
# cap の引き上げで frag ピークが 1,133,776 バイト
# になり、アリーナを 1,310,720 へ広げた時点で
# 1MB には収まらなくなった (2026-12-26、本人の
# 判断)。判定は新しい実測 (アリーナ + 静的表)
# に余裕を乗せた 1.5MB へ移し、データ量の
# 膨れを検知する役目は残す。K210 級の小容量は
# shirasu (build-shirasu.sh、1MB 判定のまま) が
# 担う
memsz=$(readelf -l iwac-frag.elf | grep -A1 'LOAD.*0x0000000040200000' | tail -1 | awk '{print $2}')
if [ -n "$memsz" ]; then
    dec=$(printf '%d' "$memsz")
    echo "build-frag: データ $dec バイト"
    if [ "$dec" -ge 1572864 ]; then
        echo "build-frag: データが 1.5MB 以上あります。段6 の判定を超えています" >&2
        exit 1
    fi
    echo "build-frag: 1.5MB 未満に収まりました"
else
    echo "build-frag: データ量が読めませんでした (readelf の出力形式を確認)" >&2
    exit 1
fi
