#!/bin/sh
# build-frag.sh -- 断片プロファイルの iwac をビルドする (段6)
#
# 段6 (小メモリでのセルフホスト、doc/linking.md) の作戦A:
# 容量の定数を「iwac の断片1つを訳すのに要る大きさ」に
# 合わせた第2の小容量プロファイル。shirasu (小さい
# プログラム用) では iwac 自身の断片は訳せないので、
# 実測した断片ピークに余裕を乗せた値にしてある。
# 名前は当面の呼び名で、正式な命名は保留。
#
# 実測のピーク (2026-11-20、v49、TU = decls.c + 断片):
#   ノード 9,047 (02-parse) / 命令 18,418 (02-parse。
#   v49 で 03-gen を分割し、最大の TU は 03-gen の
#   23,380 から 02-parse に移った)
#   (2026-11-24、v61 で更新: ノード 9,216
#   (02-parse、断片上限と同数) / 9,214 (03-gen) /
#   命令 21,097 (03-gen)。v61 の直接更新は
#   03-gen の上限超過を避けて 03-genstmt 側に
#   置いた。データは 1,044,256 バイト)
#   再配置 1,493 (02-parse) / 変数 556 (02-parse)
#   関数 236 / 文字列 7,005 バイト
#   入力 168,913 バイト (02-parse、展開後も同量)
#
# 容量プロファイル (標準 → 断片):
#   ノード表        12288 → 9216 (v48 で 8448 から引き上げ:
#                   実測ピーク 9,047 は 02-parse)
#   命令表          24576 → 21504 (v48 で初めて下げて
#                   24064、v56・v57 で微減、v58 で
#                   さらに微減: 実測ピーク 20,824 は
#                   03-gen、対して +3.3%。インライン化
#                   (v58) の表と変数表の引き上げの
#                   置き場を捻出するため)
#   ループ最適化表   ループ 256 → 64、ポインタ
#                   512 → 128、変更箇所 1024 → 64、
#                   被害変数プール 256 → 64
#                   (v57: 実測ピークはループ 34・
#                   ポインタ 58・変更 45。v62 で
#                   再実測: ループ 41・ポインタ 86・
#                   変更 45・被害変数 45、すべて
#                   04-encode の TU が最大。ポインタ
#                   80 では 04-encode の後半のループが
#                   断片側だけ落ちて標準と生成が割れた
#                   ため引き上げた)
#   再配置表         6144 → 2304 (v46 で 2048 から引き上げ:
#                   実測ピーク 1,493 は 02-parse)
#   変数表           1280 → 640 (v46 で 512 から引き上げ、
#                   v58 で 640 へ: インライン化の複製
#                   変数の絶対上限に合わせる。実測ピーク
#                   570 は 02-parse の素の変数)
#   文字列プール    24576 → 8192 バイト
#   ソース上限      約464KB → 169KB (v48 で 160KB から
#                   引き上げ、v58 で 169KB へ: 実測
#                   ピーク 172,281 は decls + 02-parse)
#   展開バッファ    約464KB → 169KB (同上)
#   配列初期値プール 49152 → 1024 要素 (v48 で 4096 から
#                   下げる: iwac 自身のソースでは現れず、
#                   shirasu と同じ値。相殺の残り)
#   浮動小数点リテラル表 1024 → 512 個 (v46)
# 狙いは静的データ 1MB 未満 (K210 のデータ領域)。
# 出来た ELF のデータ量を最後に測り、1MB 以上なら
# 失敗として止まる (段6 の判定そのもの)。
#
# 書き換えの約束は build-shirasu.sh と同じ: 表と
# ガード側の数字を一緒に替え、件数を数えて確かめる。
#
# 使い方:
#   ./kosaba/build-frag.sh
#     → kosaba/iwac-frag.elf ができる
#   作る前に、断片プロファイルの iwac (ホスト版) と
#   標準の iwac で iwac の全断片をオブジェクト化し、
#   出力が一致することを確かめる (容量だけが違う
#   ことの確認。shirasu の hello 一致確認に相当)。
set -e
cd "$(dirname "$0")"

if [ -z "$CC" ] && [ -x "../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc" ]; then
    CC="../../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc"
fi
CC=${CC:-riscv64-linux-gnu-gcc}
HOSTCC=${HOSTCC:-gcc}
echo "build-frag: CC=$CC HOSTCC=$HOSTCC"

WORK=frag-build
rm -rf "$WORK"
mkdir -p "$WORK"
for f in ../src/0*.c; do
    cp "$f" "$WORK/"
done

apply() {
    file=$1; from=$2; to=$3; want=$4
    n=$(grep -c -F -- "$from" "$WORK/$file" || true)
    if [ "$n" != "$want" ]; then
        echo "build-frag: $file の '$from' が $n 件 (期待 $want 件)。本体が変わったかもしれないので止まります" >&2
        exit 1
    fi
    FROM="$from" TO="$to" perl -pi -e 's/\Q$ENV{FROM}\E/$ENV{TO}/g' "$WORK/$file"
    echo "build-frag: $file: '$from' → '$to' ($n 件)"
}

# 02-parse.c: ノード表・変数表・文字列プール
apply 02-parse.c 'str_pool[24576]' 'str_pool[8192]' 1
apply 02-parse.c '[12288]' '[9216]' 6
apply 02-parse.c 'node_qual_bits[1536]' 'node_qual_bits[1152]' 1
apply 02-parse.c 'str_off[768]' 'str_off[256]' 1
apply 02-parse.c 'str_len[768]' 'str_len[256]' 1
apply 02-parse.c 'str_addr[768]' 'str_addr[256]' 1
apply 02-parse.c 'nstr >= 768' 'nstr >= 256' 1
# 関数内 static の対応表 (v64): iwac 自身のソースは
# 関数内 static を使わないので、断片側は小さくする
# (enum の表と同じ扱い)
apply 02b-decl.c 'sl_func[256]' 'sl_func[64]' 1
apply 02b-decl.c 'sl_name[256]' 'sl_name[64]' 1
apply 02b-decl.c 'sl_len[256]' 'sl_len[64]' 1
apply 02b-decl.c 'sl_idx[256]' 'sl_idx[64]' 1
apply 02b-decl.c 'sl_arr[256]' 'sl_arr[64]' 1
apply 02b-decl.c 'nsl >= 256' 'nsl >= 64' 1
apply 02-parse.c 'nnode >= 12288' 'nnode >= 9216' 1
apply 02-parse.c 'str_used >= 24575' 'str_used >= 8191' 1
apply 02-parse.c '[1280]' '[640]' 13
apply 02-parse.c '[1024]' '[512]' 3
apply 02b-decl.c 'arr_nfref >= 1024' 'arr_nfref >= 512' 1
apply 02-parse.c 'fp_nbits >= 1024' 'fp_nbits >= 512' 1
# enum の列挙子の表 (v47): iwac 自身のソースは enum を
# 使わないので、断片側は小さくする (タグ表は小さいので
# そのまま)
apply 02-parse.c 'econ_names[256]' 'econ_names[32]' 1
apply 02-parse.c 'econ_name_len[256]' 'econ_name_len[32]' 1
apply 02-parse.c 'econ_val[256]' 'econ_val[32]' 1
apply 02b-decl.c 'necon >= 256' 'necon >= 32' 1
apply 02-parse.c 'nvar >= 1280' 'nvar >= 640' 2
# 配列初期値プール (v40): 表と 02b 側のガードを一緒に
apply 02-parse.c 'arr_init_pool[49152]' 'arr_init_pool[1024]' 1
apply 02b-decl.c 'arr_init_used >= 49152' 'arr_init_used >= 1024' 3
# 03-gen.c: 命令表 (5つ+緩和の印) と再配置表。パッチ表と
# その掃引は v49 で 03-genstmt.c へ分かれた
apply 03-gen.c '[6144]' '[2304]' 3
apply 03-gen.c 'obj_nreloc < 6144' 'obj_nreloc < 2304' 2
apply 03-gen.c '[24576]' '[21504]' 6
apply 03-gen.c 'nasm >= 24576' 'nasm >= 21504' 1
apply 03-genstmt.c '[24576]' '[21504]' 1
apply 03-genstmt.c 'nasm >= 24576' 'nasm >= 21504' 1
apply 03-genstmt.c 'i < 24576' 'i < 21504' 1
# レジスタ割り付けの表 (v56): 変数番号で引く3つの表は、
# 変数表と同じ 640 に絞る (実測ピーク 570 は TU 最大。
# nvar のガードが先に止めるので安全)
apply 03-gen.c '[1280]' '[640]' 3
# ループ最適化の表 (v57): ループ・ポインタ・変更箇所の
# 表を TU の実測ピークに合わせて絞る (ピークは
# ループ 34・ポインタ 58・変更 45)
apply 03-gen.c 'xform_loop_node[256]' 'xform_loop_node[64]' 1
apply 03-gen.c 'xform_loop_first[256]' 'xform_loop_first[64]' 1
apply 03-gen.c 'xform_loop_cnt[256]' 'xform_loop_cnt[64]' 1
apply 03-gen.c 'xform_nloops < 256' 'xform_nloops < 64' 1
apply 03-gen.c 'xform_ptr_base[512]' 'xform_ptr_base[128]' 1
apply 03-gen.c 'xform_ptr_kind[512]' 'xform_ptr_kind[128]' 1
apply 03-gen.c 'xform_ptr_ind[512]' 'xform_ptr_ind[128]' 1
apply 03-gen.c 'xform_ptr_esz[512]' 'xform_ptr_esz[128]' 1
apply 03-gen.c 'xform_ptr_slot[512]' 'xform_ptr_slot[128]' 1
apply 03-gen.c 'xform_loop_vfirst[256]' 'xform_loop_vfirst[64]' 1
apply 03-gen.c 'xform_loop_vcnt[256]' 'xform_loop_vcnt[64]' 1
apply 03-gen.c 'xform_vict_var[256]' 'xform_vict_var[64]' 1
apply 03-gen.c 'xform_nvict + nvict > 256' 'xform_nvict + nvict > 64' 1
apply 03-gen.c 'xform_nptrs + np <= 512' 'xform_nptrs + np <= 128' 1
apply 03-gen.c 'xform_mod_node[1024]' 'xform_mod_node[64]' 1
apply 03-gen.c 'xform_mod_var[1024]' 'xform_mod_var[64]' 1
apply 03-gen.c 'xform_mod_delta[1024]' 'xform_mod_delta[64]' 1
apply 03-gen.c 'xform_nmods + scan_nmod > 1024' 'xform_nmods + scan_nmod > 64' 1
# 05-input.c: ソースの箱と上限のガード (3か所)、表示 (2か所)
apply 05-input.c 'src_buf[475136]' 'src_buf[173056]' 1
apply 05-input.c '475135' '173055' 3
apply 05-input.c '475120' '173040' 1
apply 05-input.c '約464KBまで' '約169KBまで' 3
# 06-preproc.c: 展開バッファと上限のガード。#define の表は
# 標準は利用者分 64 + 定義済み 2 = 66 だが、iwac 自身の
# ソースは #define を使わないので利用者分 16 + 2 = 18 に
# 絞る (v50)
apply 06-preproc.c 'exp_buf[475136]' 'exp_buf[173056]' 1
apply 06-preproc.c 'exp_len >= 475135' 'exp_len >= 173055' 1
apply 06-preproc.c 'def_names[66]' 'def_names[18]' 1
apply 06-preproc.c 'def_name_len[66]' 'def_name_len[18]' 1
apply 06-preproc.c 'def_text[66]' 'def_text[18]' 1
apply 06-preproc.c 'def_text_len[66]' 'def_text_len[18]' 1
apply 06-preproc.c 'ndef - ndef_base >= 64' 'ndef - ndef_base >= 16' 1
apply 06-preproc.c '#define は64個までです' '#define は16個までです' 1
# #include の置き場 (v51): iwac 自身のソースは取り込みを
# 使わないので、断片プロファイルでは最小に絞る
apply 06-preproc.c 'inc_arena[131072]' 'inc_arena[2048]' 1

# 断片プロファイルの iwac (ホスト版) と標準の iwac を作る
cat "$WORK"/0*.c > "$WORK/iwac_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/iwac-frag" "$WORK/iwac_all.c"
cat ../src/0*.c > "$WORK/iwac_std_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/iwac-std" "$WORK/iwac_std_all.c"

# 容量だけが違うことの確認: 全断片のオブジェクトが
# 標準と一致すること (断片プロファイルの本分)
mkdir -p "$WORK/objs"
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 04-encode 05-input 06-preproc 07-main; do
    "$WORK/iwac-std" --kosaba --elf ../src/decls.c ../src/$f.c > "$WORK/objs/$f-std.eo"
    "$WORK/iwac-frag" --kosaba --elf ../src/decls.c ../src/$f.c > "$WORK/objs/$f-frag.eo"
    if ! cmp -s "$WORK/objs/$f-std.eo" "$WORK/objs/$f-frag.eo"; then
        echo "build-frag: $f のオブジェクトが標準と違います。止まります" >&2
        exit 1
    fi
done
"$WORK/iwac-std" --kosaba --elf ../kosaba/kosaba_rt.c > "$WORK/objs/rt-std.eo"
"$WORK/iwac-frag" --kosaba --elf ../kosaba/kosaba_rt.c > "$WORK/objs/rt-frag.eo"
if ! cmp -s "$WORK/objs/rt-std.eo" "$WORK/objs/rt-frag.eo"; then
    echo "build-frag: rt のオブジェクトが標準と違います。止まります" >&2
    exit 1
fi
echo "build-frag: 全断片のオブジェクトが標準と一致"

# KosabaOS 用の ELF を組む (標準版と同じ舞台)
"$CC" -march=rv64gc -mabi=lp64 -mcmodel=medany -ffreestanding \
    -nostdlib -no-pie -Wl,--build-id=none -O2 \
    -T kosaba.ld -o iwac-frag.elf "$WORK/iwac_all.c" kosaba_lib.c kosaba_crt.S
echo "build-frag: iwac-frag.elf を作りました"

# 段6 の判定: データセグメントが 1MB 未満か
memsz=$(readelf -l iwac-frag.elf | grep -A1 'LOAD.*0x0000000040200000' | tail -1 | awk '{print $2}')
if [ -n "$memsz" ]; then
    dec=$(printf '%d' "$memsz")
    echo "build-frag: データ $dec バイト"
    if [ "$dec" -ge 1048576 ]; then
        echo "build-frag: データが 1MB 以上あります。段6 の狙いに届いていません" >&2
        exit 1
    fi
    echo "build-frag: 1MB 未満に収まりました"
else
    echo "build-frag: データ量が読めませんでした (readelf の出力形式を確認)" >&2
    exit 1
fi
