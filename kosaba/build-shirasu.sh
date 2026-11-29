#!/bin/sh
# build-shirasu.sh -- 小容量版の iwac「shirasu」をビルドする
#
# この小容量版の名前は「shirasu」(2026-11-03 に命名)。
#
# 標準の iwac.elf は静的データが約1.75MB あり、データ領域が
# 1MB 級しかないボード (K210 の KosabaOS はデータ 1MB) には
# 入らない。実機 (Sipeed Maix Dock / K210) で Hello World を
# 達成したときに使われた容量縮小の構成 (2026-11-03、
# KosabaOS 側で実証) を、正式なビルドとして固定するのが
# このスクリプト。本体 (../src/) には手を入れず、コピーした
# 断片に「容量プロファイル」を書き換えで適用してから、
# 標準と同じ kosaba_crt.S / kosaba_lib.c / kosaba.ld で組む。
#
# 容量プロファイル (標準 → 小容量):
#   ノード表        12288 → 2048
#   命令表          24576 → 4096 (パッチ表と分岐緩和の印も同じ数)
#   変数表          1280  → 256
#   文字列プール    24576 → 4096 バイト (個数 768 は不変)
#   ソース上限      約464KB → 約32KB
#   展開バッファ    約464KB → 約32KB
#   配列初期値プール 49152 → 1024 要素 (v40)
# このとき出来る iwac の静的データは約371KB。コンパイル
# できるのは「小さいプログラム」だけになる (hello.c 級を
# ボード上でコンパイルするための構成で、iwac 自身の
# セルフコンパイルは標準構成の仕事)。
#
# 書き換えの約束:
#   表の大きさだけでなく、上限を調べる側の数字も一緒に
#   書き換える。片方だけ縮めると、大きい入力でバッファを
#   溢れて壊れる (実機構成のその場コピーでは実際に
#   ガード側が標準のまま残っていた。ここでは直してある)。
#   置換は対象ファイルごとに「何件替わったか」を数えて
#   確かめ、合わなければ止まる。本体側で数字の書き方が
#   変わったら、それに気付くための仕掛け。
#
# 使い方:
#   ./kosaba/build-shirasu.sh
#     → kosaba/iwac-shirasu.elf ができる
#   作る前に、小容量の iwac (ホスト版) と標準の iwac で
#   examples/hello-kosaba.c をコンパイルし、出力が一致
#   することを確かめる (容量だけが違うことの確認)。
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
for f in ../src/0*.c; do
    cp "$f" "$WORK/"
done

# 書き換えの道具: ファイルと「元の文字列 → 後の文字列」と
# 期待する件数を渡す。件数が合わなければ止まる。
# 文字列は固定文字列として扱う (perl の \Q...\E)
apply() {
    file=$1; from=$2; to=$3; want=$4
    n=$(grep -c -F -- "$from" "$WORK/$file" || true)
    if [ "$n" != "$want" ]; then
        echo "build-shirasu: $file の '$from' が $n 件 (期待 $want 件)。本体が変わったかもしれないので止まります" >&2
        exit 1
    fi
    FROM="$from" TO="$to" perl -pi -e 's/\Q$ENV{FROM}\E/$ENV{TO}/g' "$WORK/$file"
    echo "build-shirasu: $file: '$from' → '$to' ($n 件)"
}

# 02-parse.c: ノード表と変数表と文字列プール。
# str_pool は [24576] が他と重なるので先に名指しで替える
apply 02-parse.c 'str_pool[24576]' 'str_pool[4096]' 1
apply 02-parse.c '[12288]' '[2048]' 6
apply 02-parse.c 'node_qual_bits[1536]' 'node_qual_bits[256]' 1
# 関数内 static の対応表 (v64): iwac 自身のソースは
# 関数内 static を使わないので小さくする
apply 02b-decl.c 'sl_func[256]' 'sl_func[32]' 1
apply 02b-decl.c 'sl_name[256]' 'sl_name[32]' 1
apply 02b-decl.c 'sl_len[256]' 'sl_len[32]' 1
apply 02b-decl.c 'sl_idx[256]' 'sl_idx[32]' 1
apply 02b-decl.c 'sl_arr[256]' 'sl_arr[32]' 1
apply 02b-decl.c 'nsl >= 256' 'nsl >= 32' 1
apply 02-parse.c 'nnode >= 12288' 'nnode >= 2048' 1
apply 02-parse.c 'str_used >= 24575' 'str_used >= 4095' 1
apply 02-parse.c '[1280]' '[256]' 13
apply 02-parse.c '[1024]' '[256]' 3
apply 02b-decl.c 'arr_nfref >= 1024' 'arr_nfref >= 256' 1
apply 02-parse.c 'fp_nbits >= 1024' 'fp_nbits >= 256' 1
apply 02-parse.c 'nvar >= 1280' 'nvar >= 256' 2
apply 02-parse.c 'arr_init_pool[49152]' 'arr_init_pool[1024]' 1
apply 02b-decl.c 'arr_init_used >= 49152' 'arr_init_used >= 1024' 3
# 03-gen.c: 命令表 (5つ+緩和の印)。パッチ表は v49 で
# 03-genstmt.c へ分かれた
apply 03-gen.c '[24576]' '[4096]' 6
apply 03-genstmt.c '[24576]' '[4096]' 1
# branch_long を消すループの上限も命令表に合わせる (v27 で追加
# されたループ。これを忘れると小さい配列をはみ出して書く)
apply 03-genstmt.c 'i < 24576' 'i < 4096' 1
# 05-input.c: ソースの箱と上限のガード (3か所)。
# エラー表示の数字も合わせる (2か所)
apply 05-input.c 'src_buf[475136]' 'src_buf[32768]' 1
apply 05-input.c '475135' '32767' 3
apply 05-input.c '475120' '32752' 1
apply 05-input.c '約464KBまで' '約32KBまで' 3
# 06-preproc.c: 展開バッファと上限のガード。#define の表は
# 標準は利用者分 64 + 定義済み 2 = 66 だが、iwac 自身の
# ソースは #define を使わないので利用者分 16 + 2 = 18 に
# 絞る (v50)
apply 06-preproc.c 'exp_buf[475136]' 'exp_buf[32768]' 1
apply 06-preproc.c 'exp_len >= 475135' 'exp_len >= 32767' 1
apply 06-preproc.c 'def_names[66]' 'def_names[18]' 1
apply 06-preproc.c 'def_name_len[66]' 'def_name_len[18]' 1
apply 06-preproc.c 'def_text[66]' 'def_text[18]' 1
apply 06-preproc.c 'def_text_len[66]' 'def_text_len[18]' 1
apply 06-preproc.c 'ndef - ndef_base >= 64' 'ndef - ndef_base >= 16' 1
apply 06-preproc.c '#define は64個までです' '#define は16個までです' 1
# #include の置き場 (v51): 小容量でも実用になる大きさに
apply 06-preproc.c 'inc_arena[131072]' 'inc_arena[16384]' 1

# 小容量の iwac (ホスト版) と、標準の iwac (ホスト版) を作る
cat "$WORK"/0*.c > "$WORK/iwac_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/iwac-shirasu" "$WORK/iwac_all.c"
cat ../src/0*.c > "$WORK/iwac_std_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/iwac-std" "$WORK/iwac_std_all.c"

# 容量だけが違うことの確認: 同じ入力からは同じ出力
"$WORK/iwac-std" --kosaba ../examples/hello-kosaba.c > "$WORK/hello-std.elf"
"$WORK/iwac-shirasu" --kosaba ../examples/hello-kosaba.c > "$WORK/hello-shirasu.elf"
if ! cmp -s "$WORK/hello-std.elf" "$WORK/hello-shirasu.elf"; then
    echo "build-shirasu: 標準と小容量でコンパイル結果が違います。止まります" >&2
    exit 1
fi
echo "build-shirasu: 標準と小容量で hello-kosaba.c の出力が一致"

# KosabaOS 用の ELF を組む (標準版と同じ舞台)
"$CC" -march=rv64gc -mabi=lp64 -mcmodel=medany -ffreestanding \
    -nostdlib -no-pie -Wl,--build-id=none -O2 \
    -T kosaba.ld -o iwac-shirasu.elf "$WORK/iwac_all.c" kosaba_lib.c kosaba_crt.S
echo "build-shirasu: iwac-shirasu.elf を作りました"
