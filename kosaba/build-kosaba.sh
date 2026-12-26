#!/bin/sh
# build-kosaba.sh -- iwac 自体を KosabaOS のユーザープログラム
# (iwac.elf) としてビルドする (v15)
#
# iwac 本体 (../src/ の断片) には手を入れない。横に置く
# 3つのファイルで舞台を変える:
#   kosaba_crt.S  入口 _start。決め打ちの argv
#                 { "iwac", "--kosaba", "hello.c" } を合成して
#                 main を呼び、最後に exit システムコールで帰る
#   kosaba_lib.c  iwac が頼る4つの外部関数 (write / open /
#                 read / close) を KosabaOS のシステムコールで
#                 実装したもの。fd=1 の出力は hello.elf という
#                 ファイルへ、fd=2 はコンソールの putc へ
#   kosaba.ld     配置 (0x40000000、OS 側 user.ld と同じ約束)
#
# 使い方:
#   ./kosaba/build-kosaba.sh               → kosaba/iwac.elf (riscv64)
#   ARCH=arm64 ./kosaba/build-kosaba.sh    → kosaba/iwac.elf (arm64)
# できた ELF を OS のファイルシステムに置き、OS のファイル
# hello.c を用意してシェルから `run iwac.elf --kosaba hello.c` すると、
# hello.elf が作られる。続けて `run hello.elf` で実行できる。
#
# メモリ配置は OS の約束どおり: コード 0x40000000
# (読み+実行)、データ 0x40200000 (読み書き)。OS 側で
# データ領域が新設された (KosabaOS 9416180) ため、
# iwac.elf は OS 本線でそのまま動く (統合検証済み)。
#
# ツール選択 (OS の build.sh と同じ順):
#   1. $CC 環境変数
#   2. 隣の tools (../../tools または ../../../kosaba-os/tools)
#   3. システムのクロス gcc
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
else
    echo "build-kosaba: 未対応の ARCH=$ARCH (riscv64 / arm64)" >&2
    exit 1
fi
echo "build-kosaba: ARCH=$ARCH CC=$CC"

# 本体は src/ の断片を番号順に連結して1つの翻訳単位にする
# (ホスト版の build.sh と同じ約束)
cat ../src/0*.c > iwac_all.c

# -ffreestanding / -nostdlib は OS のユーザープログラムと
# 同じ決め事 (0x40000000 に置かれるため)
"$CC" $ARCH_FLAGS -ffreestanding \
    -nostdlib -no-pie -Wl,--build-id=none -O2 \
    -I ../src -T kosaba.ld -o iwac.elf iwac_all.c kosaba_lib.c kosaba_crt.S
echo "build-kosaba: iwac.elf を作りました"
