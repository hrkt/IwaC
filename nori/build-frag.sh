#!/bin/sh
# build-frag.sh -- 断片プロファイルの nori をビルドする (段6)
#
# iwac の断片をリンクする用途に絞った、nori の
# 小容量プロファイル。kosaba/build-frag.sh (iwac 側)
# と対で、KosabaOS の 1MB 級データ領域でも
# Misoni のチェーン全体が回るようにする。
#
# 実測のピーク (2026-11-24、v58、iwac 自身のリンク):
#   最大のオブジェクト 281,256 バイト (03-gen.eo。
#   v58 でインライン化の計画が 03-gen の TU にも
#   効いて大きくなった)
#   名前 611 (登録順の控え 2,627) / 名前プール
#   7,007 バイト / オブジェクト1つのシンボル表は
#   最大 2,088 件 (02-parse.eo)
#   配列初期値の穴埋め (afix) は 0 件
#
# ストリーミング化 (doc/nori-streaming.md) で、
# コード置き場・文字列置き場・再配置表は消えた。
# 残る容量プロファイル (標準 → 断片):
#   名前表         4096 → 1280 (配列 18 本とも。
#     v56 で 640 → 704、v57 で 768、v58 で 896:
#     名前の数が 765 になり上限に近づいた。v67 で
#     実測 889 になり上限 896 まで残り 7 だったため
#     1,024 へ引き上げ。プリプロセッサ段0で
#     06-preproc の静的関数・変数が増え実測 1,053
#     になったため 1,152 へ引き上げ。Arm64 段2で
#     04b-arm64.c が加わり 1,152 を超えたため
#     1,280 へ引き上げ)
#   登録順         8192 → 4608 (標準は 2026-12-26 に
#     BDB の 52 断片用で 8192 へ。断片版は 13 断片時
#     4096 だったが、04b-arm64.c 追加で 14 断片に
#     なり 4,096 近辺に達したため 4,608 へ。v56 で 2688 →
#     2816、v57 で 3072、v58 で 3328、v59 以降
#     3,584。v67 で断片が 13 個になり実測 3,761
#     で上限 3,584 を超えたため、標準値 4,096 に
#     戻した。断片が 1 つ増えると約 285 増える)
#   シンボル表の鏡 8192 → 3584 (esym。実測 2,853
#     は 03-gen で、v58 でインライン化の名前と
#     関数が増えた。代数的恒等式の簡約・定数
#     伝播・帰納変数の除去がそろった時点で
#     03-gen のシンボルが 3,113 になり 3,072 を
#     超えたので 3,584 へ)
#   共有バッファ   384KB → 320KB (最大の入力
#     オブジェクト1つの全文が入れば足りる。
#     v57 で 224KB から 288KB へ引き上げ、
#     v66 で 304KB へ: 03-gen.eo が可変長
#     引数の生成で 298,064 バイトに育った。
#     代数的恒等式の簡約・定数伝播・帰納変数の
#     除去がそろった時点で 03-gen.eo が 313,008
#     バイトになり 304KB を超えたので 320KB へ)
#   名前プール     64KB → 16KB (Arm64 段2で
#     04b-arm64.c の関数・変数名が加わり 16,384 へ。
#     LP64 化で
#     emit_convert_r 等が増え実測 13,351 に
#     なり 13,312 を超えたため 14,336 へ。
#     プリプロセッサ段0で実測 12,360 になり
#     12,288 を超えたため 13,312 へ引き上げ。
#     それ以前は実測 8,874、
#     v58 で測定。以下は v55 時点の記録:
#     実測 7,236、
#     v55 で測定。v52 の 7,007 から、v53・v55 で
#     増えた OP 名・関数名・レジスタ名の分だけ
#     伸びた。名前の数も 611 → 632 で、名前表の
#     上限 640 まで残り 8 と近づいていた。v56 で
#     レジスタ割り付けの名前が 11 個増えて 643 に
#     なり、上限を 704 に引き上げた)
#   配列初期値    256KB → 128B (断片プロファイルの
#     仕事は iwac 自身のリンクで、初期値は現れない)
#   afix の控え   1024 → 32 (実測 0 件)
#   edata / eabs  256 → 96 / 32 (edata はオブジェクト
#     ごとに数える初期値つき変数で、実測のピークは
#     LP64 化で OP_LB が増え 03-gen が 81 になった
#     ため 80 から 96 へ。eabs は実測 0 件)
# 狙いは静的データ 1MB 未満。最後に測り、以上なら
# 失敗として止まる。
#
# 書き換えの約束は kosaba/build-frag.sh と同じ:
# 表とガード側の数字を一緒に替え、件数を数える。
#
# 使い方:
#   ./nori/build-frag.sh               → nori/nori-frag.elf (riscv64)
#   ARCH=arm64 ./nori/build-frag.sh    → nori/nori-frag.elf (arm64)
#   作る前に、断片プロファイルの nori (ホスト版) と
#   標準の nori で iwac のオブジェクト一式をリンクし、
#   出力が一致することを確かめる。
set -e
cd "$(dirname "$0")"

# 連結 (cat ../src/0*.c) の並びは C ロケール依存
# (en_US.UTF-8 では 02b-decl.c が 02-parse.c より
# 先に来て未定義エラーになる)。呼び出し元の環境に
# 頼らず、ここで固定する。
LC_ALL=C
export LC_ALL

ARCH=${ARCH:-riscv64}
case "$ARCH" in
    riscv64) IWAC_ARCH_FLAG="" ;;
    arm64)   IWAC_ARCH_FLAG="--arch arm64" ;;
    *) echo "build-frag (nori): 未対応の ARCH=$ARCH (riscv64 / arm64)" >&2; exit 1 ;;
esac
HOSTCC=${HOSTCC:-gcc}
echo "build-frag (nori): ARCH=$ARCH HOSTCC=$HOSTCC"

WORK=frag-build
rm -rf "$WORK"
mkdir -p "$WORK"
cp nori.c "$WORK/"

# 置換は sed で行う (perl の \Q...\E 相当を手で逃がす)。
# perl は使わない: 最小構成のマシン (machine1 の OL8)
# には perl が無く、段6 が「command not found」で
# 止まるため。sed は POSIX でどこにでもある。
apply() {
    file=$1; from=$2; to=$3; want=$4
    n=$(grep -c -F -- "$from" "$WORK/$file" || true)
    if [ "$n" != "$want" ]; then
        echo "build-frag (nori): $file の '$from' が $n 件 (期待 $want 件)。本体が変わったかもしれないので止まります" >&2
        exit 1
    fi
    esc_pat=$(printf '%s' "$from" | sed 's/[][\.*^$|]/\\&/g')
    esc_rep=$(printf '%s' "$to" | sed 's/[&\\|]/\\&/g')
    sed -i "s|$esc_pat|$esc_rep|g" "$WORK/$file"
    echo "build-frag (nori): $file: '$from' → '$to' ($n 件)"
}

# 名前表は 1,280 へ (04b-arm64.c の断片追加で 1,152 超え)。
# 登録順 (seq) は 14 断片で 4,096 近辺になるため 4,608 へ。
# 名前プールも 16KB へ引き上げる
apply nori.c '[4096]' '[1280]' 18
apply nori.c 'seq_sym[8192]' 'seq_sym[4608]' 1
apply nori.c 'MAX_SEQ = 8192' 'MAX_SEQ = 4608' 1
apply nori.c 'MAX_SYM = 4096' 'MAX_SYM = 1280' 1
# オブジェクト1つのシンボル表の鏡 (esym、v46 で穴の表と分離)
apply nori.c 'esym_tag[8192]' 'esym_tag[3584]' 1
apply nori.c 'esym_sym[8192]' 'esym_sym[3584]' 1
apply nori.c 'nsym_e > 8192' 'nsym_e > 3584' 2
# 共有バッファ (オブジェクト1つの全文) と読みのガード
apply nori.c 'share_buf[393216]' 'share_buf[327680]' 1
apply nori.c '393216 - in_len' '327680 - in_len' 1
apply nori.c 'in_len >= 393216' 'in_len >= 327680' 1
# 配列の初期値の置き場 (v40) と、その穴埋めの控え (afix)
apply nori.c 'ainit_buf[262144]' 'ainit_buf[128]' 1
apply nori.c 'MAX_AINIT = 262144' 'MAX_AINIT = 128' 1
apply nori.c 'afix_arr[1024]' 'afix_arr[32]' 1
apply nori.c 'afix_off[1024]' 'afix_off[32]' 1
apply nori.c 'afix_func[1024]' 'afix_func[32]' 1
apply nori.c 'nafix >= 1024' 'nafix >= 32' 1
# .data の受け口と絶対シンボルの控え (edata / eabs):
# iwac 自身のリンクではどちらも 0 件 (実測) なので小さく
apply nori.c 'eabs_idx[256]' 'eabs_idx[32]' 1
apply nori.c 'eabs_val[256]' 'eabs_val[32]' 1
apply nori.c 'neabs < 256' 'neabs < 32' 2
apply nori.c 'edata_off[256]' 'edata_off[96]' 1
apply nori.c 'edata_sym[256]' 'edata_sym[96]' 1
apply nori.c 'edata_val[256]' 'edata_val[96]' 1
apply nori.c 'edata_hit[256]' 'edata_hit[96]' 1
apply nori.c 'nedata >= 256' 'nedata >= 96' 1
# 名前プール (文字列置き場はストリーミング化で消えた)
apply nori.c 'name_pool[65536]' 'name_pool[16384]' 1
apply nori.c 'name_used >= 65536' 'name_used >= 16384' 1

# 標準の iwac (ホスト版) でオブジェクト一式を用意する
cat ../src/0*.c > "$WORK/iwac_all.c"
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -I ../src -o "$WORK/iwac-std" "$WORK/iwac_all.c"
mkdir -p "$WORK/objs"
OBJS=""
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    "$WORK/iwac-std" --kosaba $IWAC_ARCH_FLAG --elf ../src/$f.c > "$WORK/objs/$f.eo"
    OBJS="$OBJS objs/$f.eo"
done
"$WORK/iwac-std" --kosaba $IWAC_ARCH_FLAG --elf ../kosaba/kosaba_rt.c > "$WORK/objs/rt.eo"
OBJS="$OBJS objs/rt.eo"
"$WORK/iwac-std" --kosaba $IWAC_ARCH_FLAG --elf ../kosaba/kosaba_malloc.c > "$WORK/objs/malloc.eo"
OBJS="$OBJS objs/malloc.eo"

# 標準 nori と断片 nori (どちらもホスト版) でリンクして比べる
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/nori-std" nori.c ../libdashi/libdashi.c
"$HOSTCC" -std=c11 -Wall -Wextra -O2 -o "$WORK/nori-frag" "$WORK/nori.c" ../libdashi/libdashi.c
(cd "$WORK" && ./nori-std $OBJS > linked-std.elf)
(cd "$WORK" && ./nori-frag $OBJS > linked-frag.elf)
if ! cmp -s "$WORK/linked-std.elf" "$WORK/linked-frag.elf"; then
    echo "build-frag (nori): 標準と断片でリンク結果が違います。止まります" >&2
    exit 1
fi
echo "build-frag (nori): 標準と断片でリンク結果が一致"

# KosabaOS 用の ELF を組む (iwac + rt、標準の iwac で)
"$WORK/iwac-std" --kosaba $IWAC_ARCH_FLAG "$WORK/nori.c" ../libdashi/libdashi.c ../kosaba/kosaba_rt.c > nori-frag.elf
echo "build-frag (nori): nori-frag.elf を作りました"

# 判定: データセグメントが 1MB 未満か
memsz=$(readelf -l nori-frag.elf | grep -A1 'LOAD.*0x0000000040200000' | tail -1 | awk '{print $2}')
if [ -n "$memsz" ]; then
    dec=$(printf '%d' "$memsz")
    echo "build-frag (nori): データ $dec バイト"
    if [ "$dec" -ge 1048576 ]; then
        echo "build-frag (nori): データが 1MB 以上あります" >&2
        exit 1
    fi
    echo "build-frag (nori): 1MB 未満に収まりました"
else
    echo "build-frag (nori): データ量が読めませんでした" >&2
    exit 1
fi
