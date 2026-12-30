#!/bin/sh
# test.sh -- iwac の検証をまとめて行う。
# (ツールのインストールはしない。それは doc/environment.md の範囲)
#
# 検証の考え方 (設計書 doc/design.md の「検証の方針」):
#   ベアメタル実行の確認は QEMU のシリアル出力をファイルに落とし、
#   「プログラムの結果の1バイトがログの最後に出るか」で見る。
#   OpenSBI の起動表示が前に混ざるが、結果のバイトは最後に
#   追加されるので、最後の1バイトを見れば判定できる。
#
# 検証内容:
#   v0: iwac A と iwac 65 が同じ16バイトを出し、実行すると A が出る
#   v1: 式 65+1 → B、66-1 → A、50+10+5 → A が実行時に計算されて出る
#       空白ありの式が空白なしと同じバイナリになる
#       文法エラー (65+ など) では失敗し、出力が空になる
#   v2: 変数と代入 (x=65; x+1 → B、2変数の加算、再代入、長い変数名)、
#       未代入の変数や変数5個では失敗し、出力が空になる
#   v3: 文字列とポインタ (s="Hi"; *s → H、s=s+1 で次を読む、
#       *s+1 の計算、文字列2つ)、閉じていない文字列などは失敗
#   v4: while と putc で print loop 本体 (文字列を丸ごと出す)、
#       カウントするループ、条件が偽なら素通り、入れ子のループ
#   v5: 関数定義と呼び出し (引数1つ、入れ子の呼び出し)、
#       本物の uart_puts の形、比較 == / != のループ
#   v6: 本物の uart_putc 本体 (LSR のポーリング)、絶対アドレス
#       への書き込み、ビット演算 &、16進数、ポインタ経由の書き込み
#   v7: 優先順位を C に合わせる (乗除が先、== が & より先)、
#       かっこ、両側が式になる計算 (スタック評価)
#   v8: if / else / else if (while の中や関数の中でも)
#   v9: 配列 (宣言・要素の読み書き・先頭アドレス・関数へ渡す)
#   v10: ファイル入力 (iwac hello.c の形、改行・// コメント)
#   v11: 関係演算子 < > <= >= (優先順位は C の段)
#   v12: main の形 (入口は main、混ぜ書きは禁止)
#   v13: 単純な #define (単語単位の置き換え、文字列・コメントは対象外)
#   v14: KosabaOS ターゲット (--kosaba: ELF/0x40000000/syscall)
#   v15: iwac 本体の KosabaOS 版 (kosaba/ の crt+shim でビルド)
#   v16: 字句の完成 (ブロックコメント/文字リテラル/型の語彙)
#   v17: 複数ファイル入力 (順につないで1つのソースとして読む)
#   v18: 条件付きコンパイル (#ifdef/#ifndef/#else/#endif、定義済みマクロ)
#   v19: 演算子の完成 (<< >> | ^ %、単項 - !、&& || 短絡、前置/後置 ++ --)
#   v20: 制御構文の完成 (for、break、continue、値なし早期 return)
#   v21: 変数のメモリ化 (グローバル=静的領域、ローカル・引数=フレーム、宣言の文、単項 &)
#   v22: 関数の完成 (引数4つ、戻り値、再帰、main の引数と決め打ち argv)
#   v23: 配列の完成 (8バイト要素、2次元配列、ポインタの添字)
#   v24: グローバル宣言とプロトタイプ (初期化子は初期イメージ、宣言だけの関数、ELF のデータセグメント分離)
#   v25: 容量の調整と小さい構文の追随 (実測で決めた表の定数、static、引数8つ、三項、キャスト、複合代入、要素の増減、単一文本体)
#   v26: 配列のスコープとローカル配列 (同名を別関数で宣言、隠蔽、2次元、再帰、フレーム配置)
#   v27: セルフホスト (syscall3、kosaba_rt.c、分岐の緩和、大きな定数と *p の幅、前処理の文字リテラル、セルフコンパイル)
# 部分実行 (設計は doc/test-selection.md):
#   ./test.sh --list          節の一覧を出す
#   ./test.sh --only <語>...  見出しに一致する節だけ実行する
# 引数なしは従来どおり全部実行する
if [ "${1:-}" = "--list" ] || [ "${1:-}" = "--only" ]; then
    exec python3 "$(dirname "$0")/test-select.py" "$@"
fi
set -e
cd "$(dirname "$0")"

CC=${CC:-gcc}
QEMU=${QEMU:-qemu-system-riscv64}

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

echo "build: CC=$CC"
cat src/0*.c > "$TMP/iwac_all.c"
"$CC" -std=c11 -Wall -Wextra -O2 -I src -o "$TMP/iwac" "$TMP/iwac_all.c"
IWAC="$TMP/iwac"

# 約束の確認: iwac 本体 (src/ の断片) のプリプロセッサ行は
# 各断片先頭の #include "iwac.h" だけであること。
# #define は iwac.h の include guard 以外は使わない
# (doc/decls-include.md。include が育ったので、
# 自分のソースでも使う形に移した)
if grep -h '^[[:space:]]*#' src/0*.c | grep -qv '^#include "iwac\.h"$'; then
    echo "FAIL: iwac 本体 (src/) に #include \"iwac.h\" 以外のプリプロセッサ行がある" >&2
    exit 1
fi
if grep -h '^[[:space:]]*#' src/iwac.h | grep -qvE '^#(ifndef IWAC_H|define IWAC_H|endif /\* IWAC_H \*/)$'; then
    echo "FAIL: src/iwac.h に include guard 以外のプリプロセッサ行がある" >&2
    exit 1
fi
echo "ok: iwac 本体 (src/) のプリプロセッサ行は #include \"iwac.h\" と guard だけ"

# gcc でも断片ごとに通ること (extern と定義の食い違いを
# iwac の合併規則に隠れずに捕まえる。リンクは rt の実体が
# ホストに無いためコンパイルのみ。doc/decls-include.md)
for f in src/0*.c; do
    "$CC" -std=c11 -fno-common -c -o "$TMP/frag-check.o" "$f" 2>"$TMP/frag-check.log" \
        || { cat "$TMP/frag-check.log" >&2; echo "FAIL: gcc で断片 $f がコンパイルできない" >&2; exit 1; }
done
echo "ok: gcc で全断片が個別にコンパイルできる"

# バージョンの一致: iwac は VERSION、libc は
# libc/VERSION が正本で、表示とヘッダはその写し
ver=$(cat VERSION)
out=$("$IWAC" --version)
if [ "$out" != "iwac $ver" ]; then
    echo "FAIL: iwac --version ($out) が VERSION ($ver) と違う" >&2
    exit 1
fi
lver=$(cat libc/VERSION)
if ! grep -q "#define LIBC_VERSION \"$lver\"" libc/version.h; then
    echo "FAIL: libc/version.h が libc/VERSION ($lver) と違う" >&2
    exit 1
fi
echo "ok: バージョン iwac $ver / libc $lver"

fail() {
    echo "FAIL: $1" >&2
    exit 1
}

# QEMU で実行し、期待の出力が見えたらすぐ止める。
# プログラムは main から戻っても回り続けるため、
# timeout 任せだと毎回上限まで待ってしまう
# (check_run / check_tail 合わせて 250 回以上あり、
# 待ちだけで 10 分を超えていた)。
#   run_qemu バイナリ ログ 方式 期待 上限秒
# 方式 tail: ログの末尾が期待と一致したら止める
# 方式 grep: ログに期待の文字列が現れたら止める
# 一致した後、少し待って出力が増えていないことも
# 確かめる (後から余分な出力が来る場合を拾うため)
run_qemu() {
    rq_bin=$1; rq_log=$2; rq_mode=$3; rq_expect=$4; rq_limit=$5
    rm -f "$rq_log"
    "$QEMU" -machine virt -bios default -kernel "$rq_bin" \
        -m 128M -display none -monitor none -serial "file:$rq_log" \
        >/dev/null 2>&1 &
    rq_pid=$!
    rq_n=${#rq_expect}
    rq_waited=0
    rq_max=$((rq_limit * 20))
    while [ $rq_waited -lt $rq_max ]; do
        if [ -f "$rq_log" ]; then
            if [ "$rq_mode" = tail ]; then
                if [ "$(tail -c "$rq_n" "$rq_log" 2>/dev/null)" = "$rq_expect" ]; then
                    break
                fi
            else
                if grep -aqF "$rq_expect" "$rq_log" 2>/dev/null; then
                    break
                fi
            fi
        fi
        kill -0 $rq_pid 2>/dev/null || break
        sleep 0.05
        rq_waited=$((rq_waited + 1))
    done
    if [ $rq_waited -lt $rq_max ]; then
        rq_size1=$(wc -c < "$rq_log" 2>/dev/null || echo 0)
        sleep 0.1
        rq_size2=$(wc -c < "$rq_log" 2>/dev/null || echo 0)
        if [ "$rq_size1" != "$rq_size2" ]; then
            # まだ出力が増えている。少しだけ待ってから止める
            sleep 0.2
        fi
    fi
    kill $rq_pid 2>/dev/null
    wait $rq_pid 2>/dev/null || true
}


# --- バイナリを指定して QEMU で実行し、シリアルの最後の1バイトを
#     期待値と比べる ---
check_run() {
    bin=$1; expect=$2; label=$3
    run_qemu "$bin" "$TMP/serial.log" tail "$expect" 3
    last=$(tail -c 1 "$TMP/serial.log")
    if [ "$last" != "$expect" ]; then
        fail "$label: 最後の1バイトが '$last' (期待は '$expect')"
    fi
    echo "ok: $label → '$expect' が出た"
}

# --- v0 の確認 ---
"$IWAC" --bare A > "$TMP/a.bin"
"$IWAC" --bare 65 > "$TMP/a65.bin"
size=$(wc -c < "$TMP/a.bin")
[ "$size" -eq 16 ] || fail "a.bin は ${size} バイト (16のはず)"
cmp "$TMP/a.bin" "$TMP/a65.bin"
echo "ok: 'A' と '65' が同じ16バイトを出した"
check_run "$TMP/a.bin" A "v0: 'A'"

# --- v1: 式の確認 ---
"$IWAC" --bare '65+1' > "$TMP/expr.bin"
size=$(wc -c < "$TMP/expr.bin")
# v55 で即値形 (addi) になり1命令減って 20 バイト
[ "$size" -eq 20 ] || fail "65+1 のバイナリは ${size} バイト (20のはず)"
check_run "$TMP/expr.bin" B "v1: '65+1'"

"$IWAC" --bare '66-1' > "$TMP/expr2.bin"
check_run "$TMP/expr2.bin" A "v1: '66-1'"

"$IWAC" --bare '50+10+5' > "$TMP/expr3.bin"
check_run "$TMP/expr3.bin" A "v1: '50+10+5'"

# 空白を挟んでも同じバイナリになること
"$IWAC" --bare '65 + 1' > "$TMP/expr-sp.bin"
cmp "$TMP/expr.bin" "$TMP/expr-sp.bin"
echo "ok: 空白あり/なしで同じバイナリになった"

# --- v1: エラーの確認 ---
# 文法エラーのときは iwac が失敗し、標準出力 (バイナリ) が
# 空のままになること。「解析が全部済んでから生成する」設計の確認。
check_error() {
    prog=$1; label=$2
    if "$IWAC" --bare "$prog" > "$TMP/err.bin" 2>/dev/null; then
        fail "$label: エラーになるはずが成功してしまった"
    fi
    [ ! -s "$TMP/err.bin" ] || fail "$label: エラーなのにバイナリが出力された"
    echo "ok: $label はエラーになり、出力は空だった"
}
check_error '65+' "'65+'"
# '65*2' は v7 で掛け算として意味を持つようになった (下の v7 で確認)
# '2048' は v25 で大きな数として意味を持つようになった (下の v25 で確認)
check_error '' "空文字列"

# --- v2: 変数と代入、文の並び ---
"$IWAC" --bare 'x=65; x+1' > "$TMP/v2a.bin"
check_run "$TMP/v2a.bin" B "v2: 'x=65; x+1'"

"$IWAC" --bare 'x=60; y=5; x+y' > "$TMP/v2b.bin"
check_run "$TMP/v2b.bin" A "v2: 'x=60; y=5; x+y'"

"$IWAC" --bare 'x=65; x=x+1; x' > "$TMP/v2c.bin"
check_run "$TMP/v2c.bin" B "v2: 'x=65; x=x+1; x' (再代入)"

"$IWAC" --bare 'abc=66; abc' > "$TMP/v2d.bin"
check_run "$TMP/v2d.bin" B "v2: 'abc=66; abc' (長い変数名)"

check_error 'y+1' "'y+1' (代入されていない変数)"
check_error 'x=x+1; x' "'x=x+1; x' (初回代入での自己参照)"
"$IWAC" --bare 'a=1; b=2; c=3; d=4; e=5; putc(64 + a + b + c + d + e);' > "$TMP/v21vars.bin"
check_run "$TMP/v21vars.bin" O "v21: 変数5個が使える (レジスタ時代の上限4は廃止)"

# --- v3: ポインタと文字列 ---
"$IWAC" --bare 's="Hi"; *s' > "$TMP/v3a.bin"
check_run "$TMP/v3a.bin" H "v3: 's=\"Hi\"; *s'"

"$IWAC" --bare 's="Hi"; s=s+1; *s' > "$TMP/v3b.bin"
check_run "$TMP/v3b.bin" i "v3: 's=\"Hi\"; s=s+1; *s' (ポインタを進める)"

"$IWAC" --bare 's="AB"; *s+1' > "$TMP/v3c.bin"
check_run "$TMP/v3c.bin" B "v3: 's=\"AB\"; *s+1' (読んだ文字で計算)"

"$IWAC" --bare 's="A"; t="B"; *t' > "$TMP/v3d.bin"
check_run "$TMP/v3d.bin" B "v3: 's=\"A\"; t=\"B\"; *t' (文字列2つ)"

check_error 's="Hi; *s' "文字列が閉じていない"
# v6 で '*5' は「アドレス5を読む」として意味を持つようになった
# (絶対アドレス読み)。エラーではなくなったのでここには無い

# --- v4: while と putc (print loop の本体) ---
# 複数バイトの出力は「シリアルの末尾が期待の文字列と一致するか」で見る
check_tail() {
    bin=$1; expect=$2; label=$3
    run_qemu "$bin" "$TMP/serial.log" tail "$expect" 3
    n=${#expect}
    last=$(tail -c "$n" "$TMP/serial.log")
    if [ "$last" != "$expect" ]; then
        fail "$label: 末尾が '$last' (期待は '$expect')"
    fi
    echo "ok: $label → '$expect' が出た"
}

"$IWAC" --bare 'putc(72); putc(105);' > "$TMP/v4a.bin"
check_tail "$TMP/v4a.bin" 'Hi' "v4: 'putc(72); putc(105);'"

"$IWAC" --bare 'i=3; while (i) { putc(65); i=i-1; }' > "$TMP/v4b.bin"
check_tail "$TMP/v4b.bin" 'AAA' "v4: カウントする while"

"$IWAC" --bare 'x=0; while (x) { putc(88); } 65' > "$TMP/v4c.bin"
check_run "$TMP/v4c.bin" A "v4: 条件が最初から偽なら本体は動かない"

# 目標の print loop 本体: 文字列を終わり (0) まで1文字ずつ出す
"$IWAC" --bare 's="hello"; while (*s) { putc(*s); s = s + 1; }' > "$TMP/v4d.bin"
check_tail "$TMP/v4d.bin" 'hello' "v4: print loop 'while (*s) { putc(*s); s = s + 1; }'"

"$IWAC" --bare 'i=2; while (i) { j=2; while (j) { putc(66); j=j-1; } i=i-1; }' > "$TMP/v4e.bin"
check_tail "$TMP/v4e.bin" 'BBBB' "v4: while の入れ子"

check_error 'putc(65)' "'putc(65)' (; が無い)"
check_error 'while (1) { putc(65);' "閉じていない while"

# --- v5: 関数と比較 ---
"$IWAC" --bare 'void out(char c) { putc(c); } out(65); out(66);' > "$TMP/v5a.bin"
check_tail "$TMP/v5a.bin" 'AB' "v5: 関数の定義と呼び出し"

"$IWAC" --bare 'void out2(char c) { putc(c); putc(c); } void wrap(char c) { out2(c); } wrap(88);' > "$TMP/v5b.bin"
check_tail "$TMP/v5b.bin" 'XX' "v5: 関数が関数を呼ぶ (ra の退避)"

# 目標の形そのもの: 本物の uart_puts (型・引数・!= 0 付き)
"$IWAC" --bare 'void uart_puts(char *s) { while (*s != 0) { putc(*s); s = s + 1; } } msg = "hello"; uart_puts(msg);' > "$TMP/v5c.bin"
check_tail "$TMP/v5c.bin" 'hello' "v5: uart_puts の形で hello"

"$IWAC" --bare 'x=3; while (x != 0) { putc(65); x = x - 1; }' > "$TMP/v5d.bin"
check_tail "$TMP/v5d.bin" 'AAA' "v5: 比較 != のループ"

"$IWAC" --bare 'y=0; while (y == 0) { putc(66); y = 1; }' > "$TMP/v5e.bin"
check_tail "$TMP/v5e.bin" 'B' "v5: 比較 == のループ"

check_error 'foo(65);' "定義されていない関数の呼び出し"
check_error 'void f() { } f(65);' "引数の数が合わない呼び出し"

# --- v6: デバイスに触る部品 (絶対アドレス・& ・メモリ書き込み) ---
"$IWAC" --bare 'void uart_putc(char c) { while ((*0x10000005 & 32) == 0) { } *0x10000000 = c; } void uart_puts(char *s) { while (*s != 0) { uart_putc(*s); s = s + 1; } } msg = "hello"; uart_puts(msg);' > "$TMP/v6a.bin"
check_tail "$TMP/v6a.bin" 'hello' "v6: 本物の uart_putc 本体 (ポーリング付き)"

"$IWAC" --bare '*0x10000000 = 65; *0x10000000 = 66;' > "$TMP/v6b.bin"
check_tail "$TMP/v6b.bin" 'AB' "v6: 絶対アドレスへの書き込み文"

"$IWAC" --bare 'x = 6 & 3; putc(64 + x);' > "$TMP/v6c.bin"
check_tail "$TMP/v6c.bin" 'B' "v6: ビット演算 & (6 & 3 = 2)"

"$IWAC" --bare 'putc(0x41);' > "$TMP/v6d.bin"
check_tail "$TMP/v6d.bin" 'A' "v6: 16進数リテラル"

"$IWAC" --bare 'p = 0x10000000; *p = 88;' > "$TMP/v6e.bin"
check_tail "$TMP/v6e.bin" 'X' "v6: ポインタ変数経由の書き込み"

"$IWAC" --bare 'x = 5 && 3; putc(64 + x);' > "$TMP/v19and.bin"
check_run "$TMP/v19and.bin" A "v19: && が使える (v6 当時は未対応だった)"
check_error '*0x = 65;' "0x の後ろに数字が無い"

# --- v7: 優先順位を C に合わせる (かっこ・乗除・スタック評価) ---
"$IWAC" --bare '60+2*3' > "$TMP/v7a.bin"
check_tail "$TMP/v7a.bin" 'B' "v7: 掛け算が先 (60+2*3 = 66)"

"$IWAC" --bare '2*(30+3)' > "$TMP/v7b.bin"
check_tail "$TMP/v7b.bin" 'B' "v7: かっこで順序を変える"

"$IWAC" --bare '(50 + 10) * (1 + 1)' > "$TMP/v7c.bin"
check_tail "$TMP/v7c.bin" 'x' "v7: 両側が式の計算 (スタック評価)"

"$IWAC" --bare '100/4+40' > "$TMP/v7d.bin"
check_tail "$TMP/v7d.bin" 'A' "v7: 割り算 (100/4+40 = 65)"

"$IWAC" --bare 'x = 1 & 2 == 2; putc(64 + x);' > "$TMP/v7e.bin"
check_tail "$TMP/v7e.bin" 'A' "v7: C の順では == が & より先 (1 & (2==2) = 1)"

check_error '(65' "かっこが閉じていない"

# --- v8: if / else ---
"$IWAC" --bare 'x = 5; if (x == 5) { putc(65); }' > "$TMP/v8a.bin"
check_tail "$TMP/v8a.bin" 'A' "v8: if が成り立つ"

"$IWAC" --bare 'x = 4; if (x == 5) { putc(65); } else { putc(66); }' > "$TMP/v8b.bin"
check_tail "$TMP/v8b.bin" 'B' "v8: if/else の else 側"

"$IWAC" --bare 'x = 2; if (x == 1) { putc(65); } else if (x == 2) { putc(66); } else { putc(67); }' > "$TMP/v8c.bin"
check_tail "$TMP/v8c.bin" 'B' "v8: else if の連なり"

"$IWAC" --bare 'i = 3; while (i) { if (i == 2) { putc(66); } else { putc(65); } i = i - 1; }' > "$TMP/v8d.bin"
check_tail "$TMP/v8d.bin" 'ABA' "v8: while の中の if/else"

"$IWAC" --bare 'void f(char c) { if (c == 65) { putc(97); } else { putc(98); } } f(65); f(66);' > "$TMP/v8e.bin"
check_tail "$TMP/v8e.bin" 'ab' "v8: 関数の中の if"

# 'if (1) putc(65);' は v25 で単一文の本体として意味を持つようになった (下の v25 で確認)
check_error 'if (1) { putc(65);' "if の本体が閉じていない"

# --- v9: 配列 ---
"$IWAC" --bare 'char b[4]; b[0] = 65; b[1] = 66; putc(b[0]); putc(b[1]);' > "$TMP/v9a.bin"
check_tail "$TMP/v9a.bin" 'AB' "v9: 配列の要素の読み書き"

"$IWAC" --bare 'char b[4]; i = 1; b[i] = 67; b[i + 1] = 68; putc(b[1]); putc(b[2]);' > "$TMP/v9b.bin"
check_tail "$TMP/v9b.bin" 'CD' "v9: 計算した添字"

"$IWAC" --bare 'char b[4]; b[0] = 40 + 25; putc(b[0]);' > "$TMP/v9c.bin"
check_tail "$TMP/v9c.bin" 'A' "v9: 書く値が式の書き込み"

"$IWAC" --bare 'char b[4]; p = b; *p = 69; putc(b[0]);' > "$TMP/v9d.bin"
check_tail "$TMP/v9d.bin" 'E' "v9: 配列の先頭アドレスをポインタへ"

"$IWAC" --bare 'void uart_puts(char *s) { while (*s != 0) { putc(*s); s = s + 1; } } char buf[8]; buf[0] = 72; buf[1] = 105; buf[2] = 0; uart_puts(buf);' > "$TMP/v9e.bin"
check_tail "$TMP/v9e.bin" 'Hi' "v9: 配列を関数へ渡す"

check_error 'char b[0];' "配列の大きさ 0"
check_error 'char b[2]; char b[3];' "配列の二重宣言"
check_error 'c[0] = 65;' "宣言していない配列への書き込み"

# --- v10: ファイル入力 (改行・コメント入りのソース) ---
cat > "$TMP/prog.c" <<'EOF'
// コメントと改行のあるプログラム
void uart_puts(char *s) {
    while (*s != 0) {
        putc(*s);
        s = s + 1;  // 次の文字へ
    }
}
uart_puts("file");
EOF
"$IWAC" --bare "$TMP/prog.c" > "$TMP/v10.bin"
check_tail "$TMP/v10.bin" 'file' "v10: ファイル入力 (改行・コメント)"

# リポジトリ同梱の examples/hello.c が Hello, World! を出す
# (末尾の改行はシェルの変数代入で消えてしまうので、
#  check_tail ではなくログ全体から探して確かめる)
"$IWAC" --bare examples/hello.c > "$TMP/hello.bin"
run_qemu "$TMP/hello.bin" "$TMP/serial.log" grep 'Hello, World!' 3
if grep -q 'Hello, World!' "$TMP/serial.log"; then
    echo "ok: v10: examples/hello.c → 'Hello, World!' が出た"
else
    fail "v10: examples/hello.c: ログに Hello, World! が無い"
fi

check_error_file() {
    if "$IWAC" --bare "$1" > "$TMP/err.bin" 2> "$TMP/err.txt"; then
        echo "FAIL: $2 (成功してしまった)"; exit 1
    fi
    if [ -s "$TMP/err.bin" ]; then
        echo "FAIL: $2 (エラーなのに出力がある)"; exit 1
    fi
    echo "ok: $2 はエラーになり、出力は空だった"
}
check_error_file "$TMP/no-such-file.c" "存在しない .c ファイル"

# --- v12: main の形 ---
"$IWAC" --bare 'int main() { putc(65); putc(66); }' > "$TMP/v12a.bin"
check_tail "$TMP/v12a.bin" 'AB' "v12: main のみ"

"$IWAC" --bare 'void uart_puts(char *s) { while (*s != 0) { putc(*s); s = s + 1; } } int main() { uart_puts("main!"); }' > "$TMP/v12b.bin"
check_tail "$TMP/v12b.bin" 'main!' "v12: main から関数を呼ぶ"

check_error 'int main() { putc(65); } putc(66);' "main と外の文の混ぜ書き"
# main の引数は v22 から許可 (v12 時点ではエラーだった)

# --- v11: 関係演算子 ---
"$IWAC" --bare 'i = 0; while (i < 3) { putc(65); i = i + 1; }' > "$TMP/v11a.bin"
check_tail "$TMP/v11a.bin" 'AAA' "v11: while (i < 3) のループ"

"$IWAC" --bare 'if (5 > 3) { putc(65); } if (5 <= 5) { putc(66); } if (4 >= 5) { putc(88); } else { putc(67); }' > "$TMP/v11b.bin"
check_tail "$TMP/v11b.bin" 'ABC' "v11: > <= >="

"$IWAC" --bare 'putc(48 + (1 < 2 == 1));' > "$TMP/v11c.bin"
check_run "$TMP/v11c.bin" 1 "v11: 優先順位 (1 < 2 == 1 は (1<2)==1)"

# --- v13: 単純な #define ---
cat > "$TMP/def.c" <<'EOF'
#define UART_LSR 0x10000005
#define THRE 32
void uart_putc(char c) { while ((*UART_LSR & THRE) == 0) { } *0x10000000 = c; }
uart_putc(66);
EOF
"$IWAC" --bare "$TMP/def.c" > "$TMP/v13a.bin"
check_run "$TMP/v13a.bin" B "v13: #define で定数に名前"

"$IWAC" --bare '#define ABC 90
putc(ABC + 1);' > "$TMP/v13b.bin"
check_run "$TMP/v13b.bin" '[' "v13: 式の中での展開"

check_error '#define A 65
#define A 66
putc(A);' "#define の再定義"
check_error '#pragma once
putc(65);' "知らない指令"

# --- v14: KosabaOS ターゲット (--kosaba) ---
# ELF の構造を readelf で確かめる (OS 上での実行確認は
# KosabaOS 側との統合検証として別途実施。doc/progress.md)
"$IWAC" --kosaba examples/hello-kosaba.c > "$TMP/k.elf"
readelf -h "$TMP/k.elf" > "$TMP/k.hdr"
grep -q 'Class:.*ELF64' "$TMP/k.hdr" || fail "v14: ELF64 でない"
grep -q 'Type:.*EXEC' "$TMP/k.hdr" || fail "v14: ET_EXEC でない"
grep -q 'Machine:.*RISC-V' "$TMP/k.hdr" || fail "v14: RISC-V でない"
grep -q 'Entry point address:.*0x40000000' "$TMP/k.hdr" || fail "v14: 入口が 0x40000000 でない"
readelf -l "$TMP/k.elf" | grep 'LOAD' | grep -q '0x0000000040000000' || fail "v14: PT_LOAD の vaddr が違う"
echo "ok: v14: --kosaba の ELF (ELF64/EXEC/RISC-V/入口 0x40000000)"

# --- v15: iwac 本体の KosabaOS 版ビルド ---
# RISC-V 用 gcc が見つかるときだけ、kosaba 版 iwac.elf が
# 作れることを確かめる (OS 上での実行確認は統合検証として
# 別途実施。doc/progress.md)。見つからなければ飛ばす
RISCV_CC=""
if [ -n "${RISCV_CC_ENV:-}" ]; then
    RISCV_CC="$RISCV_CC_ENV"
elif [ -x ../../kosaba-os/tools/riscv-gcc/bin/riscv-none-elf-gcc ]; then
    RISCV_CC=$(cd ../../kosaba-os/tools/riscv-gcc/bin && pwd)/riscv-none-elf-gcc
elif command -v riscv64-linux-gnu-gcc >/dev/null 2>&1; then
    RISCV_CC=riscv64-linux-gnu-gcc
fi
if [ -n "$RISCV_CC" ]; then
    (cd kosaba && CC="$RISCV_CC" ./build-kosaba.sh >/dev/null 2>&1) || fail "v15: kosaba 版のビルドに失敗"
    readelf -h kosaba/iwac.elf | grep -q 'Entry point address:.*0x40000000' || fail "v15: iwac.elf の入口が違う"
    echo "ok: v15: kosaba 版 iwac.elf がビルドできた (入口 0x40000000)"
else
    echo "skip: v15 (RISC-V 用 gcc が無いため)"
fi

# --- v16: 字句の完成 ---
"$IWAC" --bare '/* 注 */ putc(65); /* 複数
行 */' > "$TMP/v16a.bin"
check_run "$TMP/v16a.bin" A "v16: ブロックコメント"
"$IWAC" --bare "putc('B');" > "$TMP/v16b.bin"
check_run "$TMP/v16b.bin" B "v16: 文字リテラル"
"$IWAC" --bare "putc('\n' - 10 + 67);" > "$TMP/v16c.bin"
check_run "$TMP/v16c.bin" C "v16: エスケープ文字リテラル"
"$IWAC" --bare 'long f(int a) { putc(68); } f(1);' > "$TMP/v16d.bin"
check_run "$TMP/v16d.bin" D "v16: long の型"
"$IWAC" --bare 'unsigned char buf[2]; buf[0] = 69; putc(buf[0]);' > "$TMP/v16e.bin"
check_run "$TMP/v16e.bin" E "v16: unsigned char の配列"
# --- v17: 複数ファイル入力 ---
printf 'void kputs(char *s) { while (*s != 0) { putc(*s); s = s + 1; } }\n' > "$TMP/lib.c"
printf 'int main() { kputs("Hi"); }' > "$TMP/main.c"
"$IWAC" --bare "$TMP/lib.c" "$TMP/main.c" > "$TMP/v17.bin"
check_run "$TMP/v17.bin" i "v17: 複数ファイル (lib + main)"
if "$IWAC" --bare "$TMP/lib.c" "$TMP/nosuch.c" > "$TMP/err.bin" 2>/dev/null; then
    fail "v17: 開けないファイルでエラーになるはずが成功した"
fi
[ ! -s "$TMP/err.bin" ] || fail "v17: エラーなのにバイナリが出た"
echo "ok: v17: 開けないファイルはエラーになり、出力は空だった"

# --- v18: 条件付きコンパイル ---
"$IWAC" --bare '#define FOO
#ifdef FOO
putc(72);
#else
putc(66);
#endif' > "$TMP/v18a.bin"
check_run "$TMP/v18a.bin" H "v18: #ifdef 定義あり"
"$IWAC" --bare '#ifdef FOO
putc(72);
#else
putc(66);
#endif' > "$TMP/v18b.bin"
check_run "$TMP/v18b.bin" B "v18: #ifdef 未定義は else"
"$IWAC" --bare '#ifndef FOO
putc(72);
#endif' > "$TMP/v18c.bin"
check_run "$TMP/v18c.bin" H "v18: #ifndef"
"$IWAC" --bare '#ifdef NOPE
#define X 66
#else
#define X 65
#endif
putc(X);' > "$TMP/v18d.bin"
check_run "$TMP/v18d.bin" A "v18: 無効範囲の #define は効かない"
"$IWAC" --bare '#ifdef __KOSABA__
putc(75);
#else
putc(66);
#endif' > "$TMP/v18e.bin"
check_run "$TMP/v18e.bin" B "v18: ベアでは __KOSABA__ 未定義"
printf '#ifdef __KOSABA__\nputc(75);\n#else\nputc(66);\n#endif\n' > "$TMP/v18.c"
"$IWAC" --kosaba "$TMP/v18.c" > "$TMP/v18k.elf"
"$IWAC" --kosaba 'putc(75);' > "$TMP/v18k2.elf"
cmp -s "$TMP/v18k.elf" "$TMP/v18k2.elf" || fail "v18: --kosaba では __KOSABA__ の枝になるはず"
echo "ok: v18: --kosaba では __KOSABA__ の枝になった"
check_error '#else
putc(65);' "#else だけ"
check_error '#ifdef FOO
putc(65);' "#endif が無い"

check_error "putc('');" "空の文字リテラル"
check_error '/* 終わらない' "閉じないブロックコメント"
check_error "putc('AB');" "2文字の文字リテラル"

# --- v19: 演算子の完成 ---
"$IWAC" --bare 'putc(64 + (1 << 2));' > "$TMP/v19a.bin"
check_run "$TMP/v19a.bin" D "v19: 左シフト << (64 + (1<<2) = 68)"
"$IWAC" --bare 'putc((256 >> 2) + 1);' > "$TMP/v19b.bin"
check_run "$TMP/v19b.bin" A "v19: 右シフト >>"
"$IWAC" --bare 'x = 0 - 8; putc(72 + (x >> 2));' > "$TMP/v19c.bin"
check_run "$TMP/v19c.bin" F "v19: >> は算術シフト (負でも符号が保たれる)"
"$IWAC" --bare 'putc(64 | 1);' > "$TMP/v19d.bin"
check_run "$TMP/v19d.bin" A "v19: ビット OR |"
"$IWAC" --bare 'putc(127 ^ 62);' > "$TMP/v19e.bin"
check_run "$TMP/v19e.bin" A "v19: ビット XOR ^"
"$IWAC" --bare 'putc(48 + (100 % 7) + 15);' > "$TMP/v19f.bin"
check_run "$TMP/v19f.bin" A "v19: 剰余 %"
"$IWAC" --bare 'putc(65 + !0);' > "$TMP/v19g.bin"
check_run "$TMP/v19g.bin" B "v19: 論理 NOT (!0 = 1)"
"$IWAC" --bare 'putc(65 + !5);' > "$TMP/v19h.bin"
check_run "$TMP/v19h.bin" A "v19: 論理 NOT (!5 = 0)"
"$IWAC" --bare 'x = 5; putc(70 + -x);' > "$TMP/v19i.bin"
check_run "$TMP/v19i.bin" A "v19: 単項マイナス"
"$IWAC" --bare 'x = 0 - 1; putc(66 + x);' > "$TMP/v19j.bin"
check_run "$TMP/v19j.bin" A "v19: 負の数の代入"
"$IWAC" --bare 'i = 0; while (i < 3) { putc(65 + i); i++; }' > "$TMP/v19k.bin"
check_tail "$TMP/v19k.bin" ABC "v19: 後置 ++ 文"
"$IWAC" --bare 'i = 0; while (i < 3) { putc(65 + i); ++i; }' > "$TMP/v19l.bin"
check_tail "$TMP/v19l.bin" ABC "v19: 前置 ++ 文"
"$IWAC" --bare 'i = 5; putc(60 + i++); putc(60 + i);' > "$TMP/v19m.bin"
check_tail "$TMP/v19m.bin" AB "v19: 式の中の後置 ++ (値は増える前)"
"$IWAC" --bare 'i = 5; putc(60 + ++i);' > "$TMP/v19n.bin"
check_run "$TMP/v19n.bin" B "v19: 式の中の前置 ++ (値は増えた後)"
"$IWAC" --bare 's = "AB"; putc(*s++); putc(*s);' > "$TMP/v19o.bin"
check_tail "$TMP/v19o.bin" AB "v19: *s++ は *(s++)"
"$IWAC" --bare 'i = 0; j = 0; x = (i == 0) || (j++ == 0); putc(64 + j); putc(64 + x);' > "$TMP/v19p.bin"
check_tail "$TMP/v19p.bin" '@A' "v19: || の短絡 (右を評価しない)"
"$IWAC" --bare 'i = 0; j = 0; x = (i != 0) && (j++ == 0); putc(64 + j); putc(64 + x);' > "$TMP/v19q.bin"
check_tail "$TMP/v19q.bin" '@@' "v19: && の短絡 (右を評価しない)"
"$IWAC" --bare 'putc(48 + (1 << 2 + 1));' > "$TMP/v19r.bin"
check_run "$TMP/v19r.bin" 8 "v19: 優先順位 (加減がシフトより固い)"
"$IWAC" --bare 'x = 6; putc(64 + (x > 3 && x < 10));' > "$TMP/v19s.bin"
check_run "$TMP/v19s.bin" A "v19: 関係演算子と &&"
check_error 'x = 1; putc(64 + (5++));' "数への後置 ++"
check_error '++5;' "数への前置 ++"

# --- v20: 制御構文の完成 ---
"$IWAC" --bare 'for (i = 0; i < 3; i++) { putc(65 + i); }' > "$TMP/v20a.bin"
check_tail "$TMP/v20a.bin" ABC "v20: for の基本"
"$IWAC" --bare 'for (i = 0; i < 5; i++) { if (i == 2) { continue; } putc(65 + i); }' > "$TMP/v20b.bin"
check_tail "$TMP/v20b.bin" ABDE "v20: for の continue (更新は飛ばさない)"
"$IWAC" --bare 'for (i = 0; i < 9; i++) { if (i == 2) { break; } putc(65 + i); }' > "$TMP/v20c.bin"
check_tail "$TMP/v20c.bin" AB "v20: for の break"
"$IWAC" --bare 'i = 0; while (1) { if (i == 3) { break; } putc(65 + i); i++; }' > "$TMP/v20d.bin"
check_tail "$TMP/v20d.bin" ABC "v20: while の break"
"$IWAC" --bare 'i = 0; while (i < 5) { i++; if (i == 2) { continue; } putc(64 + i); }' > "$TMP/v20e.bin"
check_tail "$TMP/v20e.bin" ACDE "v20: while の continue"
"$IWAC" --bare 'for (i = 0; i < 3; i++) { for (j = 0; j < 3; j++) { if (j == 1) { break; } putc(65 + i); } }' > "$TMP/v20f.bin"
check_tail "$TMP/v20f.bin" ABC "v20: 入れ子の break は内側だけ"
"$IWAC" --bare 'void f(int n) { while (n > 0) { if (n == 2) { return; } putc(64 + n); n = n - 1; } putc(88); } int main() { f(4); putc(46); }' > "$TMP/v20g.bin"
check_tail "$TMP/v20g.bin" 'DC.' "v20: 早期 return (X は出ない)"
"$IWAC" --bare 'int main() { putc(65); return; putc(66); }' > "$TMP/v20h.bin"
check_run "$TMP/v20h.bin" A "v20: main の中の return"
"$IWAC" --bare 'i = 10; for (;;) { putc(64 + i); break; }' > "$TMP/v20i.bin"
check_run "$TMP/v20i.bin" J "v20: for (;;) と break"
"$IWAC" --bare 'for (i = 0; i < 3; i = i + 2) { putc(65 + i); }' > "$TMP/v20j.bin"
check_tail "$TMP/v20j.bin" AC "v20: 更新が代入の for"
check_error 'break;' "ループの外の break"
check_error 'return;' "関数の外の return"

# --- v21: 変数のメモリ化 ---
"$IWAC" --bare 'for (int i = 0; i < 3; i++) { putc(65 + i); }' > "$TMP/v21a.bin"
check_tail "$TMP/v21a.bin" ABC "v21: for の宣言つき初期化 (v20 ではエラーだった)"
"$IWAC" --bare 'a = 1; b = 2; c = 3; d = 4; e = 5; f = 6; putc(64 + a + b + c + d + e + f);' > "$TMP/v21b.bin"
check_run "$TMP/v21b.bin" U "v21: 変数6個 (レジスタ時代の上限4を超える)"
"$IWAC" --bare 'void f(int n) { x = n + 1; putc(64 + x); } void g(int n) { x = n + 2; putc(64 + x); } int main() { f(1); g(1); }' > "$TMP/v21c.bin"
check_tail "$TMP/v21c.bin" BC "v21: 別の関数の同名ローカルは別物"
"$IWAC" --bare 'g = 5; void f(int n) { g = n; } f(9); putc(64 + g);' > "$TMP/v21d.bin"
check_run "$TMP/v21d.bin" I "v21: 関数からグローバルへ代入"
"$IWAC" --bare 'g = 5; void f(int n) { int g; g = 1; putc(64 + g); } f(0); putc(64 + g);' > "$TMP/v21e.bin"
check_tail "$TMP/v21e.bin" AE "v21: ローカルが同名グローバルを隠す"
"$IWAC" --bare 'g = 5; void f(int g) { putc(64 + g); } f(2); putc(64 + g);' > "$TMP/v21f.bin"
check_tail "$TMP/v21f.bin" BE "v21: 引数が同名グローバルを隠す"
"$IWAC" --bare 'int counter; void bump(int n) { counter = counter + n; } bump(2); bump(3); putc(64 + counter);' > "$TMP/v21g.bin"
check_run "$TMP/v21g.bin" E "v21: 宣言だけのグローバル (0 から始まる)"
"$IWAC" --bare 'void f(int n) { int i; int s; s = 0; for (i = 0; i < n; i++) { s = s + i; } putc(64 + s); } int main() { f(4); }' > "$TMP/v21h.bin"
check_run "$TMP/v21h.bin" F "v21: ローカル宣言とフレーム"
"$IWAC" --bare 'void out(int c) { int b; b = c; putc(*&b); } int main() { out(65); }' > "$TMP/v21i.bin"
check_run "$TMP/v21i.bin" A "v21: 単項 & (ローカルの住所)"
check_error 'putc(&5);' "数への &"

# --- v22: 関数の完成 ---
"$IWAC" --bare 'int fib(int n) { if (n < 2) { return n; } return fib(n - 1) + fib(n - 2); } putc(48 + fib(10) / 10); putc(48 + fib(10) % 10);' > "$TMP/v22a.bin"
check_tail "$TMP/v22a.bin" 55 "v22: 再帰 (fib 10、両辺が呼び出し)"
"$IWAC" --bare 'int add4(int a, int b, int c, int d) { return a + b + c + d; } putc(64 + add4(1, 2, 3, 4));' > "$TMP/v22b.bin"
check_run "$TMP/v22b.bin" J "v22: 引数4つ (a0〜a3)"
"$IWAC" --bare 'int add4(int a, int b, int c, int d) { return a + b + c + d; } putc(64 + add4(1 + 1, 2 * 2, 9 - 3, 8 / 4));' > "$TMP/v22c.bin"
check_run "$TMP/v22c.bin" N "v22: 引数が式"
"$IWAC" --bare 'int inc(int x) { return x + 1; } putc(64 + inc(inc(inc(0))));' > "$TMP/v22d.bin"
check_run "$TMP/v22d.bin" C "v22: 入れ子の呼び出し (引数の中の呼び出し)"
"$IWAC" --bare 'int f(int x) { return x - 3; } i = 0; while (f(i) < 0) { i = i + 1; } putc(48 + i);' > "$TMP/v22e.bin"
check_run "$TMP/v22e.bin" 3 "v22: 条件の中の呼び出し"
"$IWAC" --bare 'int g; int bump(int d) { g = g + d; return g; } int add2(int a, int b) { return a * 10 + b; } g = 0; putc(48 + add2(bump(1), bump(2)));' > "$TMP/v22f.bin"
check_run "$TMP/v22f.bin" P "v22: 引数は右から評価 (副作用の順序で確認)"
"$IWAC" --bare 'int sq(int x) { return x * x; } y = sq(9); putc(y);' > "$TMP/v22g.bin"
check_run "$TMP/v22g.bin" Q "v22: 戻り値を代入に使う"
"$IWAC" --bare 'int f() { return 66; } int main() { putc(f()); return 0; }' > "$TMP/v22h.bin"
check_run "$TMP/v22h.bin" B "v22: 戻り値つき return (v20 ではエラーだった)"
# 引数5つの定義は v25 で上限が8つになり意味を持つようになった (上の v25 で8つを確認)
check_error 'int f(int a) { return a; } putc(f(1, 2));' "引数が多すぎる呼び出し"

# --- v22/v29: KosabaOS 向けの main 引数 (argv) ---
# v22 では決め打ち argv の置き場所 (48 バイト) が静的
# 領域に確保されることを確かめていた。v29 から argv は
# OS が入口レジスタ (a0 = argc、a1 = argv) で渡す約束
# になり、静的領域は廃止された。ここでは3本目の LOAD
# の memsz が filesz と一致する (= argv 領域が無い)
# ことを確かめる。OS 上での実行確認は v29 で済んだ
# (run t.elf hello で argc と argv[1] が届くこと、
# main の戻り値 7 が exit status として Nish に
# 表示されること、iwac の固定点が新方式でも一致)
"$IWAC" --kosaba 'int main(int argc, char **argv) { putc(64 + argc); }' > "$TMP/v22k.elf"
set -- $(readelf -l "$TMP/v22k.elf" | awk '/LOAD/{n++; if (n == 3) {getline; print $1, $2; exit}}')
[ $(( $2 - $1 )) -eq 0 ] || fail "v29: kosaba の静的 argv 領域が残っている (filesz=$1 memsz=$2)"
echo "ok: v29: kosaba の argv はレジスタ渡し (静的領域なし)"

# --- v23: 配列の完成 ---
"$IWAC" --bare 'int a[4]; a[0] = 65; a[1] = 66; a[2] = 67; putc(a[0]); putc(a[1]); putc(a[2]);' > "$TMP/v23a.bin"
check_tail "$TMP/v23a.bin" ABC "v23: int 配列 (要素8バイト、隣と重ならない)"
"$IWAC" --bare 'int a[4]; a[3] = 1000; putc(64 + (a[3] == 1000));' > "$TMP/v23b.bin"
check_run "$TMP/v23b.bin" A "v23: int 配列に大きい値 (ld で読む)"
"$IWAC" --bare 'char t[2][3]; t[0][0] = 65; t[1][2] = 67; t[0][2] = 66; putc(t[0][0]); putc(t[0][2]); putc(t[1][2]);' > "$TMP/v23c.bin"
check_tail "$TMP/v23c.bin" ABC "v23: 2次元 char 配列"
"$IWAC" --bare 'int m[3][4]; m[2][3] = 68; m[0][1] = 65; m[1][0] = 66; putc(m[0][1]); putc(m[1][0]); putc(m[2][3]);' > "$TMP/v23d.bin"
check_tail "$TMP/v23d.bin" ABD "v23: 2次元 int 配列"
"$IWAC" --bare 'char t[2][4]; char *r; r = t[1]; r[0] = 69; r[1] = 70; putc(t[1][0]); putc(t[1][1]);' > "$TMP/v23e.bin"
check_tail "$TMP/v23e.bin" EF "v23: 名前[行] は行の先頭アドレス"
"$IWAC" --bare 'char *s; s = "Hi"; putc(s[0]); putc(s[1]);' > "$TMP/v23f.bin"
check_tail "$TMP/v23f.bin" Hi "v23: ポインタの添字 (char* は歩幅1)"
"$IWAC" --bare 'char buf[8]; char *p; p = buf; p[0] = 72; p[1] = 105; putc(buf[0]); putc(buf[1]);' > "$TMP/v23g.bin"
check_tail "$TMP/v23g.bin" Hi "v23: ポインタの添字書き込み"
"$IWAC" --bare 'void show(char **pp) { putc(*pp[0]); putc(*pp[1]); } int main() { char *names[2]; names[0] = "A"; names[1] = "B"; show(names); }' > "$TMP/v23h.bin"
check_tail "$TMP/v23h.bin" AB "v23: char** の添字は歩幅8 (argv の形)"
"$IWAC" --bare 'int a[4]; i = 2; a[i + 1] = 68; putc(a[3]);' > "$TMP/v23i.bin"
check_run "$TMP/v23i.bin" D "v23: 添字が式"
check_error 'char a[4]; putc(a[0][0]);' "1次元への二重添字"
check_error 'x = 1; putc(x[0]);' "ポインタでない変数への添字"

# --- v24: グローバル宣言とプロトタイプ ---
"$IWAC" --bare 'int g = 65; int main() { putc(g); }' > "$TMP/v24a.bin"
check_run "$TMP/v24a.bin" A "v24: ファイル範囲の初期化つき宣言 (main と混在)"
"$IWAC" --bare 'int g = 60 + 5; int main() { putc(g); }' > "$TMP/v24b.bin"
check_run "$TMP/v24b.bin" A "v24: 初期化子は定数式 (60 + 5)"
"$IWAC" --bare 'char *s = "Hi"; int main() { putc(*s); putc(*(s + 1)); }' > "$TMP/v24c.bin"
check_tail "$TMP/v24c.bin" Hi "v24: 文字列の初期化 (値はその住所)"
"$IWAC" --bare 'int g = 65; int h = 66; int main() { putc(g); putc(h); g = 67; putc(g); }' > "$TMP/v24d.bin"
check_tail "$TMP/v24d.bin" ABC "v24: 初期値つきが並び、後から書き換えもできる"
"$IWAC" --bare 'int is_odd(int n); int is_even(int n) { if (n == 0) { return 1; } return is_odd(n - 1); } int is_odd(int n) { if (n == 0) { return 0; } return is_even(n - 1); } int main() { putc(64 + is_even(10)); putc(64 + is_odd(7)); }' > "$TMP/v24e.bin"
check_tail "$TMP/v24e.bin" AA "v24: プロトタイプで相互再帰"
"$IWAC" --bare 'int f(int); int f(int x) { return x + 1; } int main() { putc(f(64)); }' > "$TMP/v24f.bin"
check_run "$TMP/v24f.bin" A "v24: 宣言の引数は名前なしでもよい"
check_error 'int f(int x); int main() { putc(f(1)); }' "定義のない関数の呼び出し"
check_error 'int g = 1; int h = g + 1; int main() { putc(65); }' "非定数のファイル範囲初期化子"
check_error 'int f(int a, int b); int f(int a) { return a; }' "宣言と定義で引数の数が違う"

# --- v24: KosabaOS の ELF は PT_LOAD 分割 (v28 で3本) ---
"$IWAC" --kosaba examples/hello-kosaba.c > "$TMP/v24k.elf"
[ "$(readelf -l "$TMP/v24k.elf" | grep -c 'LOAD')" -eq 3 ] || fail "v24: PT_LOAD が3本でない"
readelf -l "$TMP/v24k.elf" | awk '/LOAD/{n++; getline; if (n == 1) code_ok = ($3 == "R" && $4 == "E"); if (n == 2) data_ok = ($3 == "RW"); if (n == 3) gbl_ok = ($3 == "RW")} END{exit !(code_ok && data_ok && gbl_ok)}' || fail "v24: 1本目は R E、2本目と3本目は RW のはず"
set -- $(readelf -l "$TMP/v24k.elf" | awk '/LOAD/{n++; if (n == 2) print $3; }')
[ "$1" = "0x0000000040200000" ] || fail "v24: データセグメントの vaddr が 0x40200000 でない ($1)"
echo "ok: v24: kosaba ELF は PT_LOAD 3本 (コード R+X / データ 0x40200000 R+W、v28 で分割)"
# 初期値つきグローバルの初期イメージがデータ側の実体に入る
"$IWAC" --kosaba 'int g = 72; int main() { putc(g); }' > "$TMP/v24k2.elf"
set -- $(readelf -l "$TMP/v24k2.elf" | awk '/LOAD/{n++; if (n == 3) {getline; print $1, $2; exit}}')
[ $(( $1 )) -eq 8 ] || fail "v24: 初期イメージ (グローバル1個=8バイト) が filesz に無い (filesz=$1)"
echo "ok: v24: 初期イメージが3本目のセグメントの実体に入った"

# --- v25: 容量の調整と小さい構文の追随 ---
"$IWAC" --bare 'int calls; int side() { calls = calls + 1; return 66; } int main() { int x = (3 > 2) ? 65 : 66; putc(x); int z = 1 ? 67 : side(); putc(z); if (calls == 0) { putc(48); } int w = 0 ? side() : 68; putc(w); if (calls == 0) { putc(48); } return 0; }' > "$TMP/v25a.bin"
check_tail "$TMP/v25a.bin" AC0D0 "v25: 三項演算子 (短絡で呼ばれない側は評価しない)"
"$IWAC" --bare 'putc(~0 + 66);' > "$TMP/v25b.bin"
check_run "$TMP/v25b.bin" A "v25: ビット反転 ~"
"$IWAC" --bare 'putc((char)65); putc((int)(unsigned char)66 - 1);' > "$TMP/v25c.bin"
check_tail "$TMP/v25c.bin" AA "v25: キャスト (読み捨て)"
"$IWAC" --bare 'x = 60; x += 5; putc(x); x = 130; x >>= 1; putc(x); x = 32; x <<= 1; x += 1; putc(x);' > "$TMP/v25d.bin"
check_tail "$TMP/v25d.bin" AAA "v25: 複合代入 (+= >>= <<=)"
"$IWAC" --bare 'int a[4]; int main() { a[0] = 64; a[0]++; putc(a[0]); int old = a[0]++; putc(old); putc(a[0]); ++a[0]; putc(a[0]); a[0]--; putc(a[0]); return 0; }' > "$TMP/v25e.bin"
check_tail "$TMP/v25e.bin" AABCB "v25: 要素への ++ / -- (前置と後置、文と式)"
"$IWAC" --bare 'char s[8]; int main() { s[0] = 64; s[0]++; putc(s[0]); return 0; }' > "$TMP/v25f.bin"
check_run "$TMP/v25f.bin" A "v25: char 要素への ++ (1バイト幅)"
"$IWAC" --bare 'int a[4]; int main() { int *p = &a[1]; *p = 72; putc(a[1]); return 0; }' > "$TMP/v25g.bin"
check_run "$TMP/v25g.bin" H "v25: 要素への & (&a[1])"
"$IWAC" --bare 'int main() { int i = 0; while (i < 3) i++; if (i == 3) putc(65); else putc(66); for (int k = 0; k < 2; k++) putc(68); { putc(69); } return 0; }' > "$TMP/v25h.bin"
check_tail "$TMP/v25h.bin" ADDE "v25: 単一文の本体と裸のブロック"
"$IWAC" --bare 'int sum8(int a, int b, int c, int d, int e, int f, int g, int h) { return a + b + c + d + e + f + g + h; } putc(sum8(1, 2, 3, 4, 5, 6, 7, 37));' > "$TMP/v25i.bin"
check_run "$TMP/v25i.bin" A "v25: 引数8つ (a0〜a7)"
"$IWAC" --bare 'static int helper(void) { return 65; } static int counter; int main(void) { counter = helper(); putc(counter); return 0; }' > "$TMP/v25j.bin"
check_run "$TMP/v25j.bin" A "v25: static と (void) 引数"
"$IWAC" --bare 'long x = 65536; putc((x >> 10) + 1); putc(65UL); putc(0x42u);' > "$TMP/v25k.bin"
check_tail "$TMP/v25k.bin" AAB "v25: 大きな数と接尾辞 (2047 の壁を撤廃)"
"$IWAC" --bare 'char big[100000]; big[99999] = 65; putc(big[99999]);' > "$TMP/v25l.bin"
check_run "$TMP/v25l.bin" A "v25: 大きな配列 (合計 4MB まで)"
check_error 'int f(int a, int b, int c, int d, int e, int g, int h, int i, int j) { return a; }' "引数9つの定義"

# --- v26: 配列のスコープとローカル配列 ---
"$IWAC" --bare 'int f(void) { char name_buf[32]; name_buf[0] = 65; return name_buf[0]; } int g(void) { char name_buf[32]; name_buf[0] = 66; return name_buf[0]; } int main(void) { putc(f()); putc(g()); return 0; }' > "$TMP/v26a.bin"
check_tail "$TMP/v26a.bin" AB "v26: 別々の関数で同名のローカル配列"
"$IWAC" --bare 'char buf[4]; int main(void) { char buf[4]; buf[0] = 65; putc(buf[0]); return 0; }' > "$TMP/v26b.bin"
check_run "$TMP/v26b.bin" A "v26: ローカル配列が同名グローバルを隠す"
"$IWAC" --bare 'void put_first(char *p) { putc(p[0]); } int main(void) { char m[2][3]; m[0][0] = 65; m[1][0] = 66; m[0][1] = m[1][0] + 1; putc(m[0][1]); put_first(m[1]); return 0; }' > "$TMP/v26c.bin"
check_tail "$TMP/v26c.bin" CB "v26: 2次元のローカル配列と行アドレス"
"$IWAC" --bare 'int rec(int n) { char b[8]; b[0] = 65 + n; if (n == 0) { putc(b[0]); return 0; } rec(n - 1); putc(b[0]); return 0; } int main(void) { rec(2); return 0; }' > "$TMP/v26d.bin"
check_tail "$TMP/v26d.bin" ABC "v26: 再帰でもフレームごとに別の配列"
"$IWAC" --bare 'int main(void) { int a[4]; int x; x = 90; a[0] = 65; a[1] = 66; putc(a[0]); putc(a[1]); putc(x - 25); return 0; }' > "$TMP/v26e.bin"
check_tail "$TMP/v26e.bin" ABA "v26: ローカル配列とローカル変数が重ならない"
"$IWAC" --bare 'int main(void) { char big[5000]; big[4999] = 65; big[0] = 66; putc(big[0]); putc(big[4999]); return 0; }' > "$TMP/v26f.bin"
check_tail "$TMP/v26f.bin" BA "v26: 大きなローカル配列 (フレームのオフセットが addi 範囲外)"
check_error 'int main(void) { char b[4]; char b[8]; return 0; }' "同じ関数で同じ名前の配列を2回宣言"
check_error 'int main(void) { char b[4]; int b; return 0; }' "配列と同じ名前の変数"

# --- v27: セルフホスト ---
check_error 'int main(void) { syscall3(1, 65, 0, 0); return 0; }' "syscall3 (ベアメタルではエラー)"
"$IWAC" --kosaba 'int main(void) { syscall3(1, 65, 0, 0); syscall3(1, 66, 0, 0); return 0; }' > "$TMP/v27sc.elf"
sz=$(od -A n -t u8 -j 96 -N 8 "$TMP/v27sc.elf" | tr -d ' ')
n=$(od -v -t x4 -j 4096 -N "$sz" "$TMP/v27sc.elf" | grep -o '00000073' | wc -l)
[ "$n" -eq 3 ] || fail "v27: syscall3 の ecall が $n 個 (3のはず: 2回分 + 終了)"
echo "ok: v27: syscall3 が ecall になった (2回分 + 終了 = 3)"
# 前処理が文字リテラルを守ること ('"' で文字列と誤認すると
# 後ろの #define が行頭と認識されず効かなくなる)
cat > "$TMP/v27pp.c" <<'EOF'
#ifdef NOPE
int bad(void) { return '"'; }
#endif
int dq(void) { return '"'; }
#define MARK 66
int main(void) { putc(MARK); putc(dq() == 34 ? 65 : 88); return 0; }
EOF
"$IWAC" --bare "$TMP/v27pp.c" > "$TMP/v27pp.bin"
check_tail "$TMP/v27pp.bin" BA "v27: 文字リテラルの後ろでも #define が効く (前処理)"
# 分岐の距離: 本体が beq の届く範囲 (±4KB) を大きく超える
# while / if でも正しく飛べること (分岐の緩和)
{
    echo 'int main(void) { int i = 0; int x = 0; int y = 0;'
    echo 'while (i < 3) {'
    n=0; while [ $n -lt 700 ]; do echo 'x = x + 1;'; n=$((n+1)); done
    echo 'i = i + 1; }'
    echo 'if (x == 2100) putc(65); else putc(88);'
    echo 'if (x == 9999) {'
    n=0; while [ $n -lt 700 ]; do echo 'y = y + 1;'; n=$((n+1)); done
    echo '}'
    echo 'if (x == 2100) putc(66); else putc(88);'
    echo 'return 0; }'
} > "$TMP/v27branch.c"
"$IWAC" --bare "$TMP/v27branch.c" > "$TMP/v27branch.bin"
check_tail "$TMP/v27branch.bin" AB "v27: 4KB を超える本体を持つ while / if (分岐の緩和)"
"$IWAC" --bare 'long a = 0xFFFFFFFF; long b = 0x80200000; putc(a == 0xFFFFFFFF ? 65 : 88); putc(b == 0x80200000 ? 66 : 88); putc(2147483647 > 2147483646 ? 67 : 88); putc(0x80000000 > 2000000000 ? 68 : 88);' > "$TMP/v27const.bin"
check_tail "$TMP/v27const.bin" ABCD "v27: 大きな定数 (0xFFFFFFFF / 0x80200000 / INT_MAX 境界)"
"$IWAC" --bare 'long id(long v) { return v; } int main(void) { putc(id(2066) == 2066 ? 65 : 88); int x; int *p = &x; *p = 2066; putc(x == 2066 ? 66 : 88); putc(*p == 2066 ? 67 : 88); long y; long *q = &y; *q = 70000; putc(y == 70000 ? 68 : 88); char c; char *r = &c; *r = 69; putc(c); return 0; }' > "$TMP/v27deref.bin"
check_tail "$TMP/v27deref.bin" ABCDE "v27: 関数をまたぐ大きな値と *p の幅 (int* / long* は8バイト、char* は1バイト)"
# 一括コンパイルの代表: nori 本体 (+ libdashi +
# ランタイム) を一括で訳せること。セルフホストの
# 固定点 (iwac2 == iwac3) の確認は分割ビルドで、
# 統合検証として別途実施 (doc/selfhost.md)
# (2026-11-18、doc/split-selfhost.md 段2・段3) 固定点の
# 定義は分割ビルド (v33 の節) へ移り、上限は TU 基準に
# なった。iwac 自身の一括コンパイルは上限を超えるため、
# ここでは一括の代表として nori 本体を訳す
"$IWAC" --kosaba nori/nori.c libdashi/libdashi.c kosaba/kosaba_rt.c > "$TMP/v27one.elf" || fail "v27: 一括コンパイル (nori) に失敗"
size=$(wc -c < "$TMP/v27one.elf")
[ "$size" -gt 10000 ] || fail "v27: 一括コンパイルの出力が小さすぎる ($size バイト)"
echo "ok: v27: 一括コンパイル (nori 本体) で $size バイトの ELF ができた"

# --- v28: ELF の BSS 化 (配列のゼロをファイルに含めない) ---
# 大きなゼロ配列 + 初期値つきグローバル: ファイルは小さく、
# 配列の確保分は2本目の p_memsz に、グローバルの実体
# (8バイト) は3本目の p_filesz に出ること
printf 'char pad[200000]; int g = 66; int main() { putc(g); return 0; }' > "$TMP/v28bss.c"
"$IWAC" --kosaba "$TMP/v28bss.c" > "$TMP/v28bss.elf" || fail "v28: BSS テストのコンパイルに失敗"
size=$(wc -c < "$TMP/v28bss.elf")
[ "$size" -lt 16384 ] || fail "v28: 大きなゼロ配列がファイルに含まれている ($size バイト)"
m2=$(od -An -tu8 -j 160 -N 8 "$TMP/v28bss.elf" | tr -d ' ')
[ "$m2" = "200000" ] || fail "v28: 2本目の p_memsz が配列の確保分でない ($m2)"
f3=$(od -An -tu8 -j 208 -N 8 "$TMP/v28bss.elf" | tr -d ' ')
[ "$f3" = "8" ] || fail "v28: 3本目の p_filesz がグローバルの実体でない ($f3)"
echo "ok: v28: ELF の BSS 化 (ファイル $size バイト、配列 200000 バイトはゼロ埋め分)"

# --- v31: オブジェクト出力 (分割コンパイルの段2) ---
# --elf の形と決まりを readelf で確かめる (設計は
# doc/elf-object.md)。リンクの確認は v32 (nori 本体)
# が担う。旧 .iwo の形の確認と参照リンカ mini_nori
# は v42 で引退した (doc/iwo-retirement.md)
printf 'int getg();\nint main() { return getg(); }\n' > "$TMP/v31b.c"
printf 'int g = 65;\nchar *msg = "Hi";\nint getg() { return g; }\n' > "$TMP/v31a.c"
"$IWAC" --kosaba --elf "$TMP/v31b.c" > "$TMP/v31b.eo" || fail "v31: オブジェクト出力 (b) に失敗"
"$IWAC" --kosaba --elf "$TMP/v31a.c" > "$TMP/v31a.eo" || fail "v31: オブジェクト出力 (a) に失敗"
readelf -h "$TMP/v31b.eo" | grep -q 'REL (Relocatable file)' || fail "v31: 再配置可能オブジェクトでない"
readelf -sW "$TMP/v31b.eo" | grep -q 'iwac_entry' || fail "v31: main のあるファイルに iwac_entry が無い"
readelf -sW "$TMP/v31b.eo" | grep -q 'UND getg' || fail "v31: 宣言だけの関数が未定義シンボルにならない"
readelf -sW "$TMP/v31a.eo" | grep -Eq 'OBJECT +GLOBAL +DEFAULT +[0-9]+ +g$' || fail "v31: 初期値つき変数が実体のあるシンボルにならない"
readelf -rW "$TMP/v31a.eo" | grep -q 'R_RISCV_64' || fail "v31: 文字列へのポインタ初期値の再配置が無い"
readelf -rW "$TMP/v31a.eo" | grep -q 'R_RISCV_PCREL_HI20' || fail "v31: 住所作りの再配置が無い"
# v70 で既定が KosabaOS 用になったので --elf 単独は通る。
# 残る禁止は --bare との併用 (v70 の節でも確認している)
"$IWAC" --bare --elf "$TMP/v31a.c" >/dev/null 2>&1 && fail "v31: --bare つきの --elf が通ってしまった"
"$IWAC" --kosaba --elf "$TMP/v31a.c" "$TMP/v31b.c" > "$TMP/v31ab.eo" || fail "v33: 複数ファイルの --elf に失敗"
readelf -h "$TMP/v31ab.eo" | grep -q 'REL (Relocatable file)' || fail "v33: 複数ファイルでもオブジェクトは1つのはず"
echo "ok: v31: オブジェクトの形と決まり"

# --- v32: リンカ nori 本体 (iwac の言語で書いたもの) ---
# gcc で nori を組み立て、オブジェクトをリンクして一括
# コンパイルとバイト一致することと、未定義で止まることを確かめる
if cc -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c 2>/dev/null; then
    "$IWAC" --kosaba --elf "$TMP/v31b.c" > "$TMP/v32b.eo" || fail "v32: オブジェクト出力 (b) に失敗"
    "$IWAC" --kosaba --elf "$TMP/v31a.c" > "$TMP/v32a.eo" || fail "v32: オブジェクト出力 (a) に失敗"
    "$IWAC" --kosaba "$TMP/v31b.c" "$TMP/v31a.c" > "$TMP/v32one.elf" || fail "v32: 一括コンパイルに失敗"
    "$TMP/nori" "$TMP/v32b.eo" "$TMP/v32a.eo" > "$TMP/v32split.elf" || fail "v32: nori でのリンクに失敗"
    cmp -s "$TMP/v32one.elf" "$TMP/v32split.elf" || fail "v32: nori と一括で出力が違う"
    "$IWAC" --kosaba --elf examples/hello-kosaba.c > "$TMP/v32h.eo" || fail "v32: hello のオブジェクト化に失敗"
    "$IWAC" --kosaba examples/hello-kosaba.c > "$TMP/v32h.elf" || fail "v32: hello の一括に失敗"
    "$TMP/nori" "$TMP/v32h.eo" > "$TMP/v32h2.elf" || fail "v32: hello のリンクに失敗"
    cmp -s "$TMP/v32h.elf" "$TMP/v32h2.elf" || fail "v32: hello で nori と一括が違う"
    printf 'int nosuch();\nint main() { return nosuch(); }\n' > "$TMP/v32u.c"
    "$IWAC" --kosaba --elf "$TMP/v32u.c" > "$TMP/v32u.eo" || fail "v32: 未定義テスト用オブジェクトに失敗"
    "$TMP/nori" "$TMP/v32u.eo" >/dev/null 2>&1 && fail "v32: 未定義の関数でリンクが通ってしまった"
    echo "ok: v32: nori でリンクして一括と同じ出力、未定義はエラー"
else
    echo "skip: v32: nori の確認 (cc が無いため)"
fi

# --- 分割セルフホスト計画 段1: nori の大きさ整合チェック ---
# 同じ名前の変数がオブジェクト間で違う大きさを持っていたら
# リンクで止まること (配列には既にある検査の変数版。
# doc/split-selfhost.md 段1)。
# 変数は8バイト枠のスロット制でシンボルの大きさは
# 枠数×8になる (doc/int-width-design.md 決定事項4)。
# LP64 では struct { int a; int b; } (8バイト) と
# struct { int a; } (4バイト) はどちらも1枠で区別
# できないため、枠を跨ぐ大きさ (12バイトで2枠と
# 4バイトで1枠) で確かめる
if [ -x "$TMP/nori" ]; then
    printf 'struct S { int a; int b; int c; }; struct S g; int main() { g.a = 3; return g.a; }\n' > "$TMP/st1a.c"
    printf 'struct S { int a; }; struct S g; int geta() { return g.a; }\n' > "$TMP/st1b.c"
    printf 'struct S { int a; int b; int c; }; struct S g; int geta() { return g.a; }\n' > "$TMP/st1c.c"
    "$IWAC" --kosaba --elf "$TMP/st1a.c" > "$TMP/st1a.eo" || fail "段1: オブジェクト化 (a) に失敗"
    "$IWAC" --kosaba --elf "$TMP/st1b.c" > "$TMP/st1b.eo" || fail "段1: オブジェクト化 (b) に失敗"
    "$IWAC" --kosaba --elf "$TMP/st1c.c" > "$TMP/st1c.eo" || fail "段1: オブジェクト化 (c) に失敗"
    "$TMP/nori" "$TMP/st1a.eo" "$TMP/st1b.eo" >/dev/null 2>&1 && fail "段1: 変数の大きさの食い違いが通ってしまった"
    "$TMP/nori" "$TMP/st1a.eo" "$TMP/st1c.eo" > "$TMP/st1.elf" || fail "段1: 大きさが合うのにリンクできない"
    echo "ok: 段1: nori が変数の大きさの食い違いで止まる"
fi

# --- v33: 再宣言の合併と、分割セルフホスト ---
# ファイル範囲の再宣言 (変数・配列・関数のプロトタイプ) が
# C の仮定義と同じく合併すること、初期値の二重は止まること
"$IWAC" --kosaba 'int x; int x; int a[3]; int a[3]; int f(); int f() { return 41; } int f(); int main() { x = 1; a[0] = f(); return a[0] + x; }' > "$TMP/v33r.elf" || fail "v33: 再宣言の合併ができない"
"$IWAC" --kosaba 'int x = 1; int x = 2; int main() { return x; }' >/dev/null 2>&1 && fail "v33: 初期値の二重が通ってしまった"
echo "ok: v33: 再宣言は合併し、初期値の二重は止まる"
# 分割セルフホスト: 断片ごとにオブジェクト化し、nori で
# つないだものが正の iwac2 (2026-11-18 に定義を移行、
# doc/split-selfhost.md 段2)。一括とのバイト一致は
# 移行期の物差しとして段2まで残したが、段3の上限の
# TU 基準化で一括セルフコンパイルが上限超えになった
# ため引退した
if [ -x "$TMP/nori" ]; then
    for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
        "$IWAC" --kosaba --elf "src/$f.c" > "$TMP/v33-$f.eo" || fail "v33: 断片 $f のオブジェクト化に失敗"
    done
    "$IWAC" --kosaba --elf kosaba/kosaba_rt.c > "$TMP/v33-rt.eo" || fail "v33: rt のオブジェクト化に失敗"
    "$IWAC" --kosaba --elf kosaba/kosaba_malloc.c > "$TMP/v33-malloc.eo" || fail "v33: malloc のオブジェクト化に失敗"
    "$TMP/nori" "$TMP/v33-01-head.eo" "$TMP/v33-02-parse.eo" "$TMP/v33-02b-decl.eo" "$TMP/v33-02c-fpconv.eo" "$TMP/v33-03-gen.eo" "$TMP/v33-03-geninl.eo" "$TMP/v33-03-genstmt.eo" "$TMP/v33-03b-genfp.eo" "$TMP/v33-03c-regplan.eo" "$TMP/v33-04-encode.eo" "$TMP/v33-04b-arm64.eo" "$TMP/v33-05-input.eo" "$TMP/v33-06-preproc.eo" "$TMP/v33-07-main.eo" "$TMP/v33-rt.eo" "$TMP/v33-malloc.eo" > "$TMP/v33split.elf" || fail "v33: 分割リンクに失敗"
    size=$(wc -c < "$TMP/v33split.elf")
    [ "$size" -gt 100000 ] || fail "v33: 分割セルフホストの出力が小さすぎる ($size バイト)"
    [ "$size" -lt 1000000 ] || fail "v33: 分割セルフホストの出力が大きすぎる ($size バイト)"
    echo "ok: v33: 分割セルフホスト (断片→nori) で $size バイトの iwac2 ができた"
    cp "$TMP/v33split.elf" "$TMP/iwac2.elf"
else
    echo "skip: v33: 分割セルフホスト (nori が無いため)"
fi

# --- 段5: ドライバ Misoni ---
# マニフェスト (misoni.txt) を misoni.sh に回させ、
# 出来た iwac2 が一括 (v27 の節) とバイト一致すること。
# リポジトリを $TMP に写して、その中で回す
if [ -x "$TMP/nori" ]; then
    mkdir -p "$TMP/v34/nori"
    cp -r src kosaba misoni misoni.txt "$TMP/v34/"
    cp "$IWAC" "$TMP/v34/iwac"
    cp "$TMP/nori" "$TMP/v34/nori/nori"
    (cd "$TMP/v34" && ./misoni/misoni.sh > misoni.log 2>&1) || fail "段5: Misoni での分割ビルドに失敗"
    cmp -s "$TMP/iwac2.elf" "$TMP/v34/iwac2.elf" || fail "段5: Misoni の iwac2 が分割ビルドの iwac2 と違う"
    echo "ok: 段5: Misoni (マニフェスト駆動) でも iwac2 がバイト一致"
    # v34: --out は出力そのものを変えない (名前は OS 上でのみ効く)
    "$IWAC" --kosaba --elf examples/hello-kosaba.c > "$TMP/v34/plain.eo" || fail "v34: オブジェクト化に失敗"
    "$IWAC" --kosaba --elf --out zzz.eo examples/hello-kosaba.c > "$TMP/v34/named.eo" || fail "v34: --out つきオブジェクト化に失敗"
    cmp -s "$TMP/v34/plain.eo" "$TMP/v34/named.eo" || fail "v34: --out で出力が変わった"
    echo "ok: v34: --out は出力内容を変えない"
    # v34: Misoni 本体 (OS 上のプログラム) が iwac で訳せる
    "$IWAC" --kosaba misoni/misoni.c libdashi/libdashi.c kosaba/kosaba_rt.c > "$TMP/v34/misoni.elf" || fail "v34: misoni.c が訳せない"
    echo "ok: v34: Misoni 本体 (misoni.c) が iwac で訳せる"
else
    echo "skip: 段5: Misoni の確認 (nori が無いため)"
fi

# --- v35: 幅のある整数型 ---
# 折り返し・符号拡張・符号なし演算・要素の歩幅・変換を
# 実行で確かめる (値は putc の並びで比べる)
"$IWAC" --bare 'int main() { uint32 x = 0xFFFFFFFF; x = x + 1; putc(48 + (x == 0)); uint32 z = 0; z = z - 1; putc(48 + (z == 0xFFFFFFFF)); return 0; }' > "$TMP/v35a.bin"
check_tail "$TMP/v35a.bin" 11 "v35: uint32 の折り返し (+1 で 0、-1 で最大)"
"$IWAC" --bare 'int main() { int32 y = -2147483647 - 1; putc(48 + (y == -2147483647 - 1)); y = y >> 31; putc(48 + (y == -1)); int16 s = 32767; s = s + 1; putc(48 + (s == -32767 - 1)); return 0; }' > "$TMP/v35b.bin"
check_tail "$TMP/v35b.bin" 111 "v35: int32 の最小値と算術シフト、int16 の折り返し"
"$IWAC" --bare 'int main() { uint32 d = 0x80000000; d = d / 2; putc(48 + (d == 0x40000000)); uint32 m = 0xFFFFFFFF; putc(48 + (m % 7 == 3)); uint32 r = 0x80000000; r = r >> 4; putc(48 + (r == 0x08000000)); return 0; }' > "$TMP/v35c.bin"
check_tail "$TMP/v35c.bin" 111 "v35: uint32 の除算 (divu)・剰余 (remu)・論理シフト"
"$IWAC" --bare 'int main() { uint16 b[4]; b[0] = 65535; b[1] = 4660; putc(48 + (b[0] == 65535)); putc(48 + (b[1] == 4660)); uint32 c[2]; uint32 *p = c; *p = 0xDEADBEEF; p[1] = 7; putc(48 + (c[0] % 256 == 239)); putc(48 + (c[1] == 7)); return 0; }' > "$TMP/v35d.bin"
check_tail "$TMP/v35d.bin" 1111 "v35: uint16 配列の歩幅、uint32 ポインタの読み書き"
"$IWAC" --bare 'int main() { long v = -1; uint32 u = (uint32)v; putc(48 + (u == 0xFFFFFFFF)); int32 s = (int32)0x80000000; putc(48 + (s < 0)); return 0; }' > "$TMP/v35e.bin"
check_tail "$TMP/v35e.bin" 11 "v35: 幅つきへのキャスト (切り詰めと符号拡張)"
"$IWAC" --bare 'int main() { uint64 w = (uint64)-1; w = w / 16; putc(48 + ((w >> 32) == 0x0FFFFFFF)); putc(48 + ((w & 0xFFFFFFFF) == 0xFFFFFFFF)); uint64 b = (uint64)-1; putc(48 + (b > 1)); putc(48 + ((b >> 60) == 0xF)); return 0; }' > "$TMP/v35f.bin"
check_tail "$TMP/v35f.bin" 1111 "v35: uint64 の除算・符号なし比較・論理シフト"
"$IWAC" --bare 'uint32 inc32(uint32 a) { return a + 1; } int main() { putc(48 + (inc32(0xFFFFFFFF) == 0)); uint32 g = 0xFFFFFFFF; g++; putc(48 + (g == 0)); return 0; }' > "$TMP/v35g.bin"
check_tail "$TMP/v35g.bin" 11 "v35: 関数の戻り値と引数の型、++ の折り返し"
# 幅つきの型でも分割コンパイルが一括と一致する (nori が
# ある環境では実リンクでも確かめる)
printf 'uint32 g;\nuint32 getg() { return g; }\nvoid setg(uint32 v) { g = v; }\n' > "$TMP/v35sa.c"
printf 'uint32 g;\nuint32 getg();\nvoid setg(uint32 v);\nint main() { setg(0xFFFFFFFF); return getg() == 0xFFFFFFFF ? 65 : 66; }\n' > "$TMP/v35sb.c"
"$IWAC" --kosaba --elf "$TMP/v35sa.c" > "$TMP/v35sa.eo" || fail "v35: オブジェクト出力 (a) に失敗"
"$IWAC" --kosaba --elf "$TMP/v35sb.c" > "$TMP/v35sb.eo" || fail "v35: オブジェクト出力 (b) に失敗"
"$IWAC" --kosaba "$TMP/v35sa.c" "$TMP/v35sb.c" > "$TMP/v35one.elf" || fail "v35: 一括コンパイルに失敗"
"$TMP/nori" "$TMP/v35sa.eo" "$TMP/v35sb.eo" > "$TMP/v35mini.elf" || fail "v35: nori でのリンクに失敗"
cmp -s "$TMP/v35one.elf" "$TMP/v35mini.elf" || fail "v35: 分割 (nori) と一括で出力が違う"
echo "ok: v35: 幅つきの型の分割コンパイルが一括と一致"

# --- v36: typedef ---
# 型への別名。名簿を引いて展開するので、幅つきの型の
# 折り返しやポインタの歩幅がそのまま効くこと
"$IWAC" --bare 'typedef uint32 u32; u32 addwrap(u32 a, u32 b) { return a + b; } int main() { u32 x = 0xFFFFFFFF; putc(48 + (addwrap(x, 1) == 0)); u32 g = 0xFFFFFFFF; g++; putc(48 + (g == 0)); return 0; }' > "$TMP/v36a.bin"
check_tail "$TMP/v36a.bin" 11 "v36: typedef 名での宣言・引数・戻り値 (折り返し)"
"$IWAC" --bare 'typedef uint32 u32; typedef u32 word; typedef uint32 *u32ptr; typedef char *str; int main() { word w = 0xFFFFFFFF; w = w + 1; putc(48 + (w == 0)); u32 v = 5; u32ptr p = &v; *p = 0xFFFFFFFF; putc(48 + (v == 0xFFFFFFFF)); str s = "A"; putc(s[0]); return 0; }' > "$TMP/v36b.bin"
check_tail "$TMP/v36b.bin" 11A "v36: 連鎖 typedef・ポインタの typedef・char * の typedef"
"$IWAC" --bare 'typedef uint32 u32; typedef int16 i16; int main() { u32 a[2]; a[0] = 0x12345678; putc(48 + (a[0] == 0x12345678)); u32 z = (u32)-1; putc(48 + (z == 0xFFFFFFFF)); i16 h = 32767; h = h + 1; putc(48 + (h == -32767 - 1)); return 0; }' > "$TMP/v36c.bin"
check_tail "$TMP/v36c.bin" 111 "v36: typedef 名の配列・キャスト・int16 の折り返し"
"$IWAC" --bare 'typedef long i64; typedef unsigned long usz; int main() { i64 v = -1; putc(48 + (v < 0)); usz u = 0xFFFFFFFF; u = u + 1; putc(48 + (u > 0xFFFFFFFF)); static i64 c; c = c + 5; putc(48 + (c == 5)); return 0; }' > "$TMP/v36d.bin"
check_tail "$TMP/v36d.bin" 111 "v36: 従来の型への typedef (64ビットのまま)"
check_error 'int main() { typedef int x; return 0; }' "v36: 関数の中の typedef"
check_error 'typedef int x; typedef uint32 x; int main() { return 0; }' "v36: typedef 名の違う型への付け直し"
check_error 'int x; typedef int x; int main() { return 0; }' "v36: 変数と同名の typedef"
# typedef を使っても分割コンパイルが一括と一致する (各 TU が
# 自分の typedef を持つ。宣言の形は v35 の分割チェックと同じ)
printf 'typedef uint32 u32;\nu32 g;\nu32 getg() { return g; }\nvoid setg(u32 v) { g = v; }\n' > "$TMP/v36sa.c"
printf 'typedef uint32 u32;\nu32 g;\nu32 getg();\nvoid setg(u32 v);\nint main() { setg(0xFFFFFFFF); return getg() == 0xFFFFFFFF ? 65 : 66; }\n' > "$TMP/v36sb.c"
"$IWAC" --kosaba --elf "$TMP/v36sa.c" > "$TMP/v36sa.eo" || fail "v36: オブジェクト出力 (a) に失敗"
"$IWAC" --kosaba --elf "$TMP/v36sb.c" > "$TMP/v36sb.eo" || fail "v36: オブジェクト出力 (b) に失敗"
"$IWAC" --kosaba "$TMP/v36sa.c" "$TMP/v36sb.c" > "$TMP/v36one.elf" || fail "v36: 一括コンパイルに失敗"
"$TMP/nori" "$TMP/v36sa.eo" "$TMP/v36sb.eo" > "$TMP/v36mini.elf" || fail "v36: nori でのリンクに失敗"
cmp -s "$TMP/v36one.elf" "$TMP/v36mini.elf" || fail "v36: 分割 (nori) と一括で出力が違う"
echo "ok: v36: typedef の分割コンパイルが一括と一致"

# --- v37: 構造体 ---
# 定義とレイアウトは C 互換 (doc/struct.md)。sizeof は
# gcc の値と一致するはず (Point 8、Flags 16、Rect 16)
"$IWAC" --bare 'struct Point { int32 x; int32 y; }; struct Flags { char kind; uint32 mask; char name[8]; }; struct Rect { struct Point tl; struct Point br; }; int main() { putc(48 + sizeof(struct Point) - 8 + 1); putc(48 + (sizeof(struct Flags) == 16)); putc(48 + (sizeof(struct Rect) == 16)); putc(48 + (sizeof(char) == 1)); putc(48 + (sizeof(int) == 4)); return 0; }' > "$TMP/v37a.bin"
check_tail "$TMP/v37a.bin" 11111 "v37: sizeof が C と同じレイアウト"
"$IWAC" --bare 'struct Point { int32 x; int32 y; }; struct Flags { char kind; uint32 mask; char name[8]; }; struct Point p; struct Flags f; int main() { p.x = 3; p.y = 4; putc(48 + p.x + p.y); f.kind = 65; f.mask = 0x12345678; f.name[2] = 122; putc(f.kind); putc(48 + (f.mask == 0x12345678)); putc(f.name[2]); return 0; }' > "$TMP/v37b.bin"
check_tail "$TMP/v37b.bin" "7A1z" "v37: メンバの読み書き・配列メンバ・パディング"
"$IWAC" --bare 'struct Point { int32 x; int32 y; }; struct Node { int32 value; struct Node *next; }; struct Point pts[4]; struct Node n1; struct Node n2; int main() { struct Point *q = &pts[0]; q->x = 9; pts[3].y = 2; putc(48 + pts[0].x); putc(48 + pts[3].y); n1.value = 7; n1.next = &n2; n2.value = 8; putc(48 + n1.next->value - 1); return 0; }' > "$TMP/v37c.bin"
check_tail "$TMP/v37c.bin" "927" "v37: -> ・構造体の配列・リンクリスト"
"$IWAC" --bare 'struct Mix { char a; int32 b; char c; int64 d; int16 e; char f; }; struct Mix m; typedef struct Mix Mix; int main() { m.a = 97; m.b = 0x11223344; m.c = 99; m.d = 0x01020304; m.e = 0x5566; m.f = 102; putc(m.a); putc(48 + (m.b == 0x11223344)); putc(m.c); putc(48 + (m.d == 0x01020304)); putc(48 + (m.e == 0x5566)); putc(m.f); m.c = 88; m.f = 90; putc(48 + (m.b == 0x11223344)); Mix loc; loc.b = 5; putc(48 + loc.b); return 0; }' > "$TMP/v37d.bin"
check_tail "$TMP/v37d.bin" "a1c11f15" "v37: パディングで隣が壊れない・typedef struct・ローカル"
"$IWAC" --bare 'struct Point { int32 x; int32 y; }; struct Point p; int main() { p.x = 1; p.x++; ++p.y; putc(48 + p.x + p.y); struct Point *q = &p; putc(48 + (q->x == 2)); return 0; }' > "$TMP/v37e.bin"
check_tail "$TMP/v37e.bin" "31" "v37: メンバの ++ と & ・->"
# (v37 の値渡し・値返し・丸ごと代入のエラー確認は、v45 で解禁したため v45 の節に移した)
check_error 'struct P { int32 x; }; struct P a; int main() { a.zzz = 1; return 0; }' "v37: 無いメンバ"
check_error 'struct P { int32 x; }; struct P a; int main() { struct P *q = &a; q.x = 1; return 0; }' "v37: ポインタへの ."
check_error 'struct P { int32 x; }; int main() { struct P a = 1; return 0; }' "v37: 構造体の初期化"
check_error 'int main() { struct P { int32 x; }; return 0; }' "v37: 関数の中の定義"
# 構造体を使っても分割コンパイルが一括と一致する (各 TU が
# 同じ定義を持ち、複数枠のグローバルが合併される)
printf 'struct Point { int32 x; int32 y; };\nstruct Flags { char kind; uint32 mask; char name[8]; };\nstruct Point gp;\nstruct Flags gf;\nint after;\nint fill() { gp.x = 3; gp.y = 4; gf.kind = 75; gf.mask = 0x99; gf.name[1] = 110; after = 5; return gp.x + gp.y; }\n' > "$TMP/v37sa.c"
printf 'struct Point { int32 x; int32 y; };\nstruct Flags { char kind; uint32 mask; char name[8]; };\nstruct Point gp;\nstruct Flags gf;\nint after;\nint fill();\nint main() { int r = fill(); putc(48 + r); putc(gf.kind); putc(48 + (gf.mask == 0x99)); putc(gf.name[1]); putc(48 + after); putc(10); return 0; }\n' > "$TMP/v37sb.c"
"$IWAC" --kosaba --elf "$TMP/v37sa.c" > "$TMP/v37sa.eo" || fail "v37: オブジェクト出力 (a) に失敗"
"$IWAC" --kosaba --elf "$TMP/v37sb.c" > "$TMP/v37sb.eo" || fail "v37: オブジェクト出力 (b) に失敗"
"$IWAC" --kosaba "$TMP/v37sa.c" "$TMP/v37sb.c" > "$TMP/v37one.elf" || fail "v37: 一括コンパイルに失敗"
"$TMP/nori" "$TMP/v37sa.eo" "$TMP/v37sb.eo" > "$TMP/v37mini.elf" || fail "v37: nori でのリンクに失敗"
cmp -s "$TMP/v37one.elf" "$TMP/v37mini.elf" || fail "v37: 分割 (nori) と一括で出力が違う"
echo "ok: v37: 構造体の分割コンパイルが一括と一致"

# --- v38: Asari (encode の別出し) ---
# 物差しは ELF オブジェクトのバイト一致: iwac --elf の
# 出力と、iwac --asari → Asari の出力が全く同じこと
# (doc/asari.md。v42 で Asari の出力も ELF になった)
gcc -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "v38: Asari のホストビルドに失敗"
asari_check() {
    # $1 = ラベル、残り = ソースファイル
    label=$1; shift
    "$IWAC" --kosaba --elf "$@" > "$TMP/v38.eo" || fail "v38: ELF オブジェクト出力に失敗 ($label)"
    "$IWAC" --kosaba --asari "$@" > "$TMP/v38.ias" || fail "v38: Asari 形式の出力に失敗 ($label)"
    "$TMP/asari" "$TMP/v38.ias" > "$TMP/v38a.eo" || fail "v38: Asari が失敗 ($label)"
    cmp -s "$TMP/v38.eo" "$TMP/v38a.eo" || fail "v38: Asari の出力が内部 encode と違う ($label)"
}
asari_check hello examples/hello-kosaba.c
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    asari_check "断片 $f" "src/$f.c"
done
echo "ok: v38: Asari が全断片で内部 encode とバイト一致"
asari_check nori nori/nori.c libdashi/libdashi.c
asari_check asari自身 asari/asari.c libdashi/libdashi.c
asari_check rt kosaba/kosaba_rt.c
asari_check 構造体 "$TMP/v37sa.c"
echo "ok: v38: Asari が nori・Asari 自身・rt・構造体でも一致"
# チェーン: iwac → Asari → nori が直接の ELF と一致
"$IWAC" --kosaba --asari examples/hello-kosaba.c > "$TMP/v38h.ias" || fail "v38: チェーン用の出力に失敗"
"$TMP/asari" "$TMP/v38h.ias" > "$TMP/v38h.eo" || fail "v38: チェーンで Asari が失敗"
"$TMP/nori" "$TMP/v38h.eo" > "$TMP/v38h.elf" || fail "v38: チェーンで nori が失敗"
"$IWAC" --kosaba examples/hello-kosaba.c > "$TMP/v38hd.elf" || fail "v38: 直接の ELF 出力に失敗"
cmp -s "$TMP/v38h.elf" "$TMP/v38hd.elf" || fail "v38: チェーンの ELF が直接と違う"
echo "ok: v38: iwac → Asari → nori のチェーンが直接出力と一致"

# --- v39: オブジェクトの ELF 化 ---
# 物差しは「ELF 経由のリンク結果が一括とバイト一致」
# すること (doc/elf-object.md)。v39 当時は .iwo 経由
# との比較だったが、v42 の .iwo 引退で一括との比較に
# 替えた (rt と組のリンクは v33 と同じ形)。全断片の
# 組だけは、段3で一括が上限超えになったため、v33 の
# 分割ビルド (iwac2) と比べる
elf_check() {
    # $1 = ラベル、残り = ソース。rt と組でリンクして
    # 一括と比べる。先頭に kosaba_flush の宣言だけの
    # ファイルを足す: 入口の接頭辞の形 (flush を呼ぶか)
    # を宣言の有無で揃え、一括とリンクで同じ形にする
    # (宣言の無い TU は接頭辞が短く、rt と組にすると
    # 一括と形が違う。iwac.h の約束と同じ)
    label=$1; shift
    printf 'void kosaba_flush();\n' > "$TMP/v39pre.c"
    "$IWAC" --kosaba --elf "$TMP/v39pre.c" "$@" > "$TMP/v39.eo" || fail "v39: ELF オブジェクト出力に失敗 ($label)"
    "$IWAC" --kosaba --elf kosaba/kosaba_rt.c > "$TMP/v39rt.eo" || fail "v39: rt の ELF 出力に失敗 ($label)"
    "$IWAC" --kosaba "$TMP/v39pre.c" "$@" kosaba/kosaba_rt.c > "$TMP/v39d.elf" || fail "v39: 一括出力に失敗 ($label)"
    "$TMP/nori" "$TMP/v39.eo" "$TMP/v39rt.eo" > "$TMP/v39b.elf" || fail "v39: ELF オブジェクトのリンクに失敗 ($label)"
    cmp -s "$TMP/v39d.elf" "$TMP/v39b.elf" || fail "v39: ELF 経由のリンク結果が一括と違う ($label)"
}
elf_check hello examples/hello-kosaba.c
# 全断片 (rt と組でリンクし、一括版と比べる)
V39_OBJS_EO=""
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    "$IWAC" --kosaba --elf "src/$f.c" > "$TMP/v39-$f.eo" || fail "v39: 断片 $f の ELF 出力に失敗"
    V39_OBJS_EO="$V39_OBJS_EO $TMP/v39-$f.eo"
done
"$IWAC" --kosaba --elf kosaba/kosaba_rt.c > "$TMP/v39-rt.eo" || fail "v39: rt の ELF 出力に失敗"
"$IWAC" --kosaba --elf kosaba/kosaba_malloc.c > "$TMP/v39-malloc.eo" || fail "v39: malloc の ELF 出力に失敗"
"$TMP/nori" $V39_OBJS_EO "$TMP/v39-rt.eo" "$TMP/v39-malloc.eo" > "$TMP/v39full-b.elf" || fail "v39: 全断片の ELF リンクに失敗"
cmp -s "$TMP/iwac2.elf" "$TMP/v39full-b.elf" || fail "v39: 全断片のリンク結果が v33 の iwac2 と違う"
echo "ok: v39: ELF オブジェクト (hello・全断片) のリンクが一致"
elf_check nori nori/nori.c libdashi/libdashi.c
elf_check asari自身 asari/asari.c libdashi/libdashi.c
elf_check 構造体 "$TMP/v37sa.c" "$TMP/v37sb.c"
echo "ok: v39: ELF オブジェクトが nori・Asari 自身・構造体でも一致"

# --- v40: 配列の初期化子 (doc/array-init.md) ---
# 値は実行コードではなくデータとして運ばれる。
# まずベアメタルで「読める値・0 埋め・書き戻し」を確かめる
"$IWAC" --bare 'int32 t[5] = { 10, -20, 300, 0, 0 };
if (t[0] == 10) putc(65);
if (t[1] == -20) putc(66);
if (t[2] == 300) putc(67);
if (t[3] == 0) putc(68);
t[3] = 5; if (t[3] == 5) putc(69);
char m[] = "hi";
if (m[0] == 104) putc(70);
if (m[2] == 0) putc(71);
int a[2][3] = { {1, 2, 3}, {4, 5, 6} };
if (a[1][2] == 6) putc(72);
long b[] = { 1000000, -2 };
if (b[0] + b[1] == 999998) putc(73);' > "$TMP/v40a.bin"
check_tail "$TMP/v40a.bin" 'ABCDEFGHI' "v40: 配列初期化子の値が読める"
# KosabaOS 向け: 一括とオブジェクト経路が一致
cat > "$TMP/v40t.c" <<'V40TEST'
int32 tbl[5] = { 10, -20, 0x100, 0, 0 };
char msg[6] = "hello";
int mat[2][3] = { {1, 2, 3}, {4, 5, 6} };
long big[] = { 123456789, -1 };
int get(int i) { return tbl[i]; }
int main() { return get(1) + msg[1] + mat[1][2]; }
V40TEST
"$IWAC" --kosaba "$TMP/v40t.c" > "$TMP/v40d.elf" || fail "v40: 一括出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v40t.c" > "$TMP/v40.eo" || fail "v40: ELF 出力に失敗"
"$TMP/nori" "$TMP/v40.eo" > "$TMP/v40b.elf" || fail "v40: ELF のリンクに失敗"
cmp -s "$TMP/v40d.elf" "$TMP/v40b.elf" || fail "v40: ELF 経由が一括と違う"
"$IWAC" --kosaba --asari "$TMP/v40t.c" > "$TMP/v40.ias" || fail "v40: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v40.ias" > "$TMP/v40s.eo" || fail "v40: Asari が失敗"
"$TMP/nori" "$TMP/v40s.eo" > "$TMP/v40c.elf" || fail "v40: Asari 経由のリンクに失敗"
cmp -s "$TMP/v40d.elf" "$TMP/v40c.elf" || fail "v40: Asari 経由が一括と違う"
echo "ok: v40: 配列初期化子の一括と ELF・Asari 経由が一致"
asari_check 配列初期化子 "$TMP/v40t.c"
elf_check 配列初期化子 "$TMP/v40t.c"
# 分割 TU: 仮宣言と初期値つき定義が合併する (両順)
cat > "$TMP/v40s1.c" <<'V40TEST'
int tbl[4];
int get(int i) { return tbl[i]; }
V40TEST
cat > "$TMP/v40s2.c" <<'V40TEST'
int get(int i);
int tbl[4] = { 5, 6, 7, 8 };
int main() { return get(2); }
V40TEST
"$IWAC" --kosaba "$TMP/v40s1.c" "$TMP/v40s2.c" > "$TMP/v40sd.elf" || fail "v40: 分割の一括に失敗"
"$IWAC" --kosaba --elf "$TMP/v40s1.c" > "$TMP/v40s1.eo" || fail "v40: 分割1の ELF 出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v40s2.c" > "$TMP/v40s2.eo" || fail "v40: 分割2の ELF 出力に失敗"
"$TMP/nori" "$TMP/v40s1.eo" "$TMP/v40s2.eo" > "$TMP/v40se12.elf" || fail "v40: 分割 ELF のリンクに失敗"
cmp -s "$TMP/v40sd.elf" "$TMP/v40se12.elf" || fail "v40: 分割 ELF 経由が一括と違う"
"$TMP/nori" "$TMP/v40s2.eo" "$TMP/v40s1.eo" > "$TMP/v40se21.elf" || fail "v40: 分割 ELF 逆順のリンクに失敗"
cmp -s "$TMP/v40sd.elf" "$TMP/v40se21.elf" || fail "v40: 分割 ELF 逆順が一括と違う"
echo "ok: v40: 分割 TU の仮宣言と初期値つき定義が合併する"
# エラーになる形
check_error 'int a[2] = { 1, 2, 3 }; a[0]' "v40: 初期化子が多すぎる"
check_error 'int f() { int a[2] = { 1, 2 }; return a[0]; } f()' "v40: 関数の中の配列初期化"
check_error 'char s[3] = "toolong"; s[0]' "v40: 文字列が配列より長い"

# --- v41: 行継続 (スプライス、doc/splice.md) ---
# 行末のバックスラッシュ+改行が入力層で消える。
# 値で確かめる (文字列・コメント・#define・数値)
cat > "$TMP/v41a.c" <<'V41TEST'
#define V 12\
3
char *s = "abc\
def";
i = 0; while (s[i]) i = i + 1;
if (i == 6) putc(65);
x = 1; // comment \
 x = 99;
if (x == 1) putc(66);
if (V == 123) putc(67);
y = 4\
2;
if (y == 42) putc(68);
V41TEST
"$IWAC" --bare "$TMP/v41a.c" > "$TMP/v41a.bin"
check_tail "$TMP/v41a.bin" 'ABCD' "v41: 行継続が文字列・コメント・#define・数値で効く"
# 癖4の再現: 代入文の行またぎ (バックスラッシュつき)
cat > "$TMP/v41b.c" <<'V41TEST'
int a[8];
int b[8];
int main() { int i; i = 0; b[1] = 7;
    while (i < 3) { a[i * 2 + 1] \
 = b[i]; i = i + 1; } return a[1]; }
V41TEST
"$IWAC" --kosaba "$TMP/v41b.c" > "$TMP/v41b.elf" || fail "v41: 行またぎの代入がコンパイルできない"
echo "ok: v41: 代入文の行またぎ (バックスラッシュつき) が通る"
# バックスラッシュ無しの行またぎは引き続きエラー
check_error 'int a[8]; int b[8];
int main() { int i; i = 0; a[1]
 = b[0]; return a[1]; }' "v41: バックスラッシュ無しの行またぎ"

# --- v42: .iwo の引退 (doc/iwo-retirement.md) ---
# 旧 --object は廃止され、nori は ELF 以外を受けない。
# オブジェクト経路の一括一致は v31〜v40 の各節が
# ELF で担う。ここでは「引退したこと」自体を確かめる
"$IWAC" --kosaba --object examples/hello-kosaba.c >/dev/null 2>&1 && fail "v42: 廃止した --object が通ってしまった"
echo "ok: v42: --object は廃止されている"
printf 'iwacobj 1\ntarget kosaba\nend\n' > "$TMP/v42fake.iwo"
"$TMP/nori" "$TMP/v42fake.iwo" >/dev/null 2>&1 && fail "v42: nori が .iwo を受けてしまった"
echo "ok: v42: nori は ELF オブジェクトだけを読む"

# --- v43: switch (doc/switch.md) ---
# 振る舞いはベア QEMU の出力で確かめる
"$IWAC" --bare 'x=2; switch (x) { case 1: putc(65); break; case 2: putc(66); break; default: putc(67); }' > "$TMP/v43a.bin"
check_tail "$TMP/v43a.bin" 'B' "v43: switch の基本の振り分け"
"$IWAC" --bare 'x=1; switch (x) { case 1: putc(65); case 2: putc(66); case 3: putc(67); }' > "$TMP/v43b.bin"
check_tail "$TMP/v43b.bin" 'ABC' "v43: fallthrough"
"$IWAC" --bare 'x=9; switch (x) { case 1: putc(65); default: putc(68); case 2: putc(66); }' > "$TMP/v43c.bin"
check_tail "$TMP/v43c.bin" 'DB' "v43: default が真ん中 (後ろへ落ちる)"
"$IWAC" --bare 'i=0; while (i < 5) { switch (i) { case 1: i = i + 1; continue; case 3: putc(35); break; default: putc(48 + i); } putc(42); i = i + 1; }' > "$TMP/v43d.bin"
check_tail "$TMP/v43d.bin" '0*2*#*4*' "v43: ループ中の switch (continue はループへ、break は switch を抜ける)"
"$IWAC" --bare 'x=1; switch (x) { case 1: j=0; while (j < 3) { if (j == 1) break; putc(120); j = j + 1; } putc(89); case 2: putc(90); }' > "$TMP/v43e.bin"
check_tail "$TMP/v43e.bin" 'xYZ' "v43: case の中のループの break はループを抜ける"
"$IWAC" --bare 'x=1; y=2; switch (x) { case 1: switch (y) { case 2: putc(73); break; default: putc(63); } putc(79); break; default: putc(63); }' > "$TMP/v43f.bin"
check_tail "$TMP/v43f.bin" 'IO' "v43: switch の入れ子"
"$IWAC" --bare 'uint32 w; w = 0xFFFFFFFF; switch (w) { case -1: putc(85); break; default: putc(63); }' > "$TMP/v43g.bin"
check_tail "$TMP/v43g.bin" 'U' "v43: 幅つき型の制御式 (uint32 と case -1)"
check_error 'x=1; switch (x) { case 1: putc(65); case 1: putc(66); }' "v43: case の重複"
check_error 'x=1; switch (x) { default: putc(65); default: putc(66); }' "v43: default の重複"
check_error 'x=1; switch (x) { putc(65); case 1: putc(66); }' "v43: ラベルの前の文"
check_error 'x=1; y=2; switch (x) { case y: putc(65); }' "v43: 定数でない case"
check_error 'x=1; switch (x) case 1: putc(65);' "v43: 本体の { } が無い"

# --- v44: 関数ポインタ (doc/funcptr.md) ---
# 振る舞いはベア QEMU の出力で確かめる
cat > "$TMP/v44mini.c" <<'V44MINI'
typedef int (*op)(int);
int st;
int op_inc(int pc) { st = st + 1; return pc + 1; }
int op_dbl(int pc) { st = st * 2; return pc + 1; }
op table[3] = { op_inc, op_dbl, 0 };
int main() {
    int prog[4];
    int pc;
    prog[0] = 0; prog[1] = 0; prog[2] = 1; prog[3] = 9;
    st = 1; pc = 0;
    while (prog[pc] != 9) {
        op h = table[prog[pc]];
        pc = h(pc);
    }
    putc(st == 6 ? 'Y' : 'N');
    return 0;
}
V44MINI
"$IWAC" --bare "$TMP/v44mini.c" > "$TMP/v44a.bin"
check_tail "$TMP/v44a.bin" 'Y' "v44: ハンドラ表で回す小さなインタプリタ"
"$IWAC" --bare 'int inc(int x) { return x + 1; } int dbl(int x) { return x * 2; } int (*fp)(int) = inc; int (*tbl[2])(int) = { inc, dbl }; putc(tbl[1](fp(10)) == 22 ? 89 : 78);' > "$TMP/v44b.bin"
check_tail "$TMP/v44b.bin" 'Y' "v44: 直接宣言子 (変数と配列、初期化子つき)"
"$IWAC" --bare 'int inc(int x) { return x + 1; } typedef int (*op)(int); int apply(op f, int v) { return f(v); } putc(apply(inc, 41) == 42 ? 89 : 78);' > "$TMP/v44c.bin"
check_tail "$TMP/v44c.bin" 'Y' "v44: コールバック (関数ポインタの引数)"
cat > "$TMP/v44d.c" <<'V44D'
typedef int (*op)(int);
int inc(int x) { return x + 1; }
op tbl[2];
int main() {
    tbl[0] = inc;
    op h = tbl[0];
    putc((*h)(1) == 2 && tbl[1] == 0 ? 'Y' : 'N');
    return 0;
}
V44D
"$IWAC" --bare "$TMP/v44d.c" > "$TMP/v44d.bin"
check_tail "$TMP/v44d.bin" 'Y' "v44: (*h)(x) の形と NULL チェック"
cat > "$TMP/v44mem.c" <<'V44MEM'
typedef int (*op)(int);
int inc(int x) { return x + 1; }
int dbl(int x) { return x * 2; }
struct Dev { op f; op tbl[2]; int base; };
int main() {
    struct Dev d;
    struct Dev *p;
    p = &d;
    d.f = dbl;
    d.tbl[0] = inc;
    d.tbl[1] = dbl;
    d.base = 10;
    putc(p->f(3) + d.tbl[0](1) + p->tbl[1](d.base) == 28 ? 'Y' : 'N');
    return 0;
}
V44MEM
"$IWAC" --bare "$TMP/v44mem.c" > "$TMP/v44e.bin"
check_tail "$TMP/v44e.bin" 'Y' "v44: 構造体のメンバの関数ポインタ"
cat > "$TMP/v44rec.c" <<'V44REC'
typedef int (*op)(int);
int fact_step(int x);
op cur = fact_step;
int fact_step(int x) {
    if (x <= 1) return 1;
    return x * cur(x - 1);
}
op pick(int i) { return cur; }
int main() {
    op h = pick(0);
    putc(h(5) == 120 ? 'Y' : 'N');
    return 0;
}
V44REC
"$IWAC" --bare "$TMP/v44rec.c" > "$TMP/v44f.bin"
check_tail "$TMP/v44f.bin" 'Y' "v44: 再帰するハンドラと、ハンドラを返す関数"
check_error 'typedef int (*A)(int); typedef int (*B)(int, int); int f(int x) { return x; } A a = f; B b; b = a;' "v44: 署名の違う代入"
check_error 'typedef int (*op)(int); int f(int x) { return x; } op h = f; h(1, 2);' "v44: 引数の数が違う間接呼び出し"
check_error 'typedef int (*op)(int); int f(int x); op h = f;' "v44: 本体の無い関数の住所 (初期化子)"
check_error 'typedef int (*op)(int); int g(int x, int y) { return x; } op tbl[1] = { g };' "v44: 署名の違う関数を表の初期化子に"
check_error 'int x; x(1);' "v44: 関数ポインタでないものの呼び出し"
check_error 'int f(int x) { return x; } int g = f;' "v44: 関数の住所を int の初期化子に"
# オブジェクト経路: 初期化子つきの関数ポインタでも
# リンク結果が一括ビルドと一致し、Asari のオブジェクトが
# iwac と一致すること
cat > "$TMP/v44obj.c" <<'V44OBJ'
typedef int (*handler)(int);
int op_inc(int x) { return x + 1; }
int op_dbl(int x) { return x * 2; }
handler cur = op_inc;
handler table[3] = { op_inc, op_dbl, 0 };
int main() {
    handler h = op_dbl;
    return h(10) + table[0](cur(1));
}
V44OBJ
cat > "$TMP/v44rt.c" <<'V44RT'
int flushed;
void kosaba_flush() { flushed = 1; }
V44RT
printf 'void kosaba_flush();\n' > "$TMP/v44pre.c"
"$IWAC" --kosaba "$TMP/v44pre.c" "$TMP/v44obj.c" "$TMP/v44rt.c" > "$TMP/v44direct.elf" || fail "v44: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v44pre.c" "$TMP/v44obj.c" > "$TMP/v44obj.eo" || fail "v44: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v44pre.c" "$TMP/v44rt.c" > "$TMP/v44rt.eo" || fail "v44: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v44obj.eo" "$TMP/v44rt.eo" > "$TMP/v44link.elf" || fail "v44: nori でのリンクに失敗"
cmp -s "$TMP/v44direct.elf" "$TMP/v44link.elf" || fail "v44: リンク結果が一括ビルドと違う"
echo "ok: v44: 関数ポインタ (初期化子つき) のリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v44pre.c" "$TMP/v44obj.c" "$TMP/v44rt.c" > "$TMP/v44.ias" || fail "v44: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v44.ias" > "$TMP/v44asari.eo" || fail "v44: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v44pre.c" "$TMP/v44obj.c" "$TMP/v44rt.c" > "$TMP/v44iwac.eo" || fail "v44: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v44iwac.eo" "$TMP/v44asari.eo" || fail "v44: Asari のオブジェクトが iwac と違う"
echo "ok: v44: Asari のオブジェクトが iwac と一致 (関数ポインタ)"


# --- v45: 構造体の値セマンティクス (doc/struct-value.md) ---
# 振る舞いはベア QEMU の出力で確かめる
cat > "$TMP/v45a.c" <<'V45A'
struct P { int x; int y; };
struct In { int a; };
struct Out { struct In in; int b; };
struct P arr[2];
int main() {
    struct P a; struct P b; struct Out o1; struct Out o2;
    struct P *pp;
    a.x = 1; a.y = 2; b = a; b.x = 9;
    o1.in.a = 5; o1.b = 6; o2 = o1; o2.in.a = 7;
    arr[0] = a; arr[1].x = 3; arr[1].y = 4; a = arr[1];
    o2.in = o1.in;
    pp = &a; *pp = b;
    putc(a.x == 9 && b.y == 2 && o1.in.a == 5 &&
         o2.in.a == 5 && o2.b == 6 && arr[0].y == 2 ? 'Y' : 'N');
    return 0;
}
V45A
"$IWAC" --bare "$TMP/v45a.c" > "$TMP/v45a.bin"
check_tail "$TMP/v45a.bin" 'Y' "v45: 丸ごと代入 (変数・要素・メンバ・ポインタ越し)"
cat > "$TMP/v45b.c" <<'V45B'
struct P { int x; int y; };
struct P make(int x, int y) { struct P r; r.x = x; r.y = y; return r; }
int sum(struct P p) { return p.x + p.y; }
struct P swap(struct P p) { struct P r; r.x = p.y; r.y = p.x; return r; }
int main() {
    struct P a; struct P b;
    a = make(3, 4);
    b = swap(a);
    putc(a.x == 3 && a.y == 4 && sum(a) == 7 &&
         b.x == 4 && b.y == 3 && sum(swap(a)) == 7 ? 'Y' : 'N');
    return 0;
}
V45B
"$IWAC" --bare "$TMP/v45b.c" > "$TMP/v45b.bin"
check_tail "$TMP/v45b.bin" 'Y' "v45: 値渡しと値返し (B 方式、呼び出し結果の引数)"
cat > "$TMP/v45c.c" <<'V45C'
struct Big { int a; int b; int c; };
int mix(int s1, struct Big b, int s2) { return s1 + b.a + b.b + b.c + s2; }
int mut(struct Big b) { b.a = 9; return 0; }
struct Big idb(struct Big b) { return b; }
struct Big chain(struct Big b) { return idb(b); }
int rec(struct Big b, int n) { if (n == 0) return b.a; return rec(b, n - 1) + 1; }
int main() {
    struct Big b; struct Big c;
    b.a = 1; b.b = 2; b.c = 3;
    c.a = 4; c.b = 5; c.c = 6;
    mut(b);
    int ok = mix(1, b, 1) == 8 && b.a == 1;
    b = chain(c);
    putc(ok && b.b == 5 && rec(b, 3) == 7 ? 'Y' : 'N');
    return 0;
}
V45C
"$IWAC" --bare "$TMP/v45c.c" > "$TMP/v45c.bin"
check_tail "$TMP/v45c.bin" 'Y' "v45: スカラとの混在・複写の独立・return の受け渡し・再帰"
cat > "$TMP/v45d.c" <<'V45D'
struct P { int x; int y; };
typedef struct P (*mk_t)(int, int);
typedef int (*sum_t)(struct P);
typedef struct P (*xf_t)(struct P);
struct P make(int x, int y) { struct P r; r.x = x; r.y = y; return r; }
int sum(struct P p) { return p.x + p.y; }
struct P swap(struct P p) { struct P r; r.x = p.y; r.y = p.x; return r; }
struct P dbl(struct P p) { struct P r; r.x = p.x * 2; r.y = p.y * 2; return r; }
xf_t ops[2] = { swap, dbl };
int main() {
    struct P a; struct P b; mk_t mk; sum_t sm;
    mk = make; sm = sum;
    a = mk(3, 4);
    b = ops[1](a);
    putc(a.x == 3 && sm(a) == 7 && b.x == 6 && b.y == 8 &&
         sm(ops[0](a)) == 7 ? 'Y' : 'N');
    return 0;
}
V45D
"$IWAC" --bare "$TMP/v45d.c" > "$TMP/v45d.bin"
check_tail "$TMP/v45d.bin" 'Y' "v45: 関数ポインタ越しの値渡し・値返し (ICALL の B 方式)"
cat > "$TMP/v45e.c" <<'V45E'
struct P { int x; int y; };
struct In { int a; int b; };
struct Out { struct In in; int tail; int arr[3]; char name[6]; };
struct Bag { struct P pts[2]; int n; };
typedef int (*op_t)(int);
int inc(int n) { return n + 1; }
struct WF { op_t op; int v; };
int main() {
    struct P p = { 3, 4 };
    struct P q = { 5 };
    struct Out o = { { 1, 2 }, 9, { 7, 8 }, "ab" };
    struct Bag b = { { { 1, 2 }, { 3, 4 } }, 2 };
    struct WF w = { inc, 4 };
    struct P r = p;
    int ok = p.x == 3 && p.y == 4 && q.x == 5 && q.y == 0;
    ok = ok && o.in.a == 1 && o.in.b == 2 && o.tail == 9;
    ok = ok && o.arr[0] == 7 && o.arr[1] == 8 && o.arr[2] == 0;
    ok = ok && o.name[0] == 'a' && o.name[1] == 'b' && o.name[2] == 0;
    ok = ok && b.pts[1].x == 3 && b.pts[1].y == 4 && b.n == 2;
    ok = ok && w.op(w.v) == 5 && r.y == 4;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V45E
"$IWAC" --bare "$TMP/v45e.c" > "$TMP/v45e.bin"
check_tail "$TMP/v45e.bin" 'Y' "v45: ローカル初期化子 (入れ子・配列・文字列・0埋め・関数ポインタ)"
check_error 'struct P { int x; }; struct Q { int x; }; int main() { struct P a; struct Q b; a = b; return 0; }' "v45: タグの違う代入"
check_error 'struct P { int x; }; int main() { struct P a; int n; n = a; return 0; }' "v45: 構造体をスカラへ代入"
check_error 'struct P { int x; }; int main() { struct P a; a = 5; return 0; }' "v45: スカラを構造体へ代入"
check_error 'struct P { int x; }; struct Q { int x; }; int sum(struct P p) { return p.x; } int main() { struct Q q; return sum(q); }' "v45: タグの違う引数"
check_error 'struct P { int x; }; int sum(struct P p) { return p.x; } int main() { return sum(5); }' "v45: スカラを構造体の引数に"
check_error 'struct P { int x; }; struct Q { int x; }; struct P f() { struct Q q; return q; } int main() { struct P a; a = f(); return 0; }' "v45: タグの違う return"
check_error 'struct P { int x; }; struct P f() { return 5; } int main() { struct P a; a = f(); return 0; }' "v45: 構造体の関数のスカラ return"
check_error 'struct P { int x; }; struct P g = { 1 }; int main() { return g.x; }' "v45: ファイル範囲の構造体の初期化子"
check_error 'struct P { int x; int y; }; int main() { struct P p = { 1, 2, 3 }; return 0; }' "v45: 初期化子が多すぎる"
check_error 'struct P { int x; }; struct P mk(int x) { struct P r; r.x = x; return r; } int digit(int n) { return n; } int main() { return digit(mk(1)); }' "v45: 式の位置での構造体の戻り値"
# オブジェクト経路: 値渡し・値返しと初期化子でも、リンク結果が
# 一括ビルドと一致し、Asari のオブジェクトが iwac と一致すること
cat > "$TMP/v45obj.c" <<'V45OBJ'
struct P { int x; int y; };
struct P make(int x, int y) { struct P r = { x, y }; return r; }
int sum(struct P p) { return p.x + p.y; }
int main() {
    struct P a;
    a = make(3, 4);
    return sum(a);
}
V45OBJ
cat > "$TMP/v45rt.c" <<'V45RT'
int flushed;
void kosaba_flush() { flushed = 1; }
V45RT
printf 'void kosaba_flush();\n' > "$TMP/v45pre.c"
"$IWAC" --kosaba "$TMP/v45pre.c" "$TMP/v45obj.c" "$TMP/v45rt.c" > "$TMP/v45direct.elf" || fail "v45: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v45pre.c" "$TMP/v45obj.c" > "$TMP/v45obj.eo" || fail "v45: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v45pre.c" "$TMP/v45rt.c" > "$TMP/v45rt.eo" || fail "v45: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v45obj.eo" "$TMP/v45rt.eo" > "$TMP/v45link.elf" || fail "v45: nori でのリンクに失敗"
cmp -s "$TMP/v45direct.elf" "$TMP/v45link.elf" || fail "v45: リンク結果が一括ビルドと違う"
echo "ok: v45: 構造体の値セマンティクス (初期化子つき) のリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v45pre.c" "$TMP/v45obj.c" "$TMP/v45rt.c" > "$TMP/v45.ias" || fail "v45: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v45.ias" > "$TMP/v45asari.eo" || fail "v45: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v45pre.c" "$TMP/v45obj.c" "$TMP/v45rt.c" > "$TMP/v45iwac.eo" || fail "v45: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v45iwac.eo" "$TMP/v45asari.eo" || fail "v45: Asari のオブジェクトが iwac と違う"
echo "ok: v45: Asari のオブジェクトが iwac と一致 (構造体の値セマンティクス)"


# --- v46: 浮動小数点 (double、doc/float.md) ---
# リテラルの変換の正確さ: ビットパターンを16進で出し、
# ホストの strtod と一致する値 (事前に照合済み) と比べる
cat > "$TMP/v46a.c" <<'V46A'
void puthex(long v) {
    int i; int sh; int d;
    for (i = 0; i < 16; i++) {
        sh = 60 - i * 4;
        d = (int)((v >> sh) & 15);
        if (d < 10) putc('0' + d); else putc('a' + d - 10);
    }
    putc(10);
}
long bits_of(double d) {
    double *dp = &d;
    long *bp = (long *)dp;
    return *bp;
}
int main() {
    puthex(bits_of(1.5));
    puthex(bits_of(0.1));
    puthex(bits_of(0.2));
    puthex(bits_of(0.3));
    puthex(bits_of(3.141592653589793));
    puthex(bits_of(1e10));
    puthex(bits_of(1e-10));
    puthex(bits_of(1e308));
    puthex(bits_of(1.7976931348623157e308));
    puthex(bits_of(5e-324));
    puthex(bits_of(2.2250738585072014e-308));
    puthex(bits_of(2.2250738585072011e-308));
    puthex(bits_of(9007199254740993.0));
    puthex(bits_of(9007199254740995.0));
    puthex(bits_of(1e23));
    puthex(bits_of(0.5));
    puthex(bits_of(2.5));
    puthex(bits_of(123456789.123456789));
    puthex(bits_of(1e-5));
    puthex(bits_of(6.62607015e-34));
    puthex(bits_of(4.9406564584124654e-324));
    puthex(bits_of(2.4703282292062327e-324));
    puthex(bits_of(0.30000000000000004));
    puthex(bits_of(1e-310));
    puthex(bits_of(123.456e-7));
    putc('E');
    return 0;
}
V46A
"$IWAC" --bare "$TMP/v46a.c" > "$TMP/v46a.bin"
check_tail "$TMP/v46a.bin" '3ff8000000000000
3fb999999999999a
3fc999999999999a
3fd3333333333333
400921fb54442d18
4202a05f20000000
3ddb7cdfd9d7bdbb
7fe1ccf385ebc8a0
7fefffffffffffff
0000000000000001
0010000000000000
000fffffffffffff
4340000000000000
4340000000000002
44b52d02c7e14af6
3fe0000000000000
4004000000000000
419d6f34547e6b75
3ee4f8b588e368f1
390b860bde023111
0000000000000001
0000000000000000
3fd3333333333334
000012688b70e62b
3ee9e3fe580f5494
E' "v46: リテラルの変換 (境界・subnormal・丸めの tie 含む)"
# 四則・混合演算・キャスト
cat > "$TMP/v46b.c" <<'V46B'
long bits_of(double d) {
    double *dp = &d;
    long *bp = (long *)dp;
    return *bp;
}
int main() {
    double a = 1.5;
    double b = 2.25;
    int ok = bits_of(a + b) == bits_of(3.75);
    ok = ok && bits_of(a - b) == bits_of(-0.75);
    ok = ok && bits_of(a * b) == bits_of(3.375);
    ok = ok && bits_of(b / a) == bits_of(1.5);
    ok = ok && bits_of(1.0 / 3.0) == (((long)0x3FD55555 << 32) | (long)0x55555555);
    ok = ok && bits_of(-a) == bits_of(-1.5);
    ok = ok && bits_of(1 + 0.25) == bits_of(1.25);
    ok = ok && bits_of(10 - 2.5) == bits_of(7.5);
    ok = ok && bits_of(3 * 1.5) == bits_of(4.5);
    ok = ok && bits_of(7.5 / 2) == bits_of(3.75);
    ok = ok && (int)3.99 == 3 && (int)(-3.99) == -3;
    ok = ok && (int32)1e10 == 1410065408;
    ok = ok && (uint64)1e20 == (uint64)-1;
    ok = ok && bits_of((double)(uint64)-1) == ((long)0x43F00000 << 32);
    ok = ok && bits_of((double)-3) == bits_of(-3.0);
    ok = ok && (long)(a + b) == 3;
    ok = ok && bits_of(1.0 / 0.0) == ((long)0x7FF00000 << 32);
    ok = ok && (0.0 / 0.0) != (0.0 / 0.0);
    ok = ok && (int)(0.0 / 0.0) == (int)(((long)0x7FFFFFFF << 32) | (long)0xFFFFFFFF);
    a += 0.5;
    ok = ok && bits_of(a) == bits_of(2.0);
    a *= 3.0;
    a -= 1.0;
    a /= 2.0;
    ok = ok && bits_of(a) == bits_of(2.5);
    putc(ok ? 'Y' : 'N');
    return 0;
}
V46B
"$IWAC" --bare "$TMP/v46b.c" > "$TMP/v46b.bin"
check_tail "$TMP/v46b.bin" 'Y' "v46: 四則・混合演算・複合代入・キャスト・Inf/NaN"
# 比較・条件・ループ
cat > "$TMP/v46c.c" <<'V46C'
int main() {
    double a = 0.0;
    int i = 0;
    int ok = (1.5 < 2.5) && (2.5 > 1.5) && (1.5 <= 1.5) &&
             (1.5 >= 1.5) && (1.5 == 1.5) && (1.5 != 2.5);
    ok = ok && !(1.5 < 1.5) && !(1.5 == 2.5);
    ok = ok && !0.0 && !(!2.5);
    ok = ok && (1.5 && 2.5) && !(1.5 && 0.0) && (0.0 || 2.5);
    while (a < 2.0) {
        a += 0.5;
        i++;
    }
    ok = ok && i == 4 && a == 2.0;
    for (a = 0.0; a < 1.0; a = a + 0.25)
        i++;
    ok = ok && i == 8;
    if (a - 1.0 == 0.0)
        ok = ok && 1;
    else
        ok = 0;
    ok = ok && (1.5 > 1.0 ? 2.5 : 3.5) == 2.5;
    ok = ok && (1.5 < 1.0 ? 2.5 : 3.5) == 3.5;
    ok = ok && (0.0 ? 2.5 : 3.5) == 3.5;
    ok = ok && (1 ? 2.5 : 3) == 2.5;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V46C
"$IWAC" --bare "$TMP/v46c.c" > "$TMP/v46c.bin"
check_tail "$TMP/v46c.bin" 'Y' "v46: 比較・論理・条件式・ループ条件"
# 関数・配列・構造体・関数ポインタ・ポインタ
cat > "$TMP/v46d.c" <<'V46D'
typedef double real;
struct P { char tag; double x; int n; double y; };
typedef double (*binop_t)(double, double);
double op_add(double a, double b) { return a + b; }
double op_mul(double a, double b) { return a * b; }
binop_t ops[2] = { op_add, op_mul };
struct P mk(real x) {
    struct P p;
    p.tag = 'A'; p.x = x; p.n = 7; p.y = x * 2.0;
    return p;
}
double use_struct(struct P p) { return p.x + p.y; }
double globalsum;
real g = 1.5;
double h = 2;
double arr[3];
int main() {
    struct P p;
    double loc[2];
    double d = 6.25;
    double *dp = &d;
    binop_t f = ops[1];
    int ok = g == 1.5 && h == 2.0;
    arr[0] = 1.25; arr[1] = 2.5; arr[2] = arr[0] + arr[1];
    ok = ok && arr[2] == 3.75;
    arr[1]++;
    ++arr[1];
    ok = ok && arr[1] == 4.5;
    loc[0] = 0.5; loc[1] = loc[0] * 4.0;
    ok = ok && loc[1] == 2.0;
    p = mk(1.5);
    ok = ok && p.x == 1.5 && p.y == 3.0 && p.n == 7;
    ok = ok && use_struct(p) == 4.5;
    p.x = p.x + 0.5;
    ok = ok && p.x == 2.0;
    *dp = *dp + 0.75;
    ok = ok && d == 7.0 && *dp == 7.0;
    ok = ok && f(1.5, 4.0) == 6.0 && ops[0](1.5, 4.0) == 5.5;
    globalsum = op_add(arr[2], loc[1]);
    ok = ok && globalsum == 5.75;
    ok = ok && sizeof(double) == 8 && sizeof(struct P) == 32;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V46D
"$IWAC" --bare "$TMP/v46d.c" > "$TMP/v46d.bin"
check_tail "$TMP/v46d.bin" 'Y' "v46: 関数・配列・構造体・関数ポインタ・typedef・初期化子"
check_error 'int main() { double d = 1.5; return (int)(d % 2.0); }' "v46: 浮動小数点の %"
check_error 'int main() { double d = 1.5; return (int)(d & 2.0); }' "v46: 浮動小数点のビット演算"
check_error 'int main() { double d = 1.5; return (int)(d << 1); }' "v46: 浮動小数点のシフト"
check_error 'int main() { double d = 1.5; return (int)(~d); }' "v46: 浮動小数点の ~"
check_error 'int main() { double d = 1.5; switch (d) { case 1: return 1; } return 0; }' "v46: switch の制御式に浮動小数点"
check_error 'int main() { int x = 1; switch (x) { case 1.5: return 1; } return 0; }' "v46: case ラベルに浮動小数点"
check_error 'int a[2] = { 1.5, 2.5 }; int main() { return 0; }' "v46: 整数配列への浮動小数点の初期化子"
check_error 'int main() { double d = .5; return 0; }' "v46: . から始まるリテラル"
check_error 'int main() { char *s = "x"; double d = s + 1.5; return 0; }' "v46: ポインタと浮動小数点の演算"
check_error 'int x = 1.5; int main() { return 0; }' "v46: 整数変数への浮動小数点の初期化子"
# オブジェクト経路: double を含むプログラムでも、リンク結果が
# 一括ビルドと一致し、Asari のオブジェクトが iwac と一致すること
cat > "$TMP/v46obj.c" <<'V46OBJ'
struct P { double x; int n; };
struct P mk(double x) { struct P p; p.x = x * 1.5; p.n = 3; return p; }
double add(double a, double b) { return a + b; }
int main() {
    struct P p = mk(2.0);
    return (int)add(p.x, 1.25);
}
V46OBJ
cat > "$TMP/v46rt.c" <<'V46RT'
void kosaba_flush(void) { }
V46RT
printf 'void kosaba_flush();\n' > "$TMP/v46pre.c"
if [ ! -x "$TMP/nori" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c || fail "v46: nori のホストビルドに失敗"
fi
if [ ! -x "$TMP/asari" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "v46: asari のホストビルドに失敗"
fi
"$IWAC" --kosaba "$TMP/v46pre.c" "$TMP/v46obj.c" "$TMP/v46rt.c" > "$TMP/v46direct.elf" || fail "v46: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v46pre.c" "$TMP/v46obj.c" > "$TMP/v46obj.eo" || fail "v46: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v46pre.c" "$TMP/v46rt.c" > "$TMP/v46rt.eo" || fail "v46: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v46obj.eo" "$TMP/v46rt.eo" > "$TMP/v46link.elf" || fail "v46: nori でのリンクに失敗"
cmp -s "$TMP/v46direct.elf" "$TMP/v46link.elf" || fail "v46: リンク結果が一括ビルドと違う"
echo "ok: v46: double を含むリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v46pre.c" "$TMP/v46obj.c" "$TMP/v46rt.c" > "$TMP/v46.ias" || fail "v46: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v46.ias" > "$TMP/v46asari.eo" || fail "v46: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v46pre.c" "$TMP/v46obj.c" "$TMP/v46rt.c" > "$TMP/v46iwac.eo" || fail "v46: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v46iwac.eo" "$TMP/v46asari.eo" || fail "v46: Asari のオブジェクトが iwac と違う"
echo "ok: v46: Asari のオブジェクトが iwac と一致 (浮動小数点)"

# --- float 段2: 単精度浮動小数点 (案B・完全単精度) と浮動小数点配列初期化子 ---
if [ ! -x "$TMP/nori" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c || fail "float段2: nori のホストビルドに失敗"
fi
if [ ! -x "$TMP/asari" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "float段2: asari のホストビルドに失敗"
fi
cat > "$TMP/f2a.c" <<'F2A'
void puthex8(unsigned int v) {
    char *h = "0123456789abcdef";
    for (int i = 7; i >= 0; i--)
        putc(h[(v >> (i * 4)) & 15]);
    putc(10);
}
unsigned int fbits(float x) {
    union { float f; unsigned int u; } u;
    u.f = x;
    return u.u;
}
int main() {
    puthex8(fbits(0.0f));
    puthex8(fbits(-0.0f));
    puthex8(fbits(1.5f));
    puthex8(fbits(-2.25F));
    puthex8(fbits(0.1f));
    puthex8(fbits(16777216.0f));
    puthex8(fbits(16777217.0f));
    puthex8(fbits(16777217.000000001f));
    puthex8(fbits(1.000000059604644775390625f));
    puthex8(fbits(1.000000059604644775390626f));
    puthex8(fbits(1.401298464324817e-45f));
    puthex8(fbits(7.006492321624085e-46f));
    puthex8(fbits(1.1754943508222875e-38f));
    puthex8(fbits(3.4028234663852886e38f));
    puthex8(fbits(1e39f));
    putc('E');
    return 0;
}
F2A
"$IWAC" --bare "$TMP/f2a.c" > "$TMP/f2a.bin"
check_tail "$TMP/f2a.bin" '00000000
80000000
3fc00000
c0100000
3dcccccd
4b800000
4b800000
4b800001
3f800000
3f800001
00000001
00000000
00800000
7f7fffff
7f800000
E' "float段2: リテラルの直接 binary32 変換 (境界・subnormal・二重丸め回避)"

cat > "$TMP/f2b.c" <<'F2B'
unsigned int fbits(float x) {
    union { float f; unsigned int u; } u;
    u.f = x;
    return u.u;
}
int main() {
    int ok = 1;
    /* FLT_EVAL_METHOD=0: 単精度丸め (16777216.0f + 1.0f == 16777216.0f) */
    float big = 16777216.0f;
    float one = 1.0f;
    if (fbits(big + one) != 0x4b800000u) ok = 0;
    float a = 3.5f;
    float b = 1.25f;
    if (a + b != 4.75f) ok = 0;
    if (a - b != 2.25f) ok = 0;
    if (a * b != 4.375f) ok = 0;
    if (7.0f / 2.0f != 3.5f) ok = 0;
    if (-a != -3.5f) ok = 0;
    /* ++/-- と複合代入 */
    float c = 2.5f;
    if (c++ != 2.5f || c != 3.5f) ok = 0;
    if (++c != 4.5f || c != 4.5f) ok = 0;
    if (c-- != 4.5f || c != 3.5f) ok = 0;
    if (--c != 2.5f || c != 2.5f) ok = 0;
    c += 1.5f; if (c != 4.0f) ok = 0;
    c -= 0.5f; if (c != 3.5f) ok = 0;
    c *= 2.0f; if (c != 7.0f) ok = 0;
    c /= 2.0f; if (c != 3.5f) ok = 0;
    /* 混合演算: float + double → double, float + int → float */
    double d = 1.0;
    if (sizeof(big + one) != 4) ok = 0;
    if (sizeof(big + d) != 8) ok = 0;
    if (sizeof(big + 1) != 4) ok = 0;
    if (big + d != 16777217.0) ok = 0;
    /* 比較・論理・三項・ループ */
    if (!(1.0f < 2.0f && 2.0f > 1.0f && 1.0f <= 1.0f && 2.0f >= 2.0f)) ok = 0;
    if (1.0f == 2.0f || !(1.0f != 2.0f)) ok = 0;
    if (!(-0.0f == 0.0f)) ok = 0;
    float z = 0.0f;
    float nanv = z / z;
    if (nanv == nanv || nanv < 0.0f || nanv > 0.0f || nanv <= 0.0f || nanv >= 0.0f) ok = 0;
    if (!(nanv != nanv)) ok = 0;
    if (!nanv) ok = 0;
    if (z) ok = 0;
    float tern = (a > b) ? 1.5f : 2.5f;
    if (tern != 1.5f) ok = 0;
    /* キャスト (float <-> double <-> int/unsigned/long) */
    if ((int)3.75f != 3 || (int)(-3.75f) != -3) ok = 0;
    unsigned int u32 = 0xb2d05e00u;
    float fu = (float)u32;
    if ((unsigned int)fu != 0xb2d05e00u) ok = 0;
    long lv = -123456L;
    if ((long)(float)lv != -123456L) ok = 0;
    double d2 = (double)1.25f;
    if (d2 != 1.25 || (float)d2 != 1.25f) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
F2B
"$IWAC" --bare "$TMP/f2b.c" > "$TMP/f2b.bin"
check_tail "$TMP/f2b.bin" 'Y' "float段2: 完全単精度演算・混合演算・比較・キャスト・NaN"

cat > "$TMP/f2c.c" <<'F2C'
#include <stdarg.h>
typedef float f32;
struct S { char tag; float val; char end; };
f32 gf = 2.5f;
f32 gfd = 1.25;
f32 gfi = -7;
double gdf = 3.5f;
float addf(float x, float y) { return x + y; }
double sum_va(int n, ...) {
    va_list ap;
    va_start(ap, n);
    double s = 0.0;
    for (int i = 0; i < n; i++)
        s = s + va_arg(ap, double);
    va_end(ap);
    return s;
}
int main() {
    int ok = 1;
    if (sizeof(float) != 4 || sizeof(1.0f) != 4 || sizeof(1.0) != 8) ok = 0;
    if (sizeof(struct S) != 12) ok = 0;
    struct S st;
    st.tag = 1; st.val = 4.25f; st.end = 2;
    if ((char *)&st.val - (char *)&st != 4) ok = 0;
    if (st.val != 4.25f) ok = 0;
    st.val += 1.75f;
    if (st.val != 6.0f) ok = 0;
    if (gf != 2.5f || gfd != 1.25f || gfi != -7.0f || gdf != 3.5) ok = 0;
    float (*fp)(float, float) = addf;
    if (fp(1.25f, 2.5f) != 3.75f) ok = 0;
    /* 可変長引数での float → double 昇格 (printf("%f", f) の土台) */
    float v1 = 1.5f;
    float v2 = 2.25f;
    if (sum_va(2, v1, v2) != 3.75) ok = 0;
    /* ポインタ加算と非葉間接参照 *(p + i) */
    float arr[3];
    arr[0] = 10.0f; arr[1] = 20.0f; arr[2] = 30.0f;
    float *p = arr;
    if (*(p + 2) != 30.0f) ok = 0;
    *(p + 1) = 25.5f;
    if (arr[1] != 25.5f) ok = 0;
    arr[0]++;
    if (arr[0] != 11.0f) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
F2C
"$IWAC" --bare -I libc "$TMP/f2c.c" > "$TMP/f2c.bin"
check_tail "$TMP/f2c.bin" 'Y' "float段2: 構造体配置・ポインタ・関数・varargs昇格・初期化子"

cat > "$TMP/f2d.c" <<'F2D'
unsigned int fbits(float x) {
    union { float f; unsigned int u; } u;
    u.f = x;
    return u.u;
}
float g1[] = { 1.5f, -2.25f, 0, 3.5, -0.0f };
float g2[2][2] = { { 1.0f, 2.0f }, { -3.0f, 4.5f } };
double gd[] = { 1.5, -2.25, 0, 3.5f };
int main() {
    static float s1[] = { 0.5f, -1.25f };
    float loc[] = { -1.0f, 2.5f, 7 };
    double ld[] = { 0.25, -4.0 };
    int ok = 1;
    if (sizeof(g1) != 20) ok = 0;
    if (g1[0] != 1.5f || g1[1] != -2.25f || g1[2] != 0.0f || g1[3] != 3.5f) ok = 0;
    if (fbits(g1[4]) != 0x80000000u) ok = 0;
    if (g2[0][0] != 1.0f || g2[0][1] != 2.0f || g2[1][0] != -3.0f || g2[1][1] != 4.5f) ok = 0;
    if (gd[0] != 1.5 || gd[1] != -2.25 || gd[2] != 0.0 || gd[3] != 3.5) ok = 0;
    if (s1[0] != 0.5f || s1[1] != -1.25f) ok = 0;
    if (loc[0] != -1.0f || loc[1] != 2.5f || loc[2] != 7.0f) ok = 0;
    if (ld[0] != 0.25 || ld[1] != -4.0) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
F2D
"$IWAC" --bare "$TMP/f2d.c" > "$TMP/f2d.bin"
check_tail "$TMP/f2d.bin" 'Y' "float段2: float/double 配列初期化子 (大域・2次元・static・ローカル)"

check_error 'int main() { float f = 1.5f; return (int)(f % 2.0f); }' "float段2: float の %"
check_error 'int main() { float f = 1.5f; return (int)(f & 2.0f); }' "float段2: float のビット演算"
check_error 'int main() { float f = 1.5f; return (int)(f << 1); }' "float段2: float のシフト"
check_error 'int main() { float f = 1.5f; return (int)(~f); }' "float段2: float の ~"
check_error 'int main() { float f = 1.5f; switch (f) { case 1: return 1; } return 0; }' "float段2: switch に float"
check_error 'int main() { int x = 1; switch (x) { case 1.5f: return 1; } return 0; }' "float段2: case に float"
check_error 'int a[2] = { 1.5f, 2.5f }; int main() { return 0; }' "float段2: 整数配列への float 初期化子"
check_error 'int x = 1.5f; int main() { return 0; }' "float段2: 整数変数への float 初期化子"

# 単精度 19 命令全部を網羅する RISC-V / Arm64 両対応の nori + asari バイト一致検証
cat > "$TMP/f2ops.c" <<'F2OPS'
float tbl[4] = { 1.5f, -2.5f, 3.0f, 0.25f };
float calc(float a, float b, double d, long l, unsigned long ul) {
    float x = a + b;
    x = x - b;
    x = x * a;
    x = x / b;
    x = -x;
    float y = (float)l + (float)ul + (float)d;
    double z = (double)x + d;
    long il = (long)x;
    unsigned long iul = (unsigned long)y;
    int cmp = (x == y) + (x < y) + (x <= y);
    tbl[0] += x;
    return (float)z + (float)il + (float)iul + (float)cmp + tbl[0];
}
int main() {
    return (int)calc(1.5f, 2.5f, 3.5, -4L, 5UL);
}
F2OPS
printf 'void kosaba_flush();\n' > "$TMP/f2pre.c"
printf 'void kosaba_flush() {}\n' > "$TMP/f2rt.c"
"$IWAC" --kosaba "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2rv_dir.elf" || fail "float段2: RV 一括に失敗"
"$IWAC" --kosaba --elf "$TMP/f2pre.c" "$TMP/f2ops.c" > "$TMP/f2rv_o.eo" || fail "float段2: RV .eo に失敗"
"$IWAC" --kosaba --elf "$TMP/f2pre.c" "$TMP/f2rt.c" > "$TMP/f2rv_rt.eo" || fail "float段2: RV rt .eo に失敗"
"$TMP/nori" "$TMP/f2rv_o.eo" "$TMP/f2rv_rt.eo" > "$TMP/f2rv_lnk.elf" || fail "float段2: RV nori に失敗"
cmp -s "$TMP/f2rv_dir.elf" "$TMP/f2rv_lnk.elf" || fail "float段2: RV リンクが一括と不一致"
"$IWAC" --kosaba --asari "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2rv.ias" || fail "float段2: RV .ias に失敗"
"$TMP/asari" "$TMP/f2rv.ias" > "$TMP/f2rv_asari.eo" || fail "float段2: RV asari に失敗"
"$IWAC" --kosaba --elf "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2rv_iwac.eo" || fail "float段2: RV .eo(一括)に失敗"
cmp -s "$TMP/f2rv_iwac.eo" "$TMP/f2rv_asari.eo" || fail "float段2: RV Asari が iwac と不一致"
"$IWAC" --arch arm64 "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2a64_dir.elf" || fail "float段2: Arm64 一括に失敗"
"$IWAC" --arch arm64 --elf "$TMP/f2pre.c" "$TMP/f2ops.c" > "$TMP/f2a64_o.eo" || fail "float段2: Arm64 .eo に失敗"
"$IWAC" --arch arm64 --elf "$TMP/f2pre.c" "$TMP/f2rt.c" > "$TMP/f2a64_rt.eo" || fail "float段2: Arm64 rt .eo に失敗"
"$TMP/nori" "$TMP/f2a64_o.eo" "$TMP/f2a64_rt.eo" > "$TMP/f2a64_lnk.elf" || fail "float段2: Arm64 nori に失敗"
cmp -s "$TMP/f2a64_dir.elf" "$TMP/f2a64_lnk.elf" || fail "float段2: Arm64 リンクが一括と不一致"
"$IWAC" --arch arm64 --asari "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2a64.ias" || fail "float段2: Arm64 .ias に失敗"
"$TMP/asari" "$TMP/f2a64.ias" > "$TMP/f2a64_asari.eo" || fail "float段2: Arm64 asari に失敗"
"$IWAC" --arch arm64 --elf "$TMP/f2pre.c" "$TMP/f2ops.c" "$TMP/f2rt.c" > "$TMP/f2a64_iwac.eo" || fail "float段2: Arm64 .eo(一括)に失敗"
cmp -s "$TMP/f2a64_iwac.eo" "$TMP/f2a64_asari.eo" || fail "float段2: Arm64 Asari が iwac と不一致"
echo "ok: float段2: 単精度19命令の RISC-V / Arm64 双方で nori・Asari がバイト一致"

# --- float 最適化: FP レジスタ割り当て・行き先指定・直接ロード ---
# 根拠仕様: RISC-V ISA v20191213 §11/§12 (§12.2 NaN-boxing),
# RISC-V psABI §2.1 (ft0..ft7, fs0..fs7), AAPCS64 §6.1.2 (v0..v7, d8..d15),
# C17 N2176 §6.3.1.8 (通常算術変換)・§6.5.16.2 (複合代入)
if [ ! -x "$TMP/nori" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c || fail "float最適化: nori のホストビルドに失敗"
fi
if [ ! -x "$TMP/asari" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "float最適化: asari のホストビルドに失敗"
fi
cat > "$TMP/fopt.c" <<'FOPT'
struct Pair { int a; int b; };
float arr_v[64];
float arr_d[64];

/* callee-saved fs0..fs7 (全 8 本) を上書きする被呼び関数 (RISC-V §12.2 / AAPCS64 §6.1.2) */
float clobber_fs(float x, double y) {
    float f0 = x + 1.0f;
    float f1 = x + 2.0f;
    float f2 = x + 3.0f;
    float f3 = x + 4.0f;
    double d4 = y + 5.0;
    double d5 = y + 6.0;
    double d6 = y + 7.0;
    double d7 = y + 8.0;
    for (int i = 0; i < 4; i++) {
        f0 += 0.25f; f1 += 0.25f; f2 += 0.25f; f3 += 0.25f;
        d4 += 0.5;   d5 += 0.5;   d6 += 0.5;   d7 += 0.5;
    }
    return f0 + f1 + f2 + f3 + (float)(d4 + d5 + d6 + d7);
}

/* B 方式 (構造体引数あり) での float / double 引数受け取りと fs 割り当て */
float bmode_fp(struct Pair p, float f, double d) {
    float acc = f;
    for (int i = 0; i < p.a; i++)
        acc += (float)d + (float)p.b;
    return acc;
}

/* tau ループ相当の積和 (直接ロード + fs0 累算 + 歩くポインタ) */
float dot_tau(float *vp, float *dp, int n) {
    float acc = 0.0f;
    for (int j = 0; j < n; j++) {
        acc += vp[j * 2] * dp[j * 2];
    }
    return acc;
}

int main() {
    int ok = 1;
    /* 1. 全 8 本の callee-saved FP (float/double 混在) が関数呼び出しを跨いで保持される */
    float s0 = 1.5f, s1 = -2.25f, s2 = 3.75f, s3 = 4.5f;
    double s4 = 10.125, s5 = -20.25, s6 = 30.5, s7 = 40.75;
    for (int i = 0; i < 2; i++) {
        s0 += 0.5f; s1 += 0.5f; s2 += 0.5f; s3 += 0.5f;
        s4 += 0.25; s5 += 0.25; s6 += 0.25; s7 += 0.25;
    }
    float cr = clobber_fs(1.0f, 2.0);
    /* clobber_fs(1,2): f0..3 = (2+1)+(3+1)+(4+1)+(5+1)=18, d4..7 = (7+2)+(8+2)+(9+2)+(10+2)=42 -> 60 */
    if (cr != 60.0f) ok = 0;
    if (s0 != 2.5f || s1 != -1.25f || s2 != 4.75f || s3 != 5.5f) ok = 0;
    if (s4 != 10.625 || s5 != -19.75 || s6 != 31.0 || s7 != 41.25) ok = 0;

    /* 2. 右偏りの深い式木 (深さ > 7 でスタック退避フォールバックが正しく働く) */
    float a = 1.0f, b = 2.0f, c = 3.0f, d = 4.0f;
    float e = 5.0f, f = 6.0f, g = 7.0f, h = 8.0f, q = 9.0f;
    float deep = (a + 0.0f) + ((b + 0.0f) + ((c + 0.0f) + ((d + 0.0f) +
                 ((e + 0.0f) + ((f + 0.0f) + ((g + 0.0f) + ((h + 0.0f) + (q + 0.0f))))))));
    if (deep != 45.0f) ok = 0;

    /* 3. 副作用・呼び出し・FP添字を含む式 (fs* やスクラッチ f0..f7 が壊れない) */
    for (int i = 0; i < 32; i++) {
        arr_v[i] = (float)i * 0.5f;
        arr_d[i] = (float)(i + 1) * 0.25f;
    }
    float side = 10.0f;
    float side_res = side + (side = 2.5f);
    if (side != 2.5f || side_res != 12.5f) ok = 0;
    float idx_fp = arr_v[(int)(1.5f + 2.5f)] * arr_d[(int)(0.5f + 1.5f)];
    /* arr_v[4]=2.0, arr_d[2]=0.75 -> 1.5 */
    if (idx_fp != 1.5f) ok = 0;
    float incv = 3.5f;
    if (incv++ != 3.5f || incv != 4.5f) ok = 0;
    if (++incv != 5.5f || --incv != 4.5f || incv-- != 4.5f || incv != 3.5f) ok = 0;
    float aexp = (incv = 7.25f);
    if (aexp != 7.25f || incv != 7.25f) ok = 0;

    /* 4. B 方式引数と tau ループ積和 */
    struct Pair pr; pr.a = 4; pr.b = 2;
    if (bmode_fp(pr, 1.5f, 0.5) != 11.5f) ok = 0;
    float dot = dot_tau(arr_v, arr_d, 8);
    /* sum_{j=0..7} (2j*0.5) * ((2j+1)*0.25) = 0.25 * sum_{j=0..7} j*(2j+1)
       = 0.25 * (2*140 + 28) = 0.25 * 308 = 77.0 */
    if (dot != 77.0f) ok = 0;

    putc(ok ? 'Y' : 'N');
    return 0;
}
FOPT
"$IWAC" --bare "$TMP/fopt.c" > "$TMP/fopt.bin" || fail "float最適化: fopt.c のコンパイルに失敗"
check_tail "$TMP/fopt.bin" 'Y' "float最適化: fs0..fs7退避・深い式木・副作用・B方式・tau積和"

# コード生成品質チェック + RISC-V / Arm64 両方での Asari バイト一致 (fs0..fs7 -> d8..d15 写像含む)
"$IWAC" --kosaba --asari "$TMP/fopt.c" > "$TMP/fopt_rv.ias" || fail "float最適化: RV .ias 失敗"
"$TMP/asari" "$TMP/fopt_rv.ias" > "$TMP/fopt_rv_a.eo" || fail "float最適化: RV asari 失敗"
"$IWAC" --kosaba --elf "$TMP/fopt.c" > "$TMP/fopt_rv_i.eo" || fail "float最適化: RV .eo 失敗"
cmp -s "$TMP/fopt_rv_i.eo" "$TMP/fopt_rv_a.eo" || fail "float最適化: RV Asari 不一致"
"$IWAC" --arch arm64 --asari "$TMP/fopt.c" > "$TMP/fopt_a64.ias" || fail "float最適化: Arm64 .ias 失敗"
"$TMP/asari" "$TMP/fopt_a64.ias" > "$TMP/fopt_a64_a.eo" || fail "float最適化: Arm64 asari 失敗"
"$IWAC" --arch arm64 --elf "$TMP/fopt.c" > "$TMP/fopt_a64_i.eo" || fail "float最適化: Arm64 .eo 失敗"
cmp -s "$TMP/fopt_a64_i.eo" "$TMP/fopt_a64_a.eo" || fail "float最適化: Arm64 Asari 不一致"
python3 - "$TMP/fopt_rv.ias" <<'PY' || fail "float最適化: dot_tau の生成コード条件を満たさない"
import sys
lines = open(sys.argv[1]).read().splitlines()
insts = [l for l in lines if l.startswith("i ")]
meta = [l for l in lines if l.startswith("func dot_tau ")]
assert meta, "dot_tau not found"
_, _, start, cnt = meta[0].split()
body = insts[int(start):int(start)+int(cnt)]
assert any(("fadd.s 8 8 " in l) or ("fmadd.s 8 " in l) for l in body), "fs0 accumulator not used"
assert not any(" fsw " in l for l in body), "unexpected fsw inside dot_tau"
PY
echo "ok: float最適化: dot_tau の直接ロード・fs0累算・RV/Arm64 Asari バイト一致 (fs0..fs7 ↔ d8..d15)"

# --- float FMA: 積和融合 (RV64FD §11.6/§12.5・ARMv8-A C7.2・C17 §6.5 ¶8) ---
cat > "$TMP/ffma.c" <<'FFMA'
float dot_fma(float *vp, float *dp, int n) {
    float acc = 0.0f;
    for (int i = 0; i < n; i++)
        acc += vp[i] * dp[i];
    return acc;
}

float all_s(float a, float b, float c) {
    float r1 = c + a * b;       /* fmadd.s:  +(a*b)+c */
    float r2 = a * b - c;       /* fmsub.s:  +(a*b)-c */
    float r3 = c - a * b;       /* fnmsub.s: -(a*b)+c */
    float r4 = -(a * b) - c;    /* fnmadd.s: -(a*b)-c */
    float r5 = -(a * b + c);    /* fnmadd.s */
    float r6 = -(c - a * b);    /* fmsub.s */
    float r7 = -(a * b - c);    /* fnmsub.s */
    float r8 = a * b + c * c;   /* fmul.s + fmadd.s */
    return r1 + r2 + r3 + r4 + r5 + r6 + r7 + r8;
}

double all_d(double a, double b, double c) {
    double r1 = c + a * b;      /* fmadd.d */
    double r2 = a * b - c;      /* fmsub.d */
    double r3 = c - a * b;      /* fnmsub.d */
    double r4 = -(a * b) - c;   /* fnmadd.d */
    return r1 * 1.0 + r2 * 2.0 + r3 * 4.0 + r4 * 8.0;
}

int main() {
    int ok = 1;
    /* 1. 単一丸めの実証 (IEEE 754-2019 §5.4.1 / RISC-V §11.6):
     * (1 + 2^-12)*(1 - 2^-12) - 1 = -2^-24 (非 FMA は 0.0f に丸まる) */
    float ef = 1.0f / 4096.0f;
    float pf = 1.0f + ef;
    float qf = 1.0f - ef;
    if (!(pf * qf - 1.0f < 0.0f)) ok = 0;
    if (!(1.0f - pf * qf > 0.0f)) ok = 0;

    double ed = 1.0 / 67108864.0; /* 2^-26 */
    double pd = 1.0 + ed;
    double qd = 1.0 - ed;
    if (!(pd * qd - 1.0 < 0.0)) ok = 0;
    if (!(1.0 - pd * qd > 0.0)) ok = 0;

    /* 2. 4 符号パターン (単精度・倍精度) */
    if (all_s(2.0f, 3.0f, 5.0f) != 20.0f) ok = 0;
    /* a=2,b=3,c=5 -> r1=11, r2=1, r3=-1, r4=-11 -> 11 + 2 - 4 - 88 = -79 */
    if (all_d(2.0, 3.0, 5.0) != -79.0) ok = 0;

    /* 3. dot_fma 3 命令 MAC */
    float v[4]; float d[4];
    v[0] = 1.0f; v[1] = 2.0f; v[2] = 3.0f; v[3] = 4.0f;
    d[0] = 10.0f; d[1] = 20.0f; d[2] = 30.0f; d[3] = 40.0f;
    if (dot_fma(v, d, 4) != 300.0f) ok = 0;

    /* 4. 副作用を含む式は融合せず評価順を守る */
    float sv = 10.0f;
    float sr = sv + (sv = 3.0f) * 2.0f;
    if (sv != 3.0f || sr != 16.0f) ok = 0;

    putc(ok ? 'Y' : 'N');
    return 0;
}
FFMA
"$IWAC" --bare "$TMP/ffma.c" > "$TMP/ffma.bin" || fail "float FMA: ffma.c のコンパイルに失敗"
check_tail "$TMP/ffma.bin" 'Y' "float FMA: 全8命令・単一丸め・dot_fma・副作用保護"
"$IWAC" --kosaba --asari "$TMP/ffma.c" > "$TMP/ffma_rv.ias" || fail "float FMA: RV .ias 失敗"
"$TMP/asari" "$TMP/ffma_rv.ias" > "$TMP/ffma_rv_a.eo" || fail "float FMA: RV asari 失敗"
"$IWAC" --kosaba --elf "$TMP/ffma.c" > "$TMP/ffma_rv_i.eo" || fail "float FMA: RV .eo 失敗"
cmp -s "$TMP/ffma_rv_i.eo" "$TMP/ffma_rv_a.eo" || fail "float FMA: RV Asari 不一致"
"$IWAC" --arch arm64 --asari "$TMP/ffma.c" > "$TMP/ffma_a64.ias" || fail "float FMA: Arm64 .ias 失敗"
"$TMP/asari" "$TMP/ffma_a64.ias" > "$TMP/ffma_a64_a.eo" || fail "float FMA: Arm64 asari 失敗"
"$IWAC" --arch arm64 --elf "$TMP/ffma.c" > "$TMP/ffma_a64_i.eo" || fail "float FMA: Arm64 .eo 失敗"
cmp -s "$TMP/ffma_a64_i.eo" "$TMP/ffma_a64_a.eo" || fail "float FMA: Arm64 Asari 不一致"
python3 - "$TMP/ffma_rv.ias" <<'PY' || fail "float FMA: 期待する全 8 FMA 命令が生成されていない"
import sys
txt = open(sys.argv[1]).read()
for op in ["fmadd.s", "fmsub.s", "fnmsub.s", "fnmadd.s",
           "fmadd.d", "fmsub.d", "fnmsub.d", "fnmadd.d"]:
    assert f"\ni {op} " in txt, f"missing {op}"
lines = txt.splitlines()
insts = [l for l in lines if l.startswith("i ")]
meta = [l for l in lines if l.startswith("func dot_fma ")]
_, _, start, cnt = meta[0].split()
body = insts[int(start):int(start)+int(cnt)]
assert any("fmadd.s 8 " in l for l in body), "dot_fma missing fmadd.s on fs0"
assert not any("fmul.s " in l for l in body), "dot_fma still emitted fmul.s"
PY
echo "ok: float FMA: 全8命令生成・単一丸め実証・dot_fma 3命令MAC・RV/Arm64 Asari バイト一致"

# --- float インライン化: FP スカラー/ポインタ関数のインライン展開 (03-geninl.c) ---
cat > "$TMP/finl.c" <<'FINL'
static float fma_step(float a, float b, float c) {
    return a * b + c;
}

static double dscale(double x, double k) {
    double t = x * k;
    return t + 0.5;
}

static double dchain(double a, double b) {
    return dscale(a + 1.0, b);
}

/* MP3 段4 idct3 相当: float スカラー引数 + float* 出力ポインタ */
static void idct3_f(float x0, float x1, float x2, float *dst) {
    float m1 = x1 * 0.5f;
    float a1 = x0 - x2 * 0.5f;
    dst[1] = x0 + x2;
    dst[0] = a1 + m1;
    dst[2] = a1 - m1;
}

int main(void) {
    int ok = 1;
    float acc = 0.0f;
    for (int i = 1; i <= 4; i++)
        acc = fma_step((float)i, 2.0f, acc);
    /* 2 + 4 + 6 + 8 = 20 */
    if (acc != 20.0f) ok = 0;
    /* int -> float 引数変換と入れ子インライン展開 */
    if (fma_step(3, 4, 5.5f) != 17.5f) ok = 0;
    /* dchain(2.0, 3.0) = (2+1)*3 + 0.5 = 9.5 */
    if (dchain(2.0, 3.0) != 9.5) ok = 0;

    float out[3];
    for (int k = 0; k < 2; k++)
        idct3_f(4.0f, 2.0f, 2.0f, out);
    /* a1 = 4 - 1 = 3, m1 = 1 -> dst = {4, 6, 2} */
    if (out[0] != 4.0f || out[1] != 6.0f || out[2] != 2.0f) ok = 0;

    putc(ok ? 'Y' : 'N');
    return 0;
}
FINL
"$IWAC" --bare "$TMP/finl.c" > "$TMP/finl.bin" || fail "floatインライン: finl.c のコンパイルに失敗"
check_tail "$TMP/finl.bin" 'Y' "floatインライン: float/double/float* 関数の展開と入れ子展開"
"$IWAC" --kosaba --asari "$TMP/finl.c" > "$TMP/finl_rv.ias" || fail "floatインライン: RV .ias 失敗"
"$TMP/asari" "$TMP/finl_rv.ias" > "$TMP/finl_rv_a.eo" || fail "floatインライン: RV asari 失敗"
"$IWAC" --kosaba --elf "$TMP/finl.c" > "$TMP/finl_rv_i.eo" || fail "floatインライン: RV .eo 失敗"
cmp -s "$TMP/finl_rv_i.eo" "$TMP/finl_rv_a.eo" || fail "floatインライン: RV Asari 不一致"
"$IWAC" --arch arm64 --asari "$TMP/finl.c" > "$TMP/finl_a64.ias" || fail "floatインライン: Arm64 .ias 失敗"
"$TMP/asari" "$TMP/finl_a64.ias" > "$TMP/finl_a64_a.eo" || fail "floatインライン: Arm64 asari 失敗"
"$IWAC" --arch arm64 --elf "$TMP/finl.c" > "$TMP/finl_a64_i.eo" || fail "floatインライン: Arm64 .eo 失敗"
cmp -s "$TMP/finl_a64_i.eo" "$TMP/finl_a64_a.eo" || fail "floatインライン: Arm64 Asari 不一致"
python3 - "$TMP/finl_rv.ias" <<'PY' || fail "floatインライン: main 内に未展開の jal が残っている"
import sys
txt = open(sys.argv[1]).read()
lines = txt.splitlines()
meta = [l for l in lines if l.startswith("func main ")]
assert meta, "main not found"
_, _, start, cnt = meta[0].split()
s, e = int(start), int(start) + int(cnt)
calls = [l for l in lines if l.startswith("call ")]
for c in calls:
    parts = c.split()
    pos = int(parts[1])
    target = parts[2]
    if s <= pos < e:
        assert target not in ("fma_step", "dscale", "dchain", "idct3_f"), f"not inlined: {target}"
PY
echo "ok: floatインライン: fma_step・dchain・idct3_f の展開と RV/Arm64 Asari 一致"

# --- v47: enum と union (doc/enum-union.md) ---
cat > "$TMP/v47a.c" <<'V47A'
enum Color { RED, GREEN, BLUE };
enum { BUFSZ = 16 };
enum Val { A = 5, B, C = 20, D, NEG = -3, BIG = 1 << 10, FROMB = B + 2 };
int g = BLUE;
int table[3] = { RED, GREEN, BLUE };
char buf[BUFSZ];
int main() {
    int ok = 1;
    if (RED != 0 || GREEN != 1 || BLUE != 2) ok = 0;
    if (A != 5 || B != 6 || C != 20 || D != 21) ok = 0;
    if (NEG != -3 || NEG + 3 != 0) ok = 0;
    if (BIG != 1024 || FROMB != 8) ok = 0;
    if (g != 2 || table[0] != 0 || table[1] != 1 || table[2] != 2) ok = 0;
    buf[BUFSZ - 1] = 'Z';
    if (buf[15] != 'Z') ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47A
"$IWAC" --bare "$TMP/v47a.c" > "$TMP/v47a.bin"
check_tail "$TMP/v47a.bin" 'Y' "v47: enum の値・自動増加・定数式・初期化子・大きさ"
cat > "$TMP/v47b.c" <<'V47B'
enum Color { RED, GREEN, BLUE };
typedef enum Color Color;
enum Color pick(int i) { if (i == 0) return RED; return BLUE; }
int main() {
    int ok = 1;
    Color c = pick(1);
    if (c != BLUE) ok = 0;
    switch (c) { case RED: ok = 0; break; case BLUE: break; default: ok = 0; }
    if (sizeof(enum Color) != 4) ok = 0;
    int cnt = 0;
    for (Color k = RED; k <= BLUE; k++) cnt++;
    if (cnt != 3) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47B
"$IWAC" --bare "$TMP/v47b.c" > "$TMP/v47b.bin"
check_tail "$TMP/v47b.bin" 'Y' "v47: enum の型・関数・switch・sizeof・typedef"
cat > "$TMP/v47c.c" <<'V47C'
enum Neg { NG = -3 };
int main() {
    int ok = 1;
    switch (NG) { case -3: break; default: ok = 0; }
    int x = NG;
    if (x != -3) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47C
"$IWAC" --bare "$TMP/v47c.c" > "$TMP/v47c.bin"
check_tail "$TMP/v47c.bin" 'Y' "v47: 負の列挙子 (case ラベルと初期化)"
cat > "$TMP/v47d.c" <<'V47D'
union U { int i; char c[8]; double d; };
union W { char c[12]; int i; };
union U pass(union U u) { return u; }
int main() {
    int ok = 1;
    if (sizeof(union U) != 8) ok = 0;
    if (sizeof(union W) != 12) ok = 0;
    union U u;
    u.i = 65;
    if (u.c[0] != 'A' || u.i != 65) ok = 0;
    u.d = 1.5;
    if (u.d != 1.5) ok = 0;
    union U u2 = { 42 };
    if (u2.i != 42) ok = 0;
    union U u3;
    u3 = pass(u2);
    if (u3.i != 42) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47D
"$IWAC" --bare "$TMP/v47d.c" > "$TMP/v47d.bin"
check_tail "$TMP/v47d.bin" 'Y' "v47: union の大きさ・読み替え・初期化子・値渡し"
cat > "$TMP/v47e.c" <<'V47E'
union U { int i; char c[8]; };
struct S { int tag; union U val; };
union V { struct S s; long l; };
typedef union U Num;
enum Color { RED, GREEN, BLUE };
enum Color palette[2] = { RED, BLUE };
struct Item { enum Color col; Num num; };
int main() {
    int ok = 1;
    struct S s;
    s.tag = 7;
    s.val.i = 99;
    if (s.tag != 7 || s.val.i != 99 || s.val.c[0] != 'c') ok = 0;
    union V v;
    v.l = 1234;
    if (v.l != 1234) ok = 0;
    v.s.tag = 5;
    if (v.s.tag != 5) ok = 0;
    union U arr[3];
    arr[1].i = 77;
    if (arr[1].i != 77 || arr[1].c[0] != 'M') ok = 0;
    struct Item it;
    it.col = BLUE;
    it.num.i = 66;
    if (it.col != 2 || it.num.c[0] != 'B') ok = 0;
    if (palette[0] != RED || palette[1] != BLUE) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47E
"$IWAC" --bare "$TMP/v47e.c" > "$TMP/v47e.bin"
check_tail "$TMP/v47e.bin" 'Y' "v47: union と構造体の入れ子・配列・typedef"
cat > "$TMP/v47f.c" <<'V47F'
enum E { A, B };
enum E { A, B };
union U { int i; };
union U { int i; };
int main() {
    int ok = 1;
    if (A != 0 || B != 1) ok = 0;
    union U u;
    u.i = 3;
    if (u.i != 3) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V47F
"$IWAC" --bare "$TMP/v47f.c" > "$TMP/v47f.bin"
check_tail "$TMP/v47f.bin" 'Y' "v47: 同じ構成の再定義は受け付ける"
check_error 'enum E { A }; int main() { return B; }' "v47: 未定義の列挙子"
check_error 'enum E { A = 1 << 31 }; int main() { return 0; }' "v47: 列挙子の値が大きすぎる"
check_error 'enum E { A = 1 }; enum F { A = 2 }; int main() { return 0; }' "v47: 列挙子の同名・別値"
check_error 'int main() { enum E { A }; return 0; }' "v47: enum の定義が関数の中"
check_error 'enum E { A, B }; enum E { A, C }; int main() { return 0; }' "v47: enum の再定義が違う構成"
check_error 'enum E { A }; int main() { A = 3; return 0; }' "v47: 列挙子への代入"
check_error 'enum E { A }; int main() { int A; return 0; }' "v47: 列挙子と同名の変数"
check_error 'union U { int i; }; int main() { struct U x; return x.i; }' "v47: union のタグを struct で使う"
check_error 'struct S { int i; }; int main() { union S x; return x.i; }' "v47: struct のタグを union で使う"
check_error 'union U { int i; char c; }; int main() { union U u = { 1, 2 }; return 0; }' "v47: union の初期化子が2つ"
check_error 'struct P { int i; }; enum P { A }; int main() { return 0; }' "v47: enum と構造体のタグの衝突"
check_error 'int main() { union U { int i; }; return 0; }' "v47: union の定義が関数の中"
# オブジェクト経路: enum / union を含むプログラムでも、リンク結果が
# 一括ビルドと一致し、Asari のオブジェクトが iwac と一致すること
cat > "$TMP/v47obj.c" <<'V47OBJ'
enum Color { RED, GREEN, BLUE };
union U { int i; char c[8]; };
struct Item { enum Color col; union U val; };
struct Item mk(int i) { struct Item it; it.col = BLUE; it.val.i = i; return it; }
int main() {
    struct Item it = mk(65);
    return it.val.c[0] + it.col;
}
V47OBJ
cat > "$TMP/v47rt.c" <<'V47RT'
void kosaba_flush(void) { }
V47RT
printf 'void kosaba_flush();\n' > "$TMP/v47pre.c"
"$IWAC" --kosaba "$TMP/v47pre.c" "$TMP/v47obj.c" "$TMP/v47rt.c" > "$TMP/v47direct.elf" || fail "v47: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v47pre.c" "$TMP/v47obj.c" > "$TMP/v47obj.eo" || fail "v47: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v47pre.c" "$TMP/v47rt.c" > "$TMP/v47rt.eo" || fail "v47: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v47obj.eo" "$TMP/v47rt.eo" > "$TMP/v47link.elf" || fail "v47: nori でのリンクに失敗"
cmp -s "$TMP/v47direct.elf" "$TMP/v47link.elf" || fail "v47: リンク結果が一括ビルドと違う"
echo "ok: v47: enum / union を含むリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v47pre.c" "$TMP/v47obj.c" "$TMP/v47rt.c" > "$TMP/v47.ias" || fail "v47: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v47.ias" > "$TMP/v47asari.eo" || fail "v47: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v47pre.c" "$TMP/v47obj.c" "$TMP/v47rt.c" > "$TMP/v47iwac.eo" || fail "v47: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v47iwac.eo" "$TMP/v47asari.eo" || fail "v47: Asari のオブジェクトが iwac と違う"
echo "ok: v47: Asari のオブジェクトが iwac と一致 (enum / union)"

# --- v48: do-while と sizeof(式) (doc/dowhile-sizeof.md) ---
cat > "$TMP/v48a.c" <<'V48A'
int main() {
    int ok = 1;
    int i = 0;
    int n = 0;
    do { n++; } while (n < 5);
    if (n != 5) ok = 0;
    do { i++; } while (i < 0);
    if (i != 1) ok = 0;
    i = 0;
    do i++; while (i < 3);
    if (i != 3) ok = 0;
    i = 0;
    do { i++; if (i == 4) break; } while (1);
    if (i != 4) ok = 0;
    i = 0; n = 0;
    do { i++; if (i % 2) continue; n++; } while (i < 10);
    if (n != 5) ok = 0;
    i = 0; n = 0;
    do { int j = 0; do { j++; n++; } while (j < 3); i++; } while (i < 2);
    if (n != 6) ok = 0;
    i = 0; n = 0;
    while (i < 3) { do { n++; } while (n % 2); i++; }
    if (n != 6) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V48A
"$IWAC" --bare "$TMP/v48a.c" > "$TMP/v48a.bin"
check_tail "$TMP/v48a.bin" 'Y' "v48: do-while (最低1回・break・continue・入れ子)"
cat > "$TMP/v48b.c" <<'V48B'
struct Point { int32 x; int32 y; };
struct Big { char c; int v; char buf[8]; struct Point p; };
int arr[10];
char cbuf[7];
int mat[3][4];
int16 sarr[5];
double darr[3];
int g;
char gc;
int16 gs;
uint32 gu;
double gd;
int *gp;
char *gcp;
struct Point gpt;
struct Big gb;
int geti() { return 42; }
double getd() { return 1.5; }
int16 gets() { return 7; }
char *getcp() { return "x"; }
struct Point getpt() { struct Point r; r.x = 1; r.y = 2; return r; }
int main() {
    int ok = 1;
    int i = 3;
    int *p = &g;
    char *cp = "hello";
    if (sizeof(g) != 4) ok = 0;
    if (sizeof(gc) != 1) ok = 0;
    if (sizeof(gs) != 2) ok = 0;
    if (sizeof(gu) != 4) ok = 0;
    if (sizeof(gd) != 8) ok = 0;
    if (sizeof(gp) != 8) ok = 0;
    if (sizeof(gpt) != 8) ok = 0;
    if (sizeof(gb) != 24) ok = 0;
    if (sizeof(*p) != 4) ok = 0;
    if (sizeof(*cp) != 1) ok = 0;
    if (sizeof(&g) != 8) ok = 0;
    if (sizeof(p + 1) != 8) ok = 0;
    if (sizeof(*(p + 1)) != 4) ok = 0;
    if (sizeof(*getcp()) != 1) ok = 0;
    if (sizeof(arr) != 40) ok = 0;
    if (sizeof(arr[0]) != 4) ok = 0;
    if (sizeof(cbuf) != 7) ok = 0;
    if (sizeof(mat) != 48) ok = 0;
    if (sizeof(mat[1]) != 16) ok = 0;
    if (sizeof(mat[1][2]) != 4) ok = 0;
    if (sizeof(sarr) != 10) ok = 0;
    if (sizeof(sarr[0]) != 2) ok = 0;
    if (sizeof(darr) != 24) ok = 0;
    if (sizeof(arr + 0) != 8) ok = 0;
    if (sizeof(42) != 4) ok = 0;
    if (sizeof('a') != 4) ok = 0;
    if (sizeof(1.5) != 8) ok = 0;
    if (sizeof(gs + gs) != 4) ok = 0;
    if (sizeof(gs + g) != 4) ok = 0;
    if (sizeof(gd + 1) != 8) ok = 0;
    if (sizeof(g == 1) != 4) ok = 0;
    if (sizeof(-gs) != 4) ok = 0;
    if (sizeof(gs << 1) != 4) ok = 0;
    if (sizeof(i > 0 ? gs : gu) != 4) ok = 0;
    if (sizeof((int32)g) != 4) ok = 0;
    if (sizeof(geti()) != 4) ok = 0;
    if (sizeof(getd()) != 8) ok = 0;
    if (sizeof(gets()) != 2) ok = 0;
    if (sizeof(getcp()) != 8) ok = 0;
    if (sizeof(getpt()) != 8) ok = 0;
    if (sizeof(gb.c) != 1) ok = 0;
    if (sizeof(gb.buf) != 8) ok = 0;
    if (sizeof(gb.buf[0]) != 1) ok = 0;
    if (sizeof(gb.p.x) != 4) ok = 0;
    if (sizeof("hello") != 6) ok = 0;
    if (sizeof("") != 1) ok = 0;
    if (sizeof g != 4) ok = 0;
    if (sizeof *p != 4) ok = 0;
    if (sizeof arr[0] != 4) ok = 0;
    i = 0;
    if (sizeof(i++) != 4) ok = 0;
    if (i != 0) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V48B
"$IWAC" --bare "$TMP/v48b.c" > "$TMP/v48b.bin"
check_tail "$TMP/v48b.bin" 'Y' "v48: sizeof(式) (変数・配列・メンバ・式・呼び出し・評価しない)"
cat > "$TMP/v48c.c" <<'V48C'
enum Color { RED, GREEN, BLUE };
union U { int i; char c[8]; double d; };
typedef int (*BinOp)(int, int);
int add(int a, int b) { return a + b; }
int buf2[sizeof(int)];
int x = sizeof(buf2);
int main() {
    int ok = 1;
    enum Color col = BLUE;
    union U u;
    BinOp fp = add;
    double d = 0.5;
    int i = 0;
    if (sizeof(col) != 4) ok = 0;
    if (sizeof(u) != 8) ok = 0;
    if (sizeof(u.c) != 8) ok = 0;
    if (sizeof(fp) != 8) ok = 0;
    if (sizeof(fp(1, 2)) != 4) ok = 0;
    if (sizeof(buf2) != 16) ok = 0;
    if (x != 16) ok = 0;
    switch (sizeof(char)) { case 1: break; default: ok = 0; }
    if (sizeof(sizeof(buf2)) != 8) ok = 0;
    i = 0;
    do { i++; d = d + 0.25; } while (d < 1.0);
    if (i != 2) ok = 0;
    i = 0;
    if (i == 0) do { i++; } while (i < 3); else i = 99;
    if (i != 3) ok = 0;
    i = 0;
    do {
        switch (i) { case 0: i = 5; break; default: i = 9; }
    } while (i < 5);
    if (i != 5) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
V48C
"$IWAC" --bare "$TMP/v48c.c" > "$TMP/v48c.bin"
check_tail "$TMP/v48c.bin" 'Y' "v48: sizeof の定数文脈・enum/union・関数ポインタ・FP 条件の do-while"
cat > "$TMP/v48d.c" <<'V48D'
int main() {
    int i = 0;
    int n = 0;
    do {
        i++;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        n = n + 1;
        if (i == 2) continue;
        n = n + 1000;
    } while (i < 3);
    if (n != 2900) { putc(78); return 0; }
    i = 0;
    do { i++; if (i == 5) break; } while (1);
    if (i != 5) { putc(78); return 0; }
    putc(89);
    return 0;
}
V48D
"$IWAC" --bare "$TMP/v48d.c" > "$TMP/v48d.bin"
check_tail "$TMP/v48d.bin" 'Y' "v48: 4KB を超える本体を持つ do-while (分岐の緩和)"
check_error 'int main() { int i = 0; do i++; return 0; }' "v48: do の後に while が無い"
check_error 'int main() { int i = 0; do { i++; } while (i < 3) return 0; }' "v48: do-while の終わりの ; が無い"
check_error 'int main() { return sizeof(); }' "v48: sizeof の中身が空"
check_error 'int main() { return sizeof(nosuch); }' "v48: sizeof の中の未定義の名前"
check_error 'typedef int (*F)(int); int f(int a) { return a; } int main() { F fp = f; return sizeof(*fp); }' "v48: 関数の sizeof"
# オブジェクト経路: do-while と sizeof を含むプログラムでも、リンク結果が
# 一括ビルドと一致し、Asari のオブジェクトが iwac と一致すること
cat > "$TMP/v48obj.c" <<'V48OBJ'
int tbl[4];
int sum() {
    int i = 0;
    int s = 0;
    do { s = s + tbl[i]; i++; } while (i < sizeof(tbl) / sizeof(tbl[0]));
    return s;
}
int main() {
    int i = 0;
    do { tbl[i] = i + 1; i++; } while (i < 4);
    return sum();
}
V48OBJ
cat > "$TMP/v48rt.c" <<'V48RT'
void kosaba_flush(void) { }
V48RT
printf 'void kosaba_flush();\n' > "$TMP/v48pre.c"
"$IWAC" --kosaba "$TMP/v48pre.c" "$TMP/v48obj.c" "$TMP/v48rt.c" > "$TMP/v48direct.elf" || fail "v48: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v48pre.c" "$TMP/v48obj.c" > "$TMP/v48obj.eo" || fail "v48: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v48pre.c" "$TMP/v48rt.c" > "$TMP/v48rt.eo" || fail "v48: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v48obj.eo" "$TMP/v48rt.eo" > "$TMP/v48link.elf" || fail "v48: nori でのリンクに失敗"
cmp -s "$TMP/v48direct.elf" "$TMP/v48link.elf" || fail "v48: リンク結果が一括ビルドと違う"
echo "ok: v48: do-while / sizeof を含むリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v48pre.c" "$TMP/v48obj.c" "$TMP/v48rt.c" > "$TMP/v48.ias" || fail "v48: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v48.ias" > "$TMP/v48asari.eo" || fail "v48: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v48pre.c" "$TMP/v48obj.c" "$TMP/v48rt.c" > "$TMP/v48iwac.eo" || fail "v48: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v48iwac.eo" "$TMP/v48asari.eo" || fail "v48: Asari のオブジェクトが iwac と違う"
echo "ok: v48: Asari のオブジェクトが iwac と一致 (do-while / sizeof)"

# --- v49: ポインタ演算のスケール修正 (doc/ptr-arith.md) ---
cat > "$TMP/v49a.c" <<'V49A'
int64 a64[4] = { 100, 200, 300, 400 };
int32 a32[4] = { 100000, 200000, 300000, 400000 };
int16 a16[4] = { 100, 200, 300, 400 };
uint32 au[4] = { 70000, 80000, 90000, 100000 };
char ac[5] = { 10, 20, 30, 40, 50 };
int main() {
    int r = 0;
    int64 *p64 = &a64[0]; p64 = p64 + 1; if (*p64 == 200) r = r + 1;
    int32 *p32 = &a32[0]; p32 = p32 + 1; if (*p32 == 200000) r = r + 1;
    int16 *p16 = &a16[0]; p16 = p16 + 1; if (*p16 == 200) r = r + 1;
    uint32 *pu = &au[0]; pu = pu + 1; if (*pu == 80000) r = r + 1;
    char *pc = &ac[0]; pc = pc + 1; if (*pc == 20) r = r + 1;
    int32 *q = &a32[3]; q = q - 2; if (*q == 200000) r = r + 1;
    int32 *q2 = &a32[0]; q2++; if (*q2 == 200000) r = r + 1;
    int32 *q3 = &a32[3]; q3--; if (*q3 == 300000) r = r + 1;
    int32 *q4 = &a32[0]; q4 += 3; if (*q4 == 400000) r = r + 1;
    int32 *q5 = &a32[3]; q5 -= 1; if (*q5 == 300000) r = r + 1;
    int32 *q6 = &a32[0]; if (*(q6 + 2) == 300000) r = r + 1;
    int32 *q7 = &a32[3]; if (*(q7 - 1) == 300000) r = r + 1;
    int32 *q8 = a32 + 1; if (*q8 == 200000) r = r + 1;
    int32 *q9 = 1 + a32; if (*q9 == 200000) r = r + 1;
    int32 tab[16];
    int i = 0;
    while (i < 16) { tab[i] = i + 1; i = i + 1; }
    int32 *w = &tab[0];
    i = 0;
    while (i < 16) { w = w + 1; i = i + 1; }
    if (*(w - 1) == 16) r = r + 1;
    if (r == 15) putc(89); else putc(78);
    return 0;
}
V49A
"$IWAC" --bare "$TMP/v49a.c" > "$TMP/v49a.bin"
check_tail "$TMP/v49a.bin" 'Y' "v49: 幅のある型の p±n・++/--・+=/-= ・*(p±n)・配列名+整数"
cat > "$TMP/v49b.c" <<'V49B'
struct Big { int64 a; int64 b; int64 c; };
struct Big bigs[3];
struct Huge { int64 x[300]; };
struct Huge hs[2];
int32 t32[6] = { 111, 222, 333, 444, 555, 666 };
int32 m2[3][4] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
struct Holder { int32 *p; int32 x; };
int32 *gparr[3];
int main() {
    int r = 0;
    bigs[1].a = 1000; bigs[2].a = 2000;
    struct Big *bp = &bigs[0]; bp = bp + 1; if (bp->a == 1000) r = r + 1;
    bp++; if (bp->a == 2000) r = r + 1;
    struct Big *bq = &bigs[2]; if (bq - bp == 0) r = r + 1;
    bq = &bigs[0]; if (bp - bq == 2) r = r + 1;
    int32 *p = &t32[5]; int32 *q = &t32[1];
    if (p - q == 4) r = r + 1;
    if (q - p == 0 - 4) r = r + 1;
    int32 *a2 = m2 + 1; if (*a2 == 4) r = r + 1;
    hs[1].x[0] = 777;
    struct Huge *hp = &hs[0]; hp++; if (hp->x[0] == 777) r = r + 1;
    hp--; hp++; if (hp->x[0] == 777) r = r + 1;
    int32 *base = &t32[0];
    int32 **pp = &base; *pp = *pp + 1; if (*base == 222) r = r + 1;
    int32 *arr[3];
    arr[0] = &t32[0]; arr[0]++; if (*arr[0] == 222) r = r + 1;
    struct Holder h; h.p = &t32[0]; h.p++; if (*h.p == 222) r = r + 1;
    gparr[0] = &t32[2]; if (*gparr[0] == 333) r = r + 1;
    if (r == 13) putc(89); else putc(78);
    return 0;
}
V49B
"$IWAC" --bare "$TMP/v49b.c" > "$TMP/v49b.bin"
check_tail "$TMP/v49b.bin" 'Y' "v49: ポインタ差・構造体ポインタ・二重ポインタ・要素/メンバの ++"
cat > "$TMP/v49c.c" <<'V49C'
int32 t32[6] = { 111, 222, 333, 444, 555, 666 };
int32 *getp() { return &t32[2]; }
struct P { int64 a; };
int32 *pick(struct P p) { return &t32[p.a]; }
typedef int32 *(*FP)(void);
int main() {
    int r = 0;
    int32 *a = getp(); if (*a == 333) r = r + 1;
    a = a + 2; if (*a == 555) r = r + 1;
    FP fp = getp;
    int32 *b = fp(); if (*b == 333) r = r + 1;
    struct P p; p.a = 4;
    int32 *c = pick(p); if (*c == 555) r = r + 1;
    if (r == 4) putc(89); else putc(78);
    return 0;
}
V49C
"$IWAC" --bare "$TMP/v49c.c" > "$TMP/v49c.bin"
check_tail "$TMP/v49c.bin" 'Y' "v49: ポインタを返す関数 (直接・関数ポインタ・B方式) の戻り値"
cat > "$TMP/v49obj.c" <<'V49OBJ'
int32 tbl[6] = { 111, 222, 333, 444, 555, 666 };
int32 *second() { return &tbl[1]; }
int walk() {
    int32 *p = &tbl[0];
    int s = 0;
    int i = 0;
    while (i < 6) { s = s + *p; p = p + 1; i = i + 1; }
    return s;
}
int main() {
    int32 *p = second();
    p = p + 3;
    if (*p != 555) return 1;
    if (walk() != 2331) return 2;
    return 0;
}
V49OBJ
cat > "$TMP/v49rt.c" <<'V49RT'
void kosaba_flush(void) { }
V49RT
printf 'void kosaba_flush();\n' > "$TMP/v49pre.c"
"$IWAC" --kosaba "$TMP/v49pre.c" "$TMP/v49obj.c" "$TMP/v49rt.c" > "$TMP/v49direct.elf" || fail "v49: 一括ビルドに失敗"
"$IWAC" --kosaba --elf "$TMP/v49pre.c" "$TMP/v49obj.c" > "$TMP/v49obj.eo" || fail "v49: オブジェクト出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v49pre.c" "$TMP/v49rt.c" > "$TMP/v49rt.eo" || fail "v49: rt のオブジェクト出力に失敗"
"$TMP/nori" "$TMP/v49obj.eo" "$TMP/v49rt.eo" > "$TMP/v49link.elf" || fail "v49: nori でのリンクに失敗"
cmp -s "$TMP/v49direct.elf" "$TMP/v49link.elf" || fail "v49: リンク結果が一括ビルドと違う"
echo "ok: v49: ポインタ演算を含むリンクが一括と一致"
"$IWAC" --kosaba --asari "$TMP/v49pre.c" "$TMP/v49obj.c" "$TMP/v49rt.c" > "$TMP/v49.ias" || fail "v49: Asari 形式の出力に失敗"
"$TMP/asari" "$TMP/v49.ias" > "$TMP/v49asari.eo" || fail "v49: Asari が失敗"
"$IWAC" --kosaba --elf "$TMP/v49pre.c" "$TMP/v49obj.c" "$TMP/v49rt.c" > "$TMP/v49iwac.eo" || fail "v49: オブジェクト出力 (一括) に失敗"
cmp -s "$TMP/v49iwac.eo" "$TMP/v49asari.eo" || fail "v49: Asari のオブジェクトが iwac と違う"
echo "ok: v49: Asari のオブジェクトが iwac と一致 (ポインタ演算)"

# --- v50: #define の上限 (16 → 64 → 256 → 288。設計は doc/define-limit.md) ---
# 40 個の define を使う (16 の壁を超えることが要点)
{ i=0; while [ $i -lt 40 ]; do echo "#define K$i $((i + 1))"; i=$((i + 1)); done;
  echo 'putc(K0 + K19 + K39 + 4);'; } > "$TMP/v50a.c"
"$IWAC" --bare "$TMP/v50a.c" > "$TMP/v50a.bin"
check_tail "$TMP/v50a.bin" A "v50: #define 40 個 (K0+K19+K39+4 = 65)"

# ちょうど 288 個までは通る (v72 で 64 から 256 へ緩和。
# sigprocmask 対応で signal.h の #define が増え tee の
# TU が 256 を超えたため、2026-12-25 に 288 へ)
{ i=0; while [ $i -lt 288 ]; do echo "#define L$i 1"; i=$((i + 1)); done;
  echo 'putc(66);'; } > "$TMP/v50b.c"
"$IWAC" --bare "$TMP/v50b.c" > "$TMP/v50b.bin"
check_tail "$TMP/v50b.bin" B "v50: #define 288 個ちょうど"

# --kosaba では定義済みが 2 個 (__IWAC__ / __KOSABA__) あるが、
# 利用者分はそちらでも 288 個ちょうど書ける
"$IWAC" --kosaba "$TMP/v50b.c" > "$TMP/v50b.elf" || fail "v50: --kosaba で #define 288 個が通らなかった"
echo "ok: v50: #define 288 個 (--kosaba でも利用者分は 288 個)"

# 289 個目は上限エラー (文言も確かめる)
{ i=0; while [ $i -lt 289 ]; do echo "#define M$i 1"; i=$((i + 1)); done;
  echo 'putc(65);'; } > "$TMP/v50c.c"
if "$IWAC" --bare "$TMP/v50c.c" > "$TMP/v50c.bin" 2> "$TMP/v50c.err"; then
    fail "v50: 289 個目の #define がエラーにならなかった"
fi
[ ! -s "$TMP/v50c.bin" ] || fail "v50: エラーなのにバイナリが出力された"
grep -q '288個まで' "$TMP/v50c.err" || fail "v50: 上限のエラー文言が違う"
echo "ok: v50: 289 個目の #define は上限エラーになり、出力は空だった"

# --- v51: #include (設計は doc/include.md) ---
# 取り込みは実ファイルが要るので、この節は $TMP の下に
# ヘッダと本体を用意してコンパイルする
mkdir -p "$TMP/inc/sub"
cat > "$TMP/inc/common.h" <<'EOF'
#ifndef COMMON_H
#define COMMON_H
#define IVAL 65
#endif
EOF
cat > "$TMP/inc/helper.h" <<'EOF'
int twice(int x) { return x * 2; }
EOF
cat > "$TMP/inc/sub/inner.h" <<'EOF'
#define DEEPV 66
EOF
cat > "$TMP/inc/sub/outer.h" <<'EOF'
#include "inner.h"
EOF
cat > "$TMP/inc/main.c" <<'EOF'
#include "common.h"
#include "common.h"
#include "helper.h"
putc(IVAL - 1 + twice(1));
EOF
"$IWAC" --bare "$TMP/inc/main.c" > "$TMP/v51a.bin"
check_run "$TMP/v51a.bin" B "v51: #include (define と関数、guard で二重取り込み可)"
cat > "$TMP/inc/main2.c" <<'EOF'
#include "sub/outer.h"
putc(DEEPV);
EOF
"$IWAC" --bare "$TMP/inc/main2.c" > "$TMP/v51b.bin"
check_run "$TMP/v51b.bin" B "v51: 入れ子の #include (取り込む側のディレクトリから解決)"
cat > "$TMP/inc/main3.c" <<'EOF'
#ifdef NOPE
#include "missing.h"
#endif
#include <common.h>
putc(IVAL);
EOF
(cd "$TMP/inc" && "$IWAC" --bare main3.c > "$TMP/v51c.bin")
check_run "$TMP/v51c.bin" A "v51: <...> はカレントから、無効な範囲の取り込みは読まない"
cat > "$TMP/inc/main4.c" <<'EOF'
#include "missing.h"
putc(65);
EOF
if "$IWAC" --bare "$TMP/inc/main4.c" > "$TMP/v51d.bin" 2>"$TMP/v51d.err"; then
    fail "v51: 無いファイルの #include はエラーになるはず"
fi
grep -q "#include のファイルが開けません" "$TMP/v51d.err" || fail "v51: 無いファイルのエラー文が違う"
echo "ok: v51: 無いファイルの #include はエラー"
cat > "$TMP/inc/self.h" <<'EOF'
#include "self.h"
EOF
cat > "$TMP/inc/main5.c" <<'EOF'
#include "self.h"
putc(65);
EOF
if "$IWAC" --bare "$TMP/inc/main5.c" > "$TMP/v51e.bin" 2>"$TMP/v51e.err"; then
    fail "v51: guard 無しの自己取り込みはエラーになるはず"
fi
grep -q "#include の入れ子が深すぎます" "$TMP/v51e.err" || fail "v51: 深さエラーの文が違う"
echo "ok: v51: guard 無しの自己取り込みは深さエラー"
if "$IWAC" --kosaba "$TMP/inc/main2.c" > "$TMP/v51f.elf" 2>"$TMP/v51f.err"; then
    [ -s "$TMP/v51f.elf" ] || fail "v51: --kosaba の #include で ELF が空"
    echo "ok: v51: --kosaba でも #include できる"
else
    fail "v51: --kosaba の #include が失敗: $(cat "$TMP/v51f.err")"
fi

# --- v52: peephole 最適化 (設計は doc/peephole.md) ---
# 振る舞いが変わらないこと (混合プログラムの出力) と、
# 最適化が実際に効いていること (--asari の命令数と
# ロードの mv への転送) の両方を見る
cat > "$TMP/v52a.c" <<'EOF'
int add(int a, int b) { return a + b; }
int arr[4];
int i;
int s;
s = 0;
for (i = 0; i < 4; i++) {
    arr[i] = add(i, 10);
}
for (i = 0; i < 4; i++) {
    s = s + arr[i];
}
putc(65 + (s - 46));
EOF
"$IWAC" --bare "$TMP/v52a.c" > "$TMP/v52a.bin"
check_run "$TMP/v52a.bin" A "v52: peephole 後も混合プログラムの出力は不変"
cat > "$TMP/v52b.c" <<'EOF'
int add(int a, int b) { return a + b; }
int x;
int y;
x = add(40, 2);
y = x;
putc(y);
x = add(x, 23);
putc(x);
EOF
"$IWAC" --kosaba --asari "$TMP/v52b.c" > "$TMP/v52b.asm"
n52=$(grep -c '^i ' "$TMP/v52b.asm")
[ "$n52" -le 66 ] || fail "v52: 命令数が増えている ($n52、最適化前は 66)"
ld52=$(grep -c '^i \(ld\|lw\) ' "$TMP/v52b.asm")
[ "$ld52" -le 10 ] || fail "v52: peephole の転送が効いていない (ロード $ld52、最適化前は 12。LP64 で int の読み書きが lw / sw になり 1 つ増えた)"
echo "ok: v52: peephole が効いている (命令数 $n52、ロード $ld52)"
# 入口のスタック住所の組 (auipc + addi sp) の保護
# (2026-12-25、BDB段8 の CI で発覚): 2回目の生成で
# addi の即値が 0 になると nop move として消え、
# コードが1命令縮んでデータ配置と4バイトずれた。
# 即値が 0 になる配置は、詰め物文字列の長さで
# スタックの天井を動かして作る: まず短い詰め物で
# 訳して入口の addi (浮動小数点を使うので入口は
# lui / lui / sext.w / csrs / auipc / addi の並びで、
# addi は先頭から20バイト目) の即値を読み、即値が
# 0 になる分だけ詰め物を伸ばして訳し直す
v52pad=$(printf '%*s' 16 '' | tr ' ' x)
cat > "$TMP/v52c.c" <<EOF
char *pad = "$v52pad";
char *msg = "AB";
double d;
int main(void) {
    d = 1.5;
    putc(msg[0]);
    putc(msg[1]);
    putc(d > 1.0 ? 67 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v52c.c" > "$TMP/v52c.bin"
v52w=$(od -An -tu4 -j 20 -N 4 "$TMP/v52c.bin" | tr -d ' ')
v52imm=$((v52w >> 20))
if [ "$v52imm" -ge 2048 ]; then v52imm=$((v52imm - 4096)); fi
v52delta=$(( (4096 - v52imm) % 4096 ))
v52pad=$(printf '%*s' $((16 + v52delta)) '' | tr ' ' x)
cat > "$TMP/v52c.c" <<EOF
char *pad = "$v52pad";
char *msg = "AB";
double d;
int main(void) {
    d = 1.5;
    putc(msg[0]);
    putc(msg[1]);
    putc(d > 1.0 ? 67 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v52c.c" > "$TMP/v52c.bin"
v52w=$(od -An -tu4 -j 20 -N 4 "$TMP/v52c.bin" | tr -d ' ')
v52imm=$((v52w >> 20))
if [ "$v52imm" -ge 2048 ]; then v52imm=$((v52imm - 4096)); fi
[ "$v52imm" -eq 0 ] || fail "v52: スタック住所の即値0の配置が作れていない (即値 $v52imm)"
check_tail "$TMP/v52c.bin" ABC "v52: スタック住所の addi 即値0でもデータ配置がずれない"

# --- v53: 条件分岐の融合 (設計は doc/branch-fusion.md) ---
# 比較・&& || !・三項・do-while・uint64 の符号なし比較を
# 混ぜたプログラムの出力が不変なことと、条件の位置で
# slt 系が出ず分岐に直ることを見る
cat > "$TMP/v53a.c" <<'EOF'
int check(int a, int b) {
    int r = 0;
    if (a < b) r = r + 1;
    if (a <= b) r = r + 2;
    if (a > b) r = r + 4;
    if (a >= b) r = r + 8;
    if (a == b) r = r + 16;
    if (a != b) r = r + 32;
    return r;
}
int s;
int i;
uint64 u;
s = check(3, 5) + check(5, 5) + check(7, 5);
i = 0;
do { i = i + 1; } while (i < 3 && s > 100);
s = s + i;
s = (s >= 108 && !(s == 109)) ? s + 1 : 0;
u = 0 - 1;
if (u > 1) s = s + 1;
if (u < 1) s = s + 50;
putc(65 + (s - 110));
EOF
"$IWAC" --bare "$TMP/v53a.c" > "$TMP/v53a.bin"
check_run "$TMP/v53a.bin" A "v53: 融合後も条件まわりの出力は不変"
cat > "$TMP/v53b.c" <<'EOF'
int a;
int b;
int s;
a = 3;
b = 5;
s = 0;
if (a < b) s = s + 1;
if (a <= b) s = s + 1;
if (a > b) s = s + 1;
if (a >= b) s = s + 1;
if (a == b) s = s + 1;
if (a != b) s = s + 1;
while (s < 100) s = s + 10;
putc(65 + (s - 103));
EOF
"$IWAC" --kosaba --asari "$TMP/v53b.c" > "$TMP/v53b.asm"
n53=$(grep -c '^i ' "$TMP/v53b.asm")
[ "$n53" -le 134 ] || fail "v53: 命令数が増えている ($n53、融合前は 145)"
slt53=$(grep -c '^i \(slt\|sltu\|sltiu\) ' "$TMP/v53b.asm" || true)
[ "$slt53" -eq 0 ] || fail "v53: 条件の位置に slt 系が残っている ($slt53、融合前は 7)"
echo "ok: v53: 分岐の融合が効いている (命令数 $n53、slt 系 $slt53)"

# --- v54: 古典スペルの unsigned の修正 ---
# unsigned long 等が符号つきとして扱われていた
# (型の言葉を読み捨てるモデルで、unsigned の印が
# 落ちていた)。比較・除算・剰余・右シフトが
# 符号なしになること、符号つきは不変なこと
cat > "$TMP/v54a.c" <<'EOF'
unsigned long u;
long s;
int r;
u = 0 - 1;
s = 0 - 1;
r = 0;
if (u > 1) r = r + 1;
if (s > 1) r = r + 2;
if ((u / 2) > 1000000) r = r + 4;
if ((s / 2) > 1000000) r = r + 8;
if ((u >> 60) == 15) r = r + 16;
if ((u % 10) == 5) r = r + 32;
putc(65 + (r - 53));
EOF
"$IWAC" --bare "$TMP/v54a.c" > "$TMP/v54a.bin"
check_run "$TMP/v54a.bin" A "v54: unsigned long は符号なし、long は符号つきのまま"
cat > "$TMP/v54b.c" <<'EOF'
typedef unsigned long usz;
usz u;
unsigned char c;
unsigned int w;
int r;
u = 0 - 1;
r = (u > 1) ? 1 : 0;
c = 200;
c = c + 100;
if (c == 44) r = r + 1;
w = 0 - 1;
if ((w % 7) == 3) r = r + 1;
putc(65 + (r - 3));
EOF
"$IWAC" --bare "$TMP/v54b.c" > "$TMP/v54b.bin"
check_run "$TMP/v54b.bin" A "v54: typedef・unsigned char・unsigned int でも符号なし"

# --- v55: 式評価の改善 (保持レジスタと即値形) ---
# 入れ子の二項演算で左の結果を t3 に保持する
# (スタック往復にしない) こと、定数相手は即値
# 命令になること、呼び出しを含む右辺では従来の
# スタック退避に落ちることを、命令列で確かめる
cat > "$TMP/v55a.c" <<'EOF'
int calc(int a, int b) {
    int r;
    r = (a + b) * (a - b);
    r = r + a * 8 + (a & 12) + (b | 3) + (a < 20);
    return r;
}
int withcall(int a, int b) {
    return (a + b) * calc(a, b);
}
EOF
"$IWAC" --kosaba --asari "$TMP/v55a.c" > "$TMP/v55a.txt"
hold55=$(grep -c '^i addi 28 6 0 0' "$TMP/v55a.txt" || true)
spill55=$(grep -c '^i sd 0 2 6 0' "$TMP/v55a.txt" || true)
andi55=$(grep -c '^i andi' "$TMP/v55a.txt" || true)
ori55=$(grep -c '^i ori' "$TMP/v55a.txt" || true)
slti55=$(grep -c '^i slti' "$TMP/v55a.txt" || true)
if [ "$hold55" -ge 1 ] && [ "$spill55" -ge 1 ] && [ "$andi55" -ge 1 ] && [ "$ori55" -ge 1 ] && [ "$slti55" -ge 1 ]; then
    echo "ok: v55: 保持レジスタ $hold55 か所・退避 $spill55 か所・即値形 andi $andi55 / ori $ori55 / slti $slti55"
else
    echo "FAIL: v55: 保持 $hold55・退避 $spill55・andi $andi55・ori $ori55・slti $slti55"
    NG=1
fi
# 機能面: 入れ子・即値形・三項・呼び出しを混ぜた式
cat > "$TMP/v55b.c" <<'EOF'
int f(int x) { return x * 3 + 1; }
int a;
int b;
int r;
a = 10;
b = 4;
r = (a + b) * (a - b);
r = r + ((a + 2) * (b + 3));
r = r + f(a + b);
r = r + (a > 5 ? (a + b) * 2 : 0);
r = r + a * 8 + b * 1 + a * 0;
r = r + (a << 3) + (b >> 1) + (a & 12) + (b | 3) + (a ^ 5);
r = r + (a < 20) + (a < 5);
putc('0' + (r / 100) % 10);
putc('0' + (r / 10) % 10);
putc('0' + r % 10);
EOF
"$IWAC" --bare "$TMP/v55b.c" > "$TMP/v55b.bin"
check_run "$TMP/v55b.bin" 6 "v55: 式評価の混ぜ合わせ (末尾の桁、答えは 436)"

# --- v56: レジスタ割り付け (設計は doc/regalloc.md) ---
# 参照の多いローカル変数が s レジスタに割り付き、
# 序文で退避されること、住所を取る変数だけの関数
# では割り付かないことを命令列で確かめる
cat > "$TMP/v56a.c" <<'EOF'
int accumulate(int n) {
    int sum = 0;
    int i = 0;
    while (i < n) {
        sum = sum + i;
        i++;
    }
    return sum;
}
int withptr(void) {
    int x = 5;
    int *p = &x;
    *p = 9;
    return x;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v56a.c" > "$TMP/v56a.txt"
save56=$(grep -c '^i sd 0 8 \(9\|1[89]\|2[0-7]\) -' "$TMP/v56a.txt" || true)
cat > "$TMP/v56b.c" <<'EOF'
int withptr(void) {
    int x = 5;
    int *p = &x;
    *p = 9;
    return x;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v56b.c" > "$TMP/v56b.txt"
save56b=$(grep -c '^i sd 0 8 \(9\|1[89]\|2[0-7]\) -' "$TMP/v56b.txt" || true)
if [ "$save56" -ge 1 ] && [ "$save56b" -eq 0 ]; then
    echo "ok: v56: s レジスタの退避 $save56 か所 (住所を取る変数だけの関数では 0)"
else
    echo "FAIL: v56: 退避 $save56 か所 / 住所のみ $save56b か所"
    NG=1
fi
# 機能面: 再帰・呼び出し跨ぎ・住所を取る変数・
# 幅つき型の ++ (桁あふれ)・後置 -- を混ぜる
cat > "$TMP/v56c.c" <<'EOF'
typedef unsigned char u8;
typedef unsigned int u32;
int fib(int n) {
    if (n < 2)
        return n;
    return fib(n - 1) + fib(n - 2);
}
int accumulate(int n) {
    int sum = 0;
    int i = 0;
    while (i < n) {
        sum = sum + i;
        i++;
    }
    return sum;
}
int withptr(void) {
    int x = 5;
    int *p = &x;
    *p = 9;
    int y = 0;
    int i = 0;
    while (i < 10) {
        y = y + x;
        i++;
    }
    return y;
}
int u8wrap(void) {
    u8 c = 0;
    int i = 0;
    while (i < 300) {
        c++;
        i++;
    }
    return c;
}
int postdec(void) {
    u32 v = 100;
    int total = 0;
    int i = 0;
    while (i < 4) {
        total = total + (int)(v--);
        i++;
    }
    return total;
}
int main(void) {
    int r = fib(15);
    putc('0' + r / 100 % 10);
    putc('0' + r / 10 % 10);
    putc('0' + r % 10);
    putc(' ');
    r = accumulate(100);
    putc('0' + r / 1000 % 10);
    putc('0' + r / 100 % 10);
    putc('0' + r / 10 % 10);
    putc('0' + r % 10);
    putc(' ');
    r = withptr();
    putc('0' + r / 10 % 10);
    putc('0' + r % 10);
    putc(' ');
    r = u8wrap();
    putc('0' + r / 10 % 10);
    putc('0' + r % 10);
    putc(' ');
    r = postdec();
    putc('0' + r / 100 % 10);
    putc('0' + r / 10 % 10);
    putc('0' + r % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v56c.c" > "$TMP/v56c.bin"
check_tail "$TMP/v56c.bin" "610 4950 90 44 394" "v56: レジスタ割り付けの機能一式"

# --- v57: ループ最適化 (設計は doc/loop-opt.md) ---
# 帰納変数を添字にするアクセスが歩くポインタに
# 替わること (slli が初期化の1回だけになる) と、
# 対象外のループでは従来の生成が残ることを見る
cat > "$TMP/v57a.c" <<'EOF'
int g[8];
int sum8(void) {
    int s = 0;
    int i = 0;
    while (i < 8) {
        s = s + g[i];
        i++;
    }
    return s;
}
int ctrl(void) {
    int s = 0;
    int i = 0;
    int j = 3;
    while (i < 8) {
        s = s + g[j];
        i++;
    }
    return s;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v57a.c" > "$TMP/v57a.txt"
slli57=$(grep -c '^i slli' "$TMP/v57a.txt" || true)
if [ "$slli57" -eq 2 ]; then
    echo "ok: v57: slli は初期化と対象外ループの2か所だけ"
else
    echo "FAIL: v57: slli が $slli57 か所 (2のはず)"
    NG=1
fi
# 機能面: for / while / do-while、ポインタ基底、
# 負の歩幅、定数オフセット、入れ子、条件の中の
# ++、分岐の中の変更、対象外の添字、char 配列、
# 書き込みを混ぜる (nested の期待値は 24 + 9 = 33)
cat > "$TMP/v57c.c" <<'EOF'
int g[8] = {3, 1, 4, 1, 5, 9, 2, 6};
int h[3] = {1, 2, 3};
char ca[5] = {65, 66, 67, 68, 69};
void print_int(int v) {
    int d[8];
    int n = 0;
    if (v == 0) {
        putc('0');
        return;
    }
    while (v > 0) {
        d[n] = v % 10;
        n++;
        v = v / 10;
    }
    while (n > 0) {
        n--;
        putc('0' + d[n]);
    }
}
int fwd(void) {
    int s = 0;
    int i = 0;
    for (i = 0; i < 8; i++)
        s = s + g[i];
    return s;
}
int ptrsum(void) {
    int a[6];
    int i = 0;
    int s = 0;
    int *p = a;
    for (i = 0; i < 6; i++)
        a[i] = i * i;
    for (i = 0; i < 6; i++)
        s = s + p[i];
    return s;
}
int back(void) {
    int s = 0;
    int i = 0;
    for (i = 7; i >= 0; i--)
        s = s + g[i];
    return s;
}
int offset(void) {
    int s = 0;
    int i = 0;
    while (i < 7) {
        s = s + g[i + 1];
        i++;
    }
    return s;
}
int nested(void) {
    int s = 0;
    int i = 0;
    int j = 0;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 3; j++)
            s = s + h[j];
        s = s + g[i];
    }
    return s;
}
int condmod(void) {
    int s = 0;
    int i = 0;
    while (i++ < 5)
        s = s + g[i];
    return s;
}
int branchmod(void) {
    int s = 0;
    int i = 0;
    while (i < 8) {
        s = s + g[i];
        if (i == 2)
            i++;
        i++;
    }
    return s;
}
int fallback(void) {
    int s = 0;
    int i = 0;
    while (i < 7) {
        s = s + g[i + (i % 2)];
        i++;
    }
    return s;
}
int dowhile(void) {
    int s = 0;
    int i = 0;
    do {
        s = s + g[i];
        i++;
    } while (i < 4);
    return s;
}
int bigstep(void) {
    int s = 0;
    int i = 0;
    for (i = 0; i < 8; i = i + 2)
        s = s + g[i];
    return s;
}
int charsum(void) {
    int s = 0;
    int i = 0;
    for (i = 0; i < 5; i++)
        s = s + ca[i];
    return s;
}
int writeread(void) {
    int a[8];
    int *p = a;
    int i = 0;
    int s = 0;
    for (i = 0; i < 8; i++)
        p[i] = i * 3;
    for (i = 0; i < 8; i++)
        s = s + a[i];
    return s;
}
int main(void) {
    print_int(fwd());
    putc(' ');
    print_int(ptrsum());
    putc(' ');
    print_int(back());
    putc(' ');
    print_int(offset());
    putc(' ');
    print_int(nested());
    putc(' ');
    print_int(condmod());
    putc(' ');
    print_int(branchmod());
    putc(' ');
    print_int(fallback());
    putc(' ');
    print_int(dowhile());
    putc(' ');
    print_int(bigstep());
    putc(' ');
    print_int(charsum());
    putc(' ');
    print_int(writeread());
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v57c.c" > "$TMP/v57c.bin"
check_tail "$TMP/v57c.bin" "31 55 31 28 33 20 30 25 9 14 335 84" "v57: ループ最適化の機能一式"

# --- v58: インライン化 (設計は doc/inline.md) ---
# 構造: 対象の呼び出しでは jal が出ないこと。
# 前置きの jal (main への入口) だけが残る
cat > "$TMP/v58a.c" <<'EOF'
int sq(int x) { return x * x; }
int main() {
    int s = 0;
    int i = 0;
    for (i = 0; i < 4; i++)
        s = s + sq(i);
    return s;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v58a.c" > "$TMP/v58a.txt"
jal58=$(grep -c '^i jal 1 ' "$TMP/v58a.txt" || true)
if [ "$jal58" -eq 1 ]; then
    echo "ok: v58: 展開した呼び出しに jal が無い"
else
    echo "FAIL: v58: jal が $jal58 か所 (1のはず)"
    NG=1
fi
# 構造: 入れ子 (mulp → sat32) も両段とも広がること
cat > "$TMP/v58b.c" <<'EOF'
int32 sat32(int64 v)
{
    if (v > 2147483647) {
        return 2147483647;
    }
    if (v < -2147483647 - 1) {
        return -2147483647 - 1;
    }
    return (int32)v;
}
int32 mulp(int32 a, int32 c)
{
    int64 v;
    v = ((int64)a * c + ((int64)1 << 29)) >> 30;
    return sat32(v);
}
int32 acc;
int main()
{
    int32 s;
    int i;
    s = 0;
    for (i = 0; i < 100; i++) {
        s = s + mulp(s + i, 1234567);
    }
    acc = s;
    return 0;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v58b.c" > "$TMP/v58b.txt"
jal58b=$(grep -c '^i jal 1 ' "$TMP/v58b.txt" || true)
if [ "$jal58b" -eq 1 ]; then
    echo "ok: v58: 入れ子の展開でも jal が無い"
else
    echo "FAIL: v58: 入れ子の jal が $jal58b か所 (1のはず)"
    NG=1
fi
# 機能面: mulp の飽和・丸め、入れ子の引数、再帰と
# 相互再帰 (対象外で従来の呼び出し)、ループを含む
# 本体、ポインタ引数、文としての void 呼び出し、
# 早期 return、double と配列ローカル (対象外)、
# 引数を書き換える関数と引数の住所を取る関数
# (直結されても意味が変わらないこと)
cat > "$TMP/v58c.c" <<'EOF'
int32 sat32(int64 v)
{
    if (v > 2147483647) {
        return 2147483647;
    }
    if (v < -2147483647 - 1) {
        return -2147483647 - 1;
    }
    return (int32)v;
}
int32 mulp(int32 a, int32 c)
{
    int64 v;
    v = ((int64)a * c + ((int64)1 << 29)) >> 30;
    return sat32(v);
}
void print64(int64 v) {
    int64 d[24];
    int n = 0;
    if (v == 0) {
        putc('0');
        return;
    }
    if (v < 0) {
        putc('-');
        v = -v;
    }
    while (v > 0) {
        d[n] = v % 10;
        n++;
        v = v / 10;
    }
    while (n > 0) {
        n--;
        putc('0' + (int)d[n]);
    }
}
void sp() { putc(' '); }
int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}
int is_even(int n);
int is_odd(int n) {
    if (n == 0) return 0;
    return is_even(n - 1);
}
int is_even(int n) {
    if (n == 0) return 1;
    return is_odd(n - 1);
}
int sum_to(int n) {
    int s = 0;
    int i = 0;
    for (i = 1; i <= n; i++)
        s = s + i;
    return s;
}
int gx;
int getv(int *p) { return *p + 1; }
int cnt;
void bump(void) { cnt = cnt + 1; }
void setg(int v) {
    if (v < 0) return;
    gx = v;
}
double dh(double x) { return x * 2.0; }
char chv(void) { return 65; }
int arrf(void) {
    int a[4];
    a[0] = 10;
    a[1] = 20;
    a[2] = 12;
    return a[0] + a[1] + a[2];
}
int incw(int x) { x = x + 1; return x; }
int via_ptr(int x) {
    int *p = &x;
    *p = *p + 5;
    return x;
}
int main() {
    print64(mulp(16384, 1073741824)); sp();
    print64(mulp(1073741824, 1073741824)); sp();
    print64(mulp(2147483647, 1073741824)); sp();
    print64(mulp(-2147483647 - 1, 1073741824)); sp();
    print64(mulp(1000, 1234567)); sp();
    print64(mulp(100000, 1234567)); sp();
    print64(mulp(mulp(16384, 1073741824), 1073741824)); sp();
    print64(fib(15)); sp();
    print64(is_even(10) * 10 + is_odd(7)); sp();
    print64(sum_to(10)); sp();
    gx = 41;
    print64(getv(&gx)); sp();
    cnt = 0;
    bump();
    bump();
    print64(cnt); sp();
    gx = 7;
    setg(-1);
    print64(gx); sp();
    setg(33);
    print64(gx); sp();
    print64((int)dh(21)); sp();
    print64(chv()); sp();
    print64(arrf()); sp();
    gx = 10;
    print64(incw(gx) * 100 + gx); sp();
    print64(via_ptr(gx) * 100 + gx);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v58c.c" > "$TMP/v58c.bin"
check_tail "$TMP/v58c.bin" "16384 1073741824 2147483647 -2147483648 1 115 16384 610 11 55 42 2 7 33 42 65 42 1110 1510" "v58: インライン化の機能一式"

# --- v59: レジスタートレードオフ (設計は doc/reg-tradeoff.md) ---
# 割り付けが 11 本満杯でも、帰納変数でない割り付けを
# 外して歩くポインタが入ること (ポインタの前進
# addi r r 0 4 が 1 か所出る。v58 では 0 か所。
# int 配列の歩幅は LP64 で 4) と、
# 外した変数を含めて機能が不変なことを見る
cat > "$TMP/v59a.c" <<'EOF'
int g[16];
int hot(void) {
    int a = 1;
    int b = 2;
    int c = 3;
    int d = 4;
    int e = 5;
    int f = 6;
    int h = 7;
    int j = 8;
    int k = 9;
    int l = 10;
    int m = 11;
    a = a + 1; a = a + 2; a = a + 3;
    b = b + 1; b = b + 2; b = b + 3;
    c = c + 1; c = c + 2; c = c + 3;
    d = d + 1; d = d + 2; d = d + 3;
    e = e + 1; e = e + 2; e = e + 3;
    f = f + 1; f = f + 2; f = f + 3;
    h = h + 1; h = h + 2; h = h + 3;
    j = j + 1; j = j + 2; j = j + 3;
    k = k + 1; k = k + 2; k = k + 3;
    l = l + 1; l = l + 2; l = l + 3;
    m = m + 1; m = m + 2; m = m + 3;
    int i = 0;
    int s = 0;
    while (i < 16) {
        s = s + g[i];
        i = i + 1;
    }
    return s + a + b + c + d + e + f + h + j + k + l + m;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v59a.c" > "$TMP/v59a.txt"
adv59=$(grep -cE '^i addi ([0-9]+) \1 0 4' "$TMP/v59a.txt" || true)
if [ "$adv59" -eq 1 ]; then
    echo "ok: v59: 満杯でも歩くポインタが入る (前進が1か所)"
else
    echo "FAIL: v59: ポインタの前進が $adv59 か所 (1のはず)"
    NG=1
fi
# 機能面: synth_granule の形のミニチュア (寄せ集め
# ループ + m ループ配下の tau 2 連ループで di が
# 歩く)。割り付け満杯のまま、外した変数の値も
# 含めて結果が合うこと
cat > "$TMP/v59b.c" <<'EOF'
int tab[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
int coef[8] = {1, 2, 3, 4, 5, 6, 7, 8};
void printint(int v) {
    if (v >= 10) {
        printint(v / 10);
    }
    putc('0' + v % 10);
}
int work(int seed) {
    int a = seed;
    int b = seed + 1;
    int c = seed + 2;
    int d = seed + 3;
    int e = seed + 4;
    int f = seed + 5;
    int h = seed + 6;
    int j = seed + 7;
    int k = seed + 8;
    int l = seed + 9;
    a = a + b; a = a + c; a = a + d;
    b = b + e; b = b + f; b = b + h;
    c = c + j; c = c + k; c = c + l;
    int i = 0;
    int s = 0;
    while (i < 16) {
        s = s + tab[i];
        i = i + 1;
    }
    int m = 0;
    while (m < 4) {
        int di = 0;
        int tau = 0;
        while (tau <= m) {
            s = s + coef[di];
            di = di + 1;
            tau = tau + 1;
        }
        while (tau < 8) {
            s = s + coef[di];
            di = di + 1;
            tau = tau + 1;
        }
        m = m + 1;
    }
    return s + a + b + c;
}
int main(void) {
    printint(work(3));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v59b.c" > "$TMP/v59b.bin"
check_tail "$TMP/v59b.bin" "364" "v59: トレードオフ後の機能一式"
# 全ての割り付けがループの中で参照される関数では
# 明け渡しをしない (実測の教訓: ループ内で熱い
# 変数を外すと逆効果)。ポインタの前進が出ない
# ことで見る
cat > "$TMP/v59c.c" <<'EOF'
int g[16];
int ext(void) { return 0; }
int allhot(void) {
    int dummy = ext();
    int a = 1;
    int b = 2;
    int c = 3;
    int d = 4;
    int e = 5;
    int f = 6;
    int h = 7;
    int j = 8;
    int k = 9;
    int l = 10;
    int m = 11;
    a = a + 1; a = a + 2; a = a + 3;
    b = b + 1; b = b + 2; b = b + 3;
    c = c + 1; c = c + 2; c = c + 3;
    d = d + 1; d = d + 2; d = d + 3;
    e = e + 1; e = e + 2; e = e + 3;
    f = f + 1; f = f + 2; f = f + 3;
    h = h + 1; h = h + 2; h = h + 3;
    j = j + 1; j = j + 2; j = j + 3;
    k = k + 1; k = k + 2; k = k + 3;
    l = l + 1; l = l + 2; l = l + 3;
    m = m + 1; m = m + 2; m = m + 3;
    int i = 0;
    int s = 0;
    while (i < 16) {
        s = s + g[i] + a + b + c + d + e + f + h + j + k + l + m;
        i = i + 1;
    }
    return s + dummy;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v59c.c" > "$TMP/v59c.txt"
adv59c=$(grep -cE '^i addi ([0-9]+) \1 0 4' "$TMP/v59c.txt" || true)
if [ "$adv59c" -eq 0 ]; then
    echo "ok: v59: 全員がループ内で熱いと明け渡しをしない"
else
    echo "FAIL: v59: 前進が $adv59c か所 (0のはず)"
    NG=1
fi
# v60: int32 の W 形式化。境界の折り返しが
# 32 ビットの意味どおりになることを、ビット
# 和のチェックサムで見る (全部立って 1023)
cat > "$TMP/v60a.c" <<'EOF'
void pn(int n) {
    if (n >= 10) pn(n / 10);
    putc(48 + (n % 10));
}
int main() {
    int r = 0;
    int32 a = 2147483647;
    int32 b = -2147483647 - 1;
    if (a + 1 < 0) r = r + 1;
    if (b - 1 > 0) r = r + 2;
    if (-b < 0) r = r + 4;
    if (b / -1 == b) r = r + 8;
    if (b % -1 == 0) r = r + 16;
    int32 x = 65536;
    if (x * x == 0) r = r + 32;
    int32 z = 100000;
    if (z * z == 1410065408) r = r + 64;
    int32 s = 1;
    if ((s << 31) < 0) r = r + 128;
    if ((b >> 31) == -1) r = r + 256;
    if ((a & b) == 0) r = r + 512;
    pn(r);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v60a.c" > "$TMP/v60a.bin"
check_tail "$TMP/v60a.bin" "1023" "v60: W形式の境界一式"
# W 形式の命令が実際に出ていることを Asari
# テキストで見る
cat > "$TMP/v60b.c" <<'EOF'
int32 f(int32 a, int32 b) {
    return a + b * 2 - (a << 1);
}
EOF
"$IWAC" --kosaba --asari "$TMP/v60b.c" > "$TMP/v60b.txt"
w60=$(grep -c '^i addw ' "$TMP/v60b.txt" || true)
if [ "$w60" -ge 1 ]; then
    echo "ok: v60: addw が出ている"
else
    echo "FAIL: v60: addw が無い"
    NG=1
fi
# v61: レジスタ変数の直接更新。対象の形 (即値・
# 変数・式、int32 と 64 ビット) と対象外の型
# (int16 は従来経路で正しいこと) を合計で見る
cat > "$TMP/v61a.c" <<'EOF'
int tab[4] = { 10, 20, 30, 40 };
void pn(int n) {
    if (n >= 10) pn(n / 10);
    putc(48 + (n % 10));
}
int main() {
    int32 a = 100;
    a = a + 1;
    a = a - 64;
    a = a << 2;
    int32 b = 3;
    a = a * b;
    a = a + tab[2];
    a = a & 255;
    a = a | 256;
    int acc = 0;
    int i = 0;
    while (i < 4) {
        acc = acc + tab[i] * 2;
        i = i + 1;
    }
    int64 g = 5;
    g = g + tab[1] * 3;
    uint64 h = 16;
    h = h >> 2;
    int32 c = 7;
    c = c + c;
    int16 s = 1000;
    s = s + 1;
    int32 big = 2147483647;
    big = big + 1;
    int r = a + acc + (int)g + (int)h + c + s;
    if (big < 0) r = r + 1;
    pn(r);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v61a.c" > "$TMP/v61a.bin"
check_tail "$TMP/v61a.bin" "1759" "v61: 直接更新の一式"
# 直接更新の形が実際に出ていることを Asari
# テキストで見る (int は LP64 で符号つき
# 32 ビットなので addiw rd, rd, 1 の形)
cat > "$TMP/v61b.c" <<'EOF'
int f(int n) {
    int s = 0;
    int i = 0;
    while (i < n) {
        s = s + i;
        i = i + 1;
        s = s + 1;
        i = i + 1;
    }
    return s + i;
}
EOF
"$IWAC" --kosaba --asari "$TMP/v61b.c" > "$TMP/v61b.txt"
d61=$(grep -cE '^i addiw ([0-9]+) \1 0 1' "$TMP/v61b.txt" || true)
if [ "$d61" -ge 2 ]; then
    echo "ok: v61: 直接更新 (addiw rd,rd,1) が出ている"
else
    echo "FAIL: v61: 直接更新が $d61 か所 (2以上の はず)"
    NG=1
fi


# --- v62: レジスタ圧の緩和 (被害変数の退避と貸し出し) ---
# 割り付けが 11 本を使い切り、v59 の外しも効かない
# (全変数がどこかのループで熱い) 関数で、内側ループへ
# ポインタの席を貸す。被害変数の値が通常出口・break・
# ループ内 return・ゼロ回実行のどれでも保たれることを
# 実行結果で確かめる (期待値はホスト gcc の実行結果)。
# a1〜a12 は定数伝播で消えないよう、実行時にしか
# 分からない z (=0) を足して作る。定数のままだと
# 定数伝播と帰納変数の除去の両方が効いたときに
# レジスタ圧が下がり、貸し出し自体が起きなくなる
cat > "$TMP/v62a.c" <<'EOF'
int arr[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
int brr[16] = { 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
void pn(int n) {
    if (n >= 10) pn(n / 10);
    putc(48 + (n % 10));
}
int ext(void) { return arr[15] - 16; }
int f(int n) {
    n = n + ext();
    int z = ext();
    int a1 = 3 + z;
    int a2 = 5 + z;
    int a3 = 7 + z;
    int a4 = 11 + z;
    int a5 = 13 + z;
    int a6 = 17 + z;
    int a7 = 19 + z;
    int a8 = 23 + z;
    int a9 = 29 + z;
    int a10 = 31 + z;
    int a11 = 37 + z;
    int a12 = 41 + z;
    int sum = 0;
    int i = 0;
    sum = sum + a1 + a2 + a3 + a4 + a5;
    sum = sum + a6 + a7 + a8 + a9 + a10;
    sum = sum + a11 + a12 + a11 * a12;
    sum = sum + a1 * a2 + a3 * a4 + a5 * a6;
    sum = sum + a7 * a8 + a9 * a10;
    int w = 0;
    while (w < 2) {
        sum = sum + a1 + a2 + a3 + a4 + a5 + a6;
        sum = sum + a7 + a8 + a9 + a10 + a11 + a12;
        w = w + 1;
    }
    while (i < n) {
        int j = 0;
        int inner = 0;
        while (j < 16) {
            inner = inner + arr[j] * brr[j];
            j = j + 1;
        }
        sum = sum + inner;
        i = i + 1;
    }
    sum = sum + a1 + a2 + a3 + a4 + a5;
    sum = sum + a6 + a7 + a8 + a9 + a10;
    sum = sum + a11 * a1 + a12 * a2 + a11 + a12;
    sum = sum + a1 * a10 + a2 * a9 + a3 * a8 + a4 * a7 + a5 * a6;
    return sum;
}
int g(int n) {
    n = n + ext();
    int z = ext();
    int a1 = 2 + z;
    int a2 = 4 + z;
    int a3 = 6 + z;
    int a4 = 8 + z;
    int a5 = 10 + z;
    int a6 = 12 + z;
    int a7 = 14 + z;
    int a8 = 16 + z;
    int a9 = 18 + z;
    int a10 = 20 + z;
    int a11 = 22 + z;
    int a12 = 24 + z;
    int total = 0;
    int i = 0;
    total = total + a1 + a2 + a3 + a4 + a5;
    total = total + a6 + a7 + a8 + a9 + a10;
    total = total + a11 + a12 + a11 * a12;
    total = total + a1 * a2 + a3 * a4 + a5 * a6;
    total = total + a7 * a8 + a9 * a10;
    int w = 0;
    while (w < 2) {
        total = total + a1 + a2 + a3 + a4 + a5 + a6;
        total = total + a7 + a8 + a9 + a10 + a11 + a12;
        w = w + 1;
    }
    while (i < n) {
        int j = 0;
        while (j < 16) {
            if (j == 5) break;
            total = total + arr[j] + brr[j];
            j = j + 1;
        }
        i = i + 1;
    }
    total = total + a1 + a10 + a2 * a9 + a3 * a8;
    total = total + a4 * a7 + a5 * a6 + a6 + a7;
    total = total + a11 * a3 + a12 * a4 + a11 + a12;
    return total;
}
int h(int n) {
    n = n + ext();
    int z = ext();
    int a1 = 1 + z;
    int a2 = 2 + z;
    int a3 = 3 + z;
    int a4 = 4 + z;
    int a5 = 5 + z;
    int a6 = 6 + z;
    int a7 = 7 + z;
    int a8 = 8 + z;
    int a9 = 9 + z;
    int a10 = 10 + z;
    int a11 = 11 + z;
    int a12 = 12 + z;
    int acc = 0;
    int i = 0;
    acc = acc + a1 + a2 + a3 + a4 + a5;
    acc = acc + a6 + a7 + a8 + a9 + a10;
    acc = acc + a11 + a12 + a11 * a12;
    acc = acc + a1 * a2 + a3 * a4 + a5 * a6;
    acc = acc + a7 * a8 + a9 * a10;
    int w = 0;
    while (w < 2) {
        acc = acc + a1 + a2 + a3 + a4 + a5 + a6;
        acc = acc + a7 + a8 + a9 + a10 + a11 + a12;
        w = w + 1;
    }
    while (i < n) {
        int j = 0;
        while (j < 16) {
            acc = acc + arr[j] * brr[j];
            if (j == 3) return acc + a1 + a2;
            j = j + 1;
        }
        i = i + 1;
    }
    return 0 - 1;
}
int main() {
    int r = f(3) + g(2) * 3 + h(5) * 7 + g(0);
    pn(r);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v62a.c" > "$TMP/v62a.bin"
check_tail "$TMP/v62a.bin" "23402" "v62: 貸し出しと被害変数の生存"
# 貸し出しの退避 (s レジスタを fp 相対へ書く短い連なり)
# が出ていることを Asari テキストで見る。序文の退避は
# 長い連なりになるので、3 本以下の連なりを数える
"$IWAC" --kosaba --asari "$TMP/v62a.c" > "$TMP/v62a.txt"
d62=$(awk '/^i sd 0 8 (9|1[89]|2[0-7]) -/ { run++; next } { if (run > 0 && run <= 3) found++; run = 0 } END { if (run > 0 && run <= 3) found++; print found + 0 }' "$TMP/v62a.txt")
if [ "$d62" -ge 3 ]; then
    echo "ok: v62: 貸し出しの退避が $d62 か所に出ている"
else
    echo "FAIL: v62: 貸し出しの退避が $d62 か所 (3以上の はず)"
    NG=1
fi

# --- 最適化ステップ3: 葉関数の a レジスタ席 ---
echo "== opt3: 葉関数の a レジスタ席 =="
# 呼び出しの無い関数では a2〜a7 (x12〜x17) も席になる。
# 変数16個+蓄積の関数で a の席への書き込みが出ることと、
# 機能が不変なことを見る (設計は doc/regalloc2.md)
cat > "$TMP/opt3.c" <<'EOF'
int buf[64];
int leaf(int n) {
    int a; int b; int c; int d; int e; int f;
    int g; int h; int i; int j; int k; int l;
    int m; int o; int p; int q;
    a=1;b=2;c=3;d=4;e=5;f=6;g=7;h=8;
    i=9;j=10;k=11;l=12;m=13;o=14;p=15;q=16;
    int s;
    s = 0;
    int t;
    for (t = 0; t < n; t++) {
        s += buf[t] + a + b + c + d + e + f + g + h;
        s += i + j + k + l + m + o + p + q;
        a += s; b += a; c += b; d += c;
        e += d; f += e; g += f; h += g;
        i += h; j += i; k += j; l += k;
        m += l; o += m; p += o; q += p;
    }
    return s + a + b + c + d + e + f + g + h + i + j + k + l + m + o + p + q;
}
int main(void) {
    int t;
    for (t = 0; t < 64; t++)
        buf[t] = t;
    putc(65 + (leaf(4) & 1));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/opt3.c" > "$TMP/opt3.bin" || fail "opt3: 葉関数の検証が訳せない"
check_tail "$TMP/opt3.bin" 'A' "opt3: 葉関数の a 席の機能"
"$IWAC" --kosaba --asari "$TMP/opt3.c" > "$TMP/opt3.txt"
a3=$(awk '$1 == "i" && $2 == "addi" && $3 >= 12 && $3 <= 16 { c++ } END { print c + 0 }' "$TMP/opt3.txt")
if [ "$a3" -ge 5 ]; then
    echo "ok: opt3: 葉関数で a2〜a6 の席が $a3 か所に出ている"
else
    echo "FAIL: opt3: a の席が $a3 か所 (5以上の はず)"
    NG=1
fi

# --- 最適化ステップ1: LICM (基底アドレスの巻き上げ) ---
echo "== opt1: LICM 基底アドレスの巻き上げ =="
# メンバ配列の基底がループ入口で1回だけ作られ、
# 本体では席レジスタとの加算で済むことと、機能が
# 不変なことを見る (設計は doc/licm.md)
cat > "$TMP/opt1.c" <<'EOF'
struct D { int pad[10]; int hist[256]; };
int row[64];
int synth(struct D *d, int slot) {
    int acc = 0;
    int di = 0;
    int soff = slot * 64;
    int tau = 0;
    while (tau < 16) {
        acc = acc + d->hist[soff + row[di]] + d->hist[soff + row[di] + 1];
        di = di + 1;
        soff = soff - 64;
        tau = tau + 1;
    }
    return acc;
}
struct D g;
int main(void) {
    int i;
    for (i = 0; i < 256; i++) g.hist[i] = i;
    for (i = 0; i < 64; i++) row[i] = i % 8;
    putc(65 + (synth(&g, 3) & 1));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/opt1.c" > "$TMP/opt1.bin" || fail "opt1: LICM の検証が訳せない"
check_tail "$TMP/opt1.bin" 'B' "opt1: LICM の機能"
"$IWAC" --kosaba --asari "$TMP/opt1.c" > "$TMP/opt1.txt"
sp1=$(grep -cE '^i sd 0 2 ' "$TMP/opt1.txt" || true)
if [ "$sp1" -le 12 ]; then
    echo "ok: opt1: スタック退避が $sp1 か所 (基底の退避が消えている)"
else
    echo "FAIL: opt1: スタック退避が $sp1 か所 (12以下の はず)"
    NG=1
fi

# --- 最適化ステップ2: 強さの低減 (アフィン形) ---
echo "== opt2: 強さの低減 (アフィン形の歩くポインタ) =="
# 添字 = A × 帰納変数 + 残り の形 (不変の残り・
# 読み出しの残り・逆向き) で機能が不変なことを
# 見る (設計は doc/strength.md)
cat > "$TMP/opt2.c" <<'EOF'
struct D { int pad[10]; int hist[512]; };
int cosq[512];
int row[64];
int cmv[16];
int synth(struct D *d, int slot, int r) {
    int acc = 0;
    int di = 0;
    int soff = slot * 64;
    int tau = 0;
    while (tau < 8) {
        acc = acc + d->hist[soff + row[di]];
        di = di + 1;
        soff = soff - 64;
        tau = tau + 1;
    }
    int k = 0;
    while (k < 8) {
        acc = acc + cosq[r * 32 + k] * cmv[15 - k];
        k = k + 1;
    }
    return acc;
}
struct D g;
int main(void) {
    int i;
    for (i = 0; i < 512; i++) { g.hist[i] = i % 7 + 1; cosq[i] = i % 5; }
    for (i = 0; i < 64; i++) row[i] = i % 8;
    for (i = 0; i < 16; i++) cmv[i] = i;
    putc(65 + (synth(&g, 7, 2) % 26));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/opt2.c" > "$TMP/opt2.bin" || fail "opt2: 強さの低減の検証が訳せない"
check_tail "$TMP/opt2.bin" 'E' "opt2: アフィン形の機能"

# --- 最適化ステップ4: 式評価の行き先指定 ---
echo "== opt4: 式評価の行き先指定 =="
# 代入と return が行き先レジスタへ直接作られ、
# 機能が不変なことを見る (設計は doc/dest-target.md)
cat > "$TMP/opt4.c" <<'EOF'
int arr[64];
int f(int x, int y) {
    int a = x + y;
    int b = arr[x] * 3;
    int c = -a;
    int d = b - c;
    return d + arr[y];
}
int main(void) {
    int i;
    for (i = 0; i < 64; i++) arr[i] = i % 9;
    putc(65 + (f(10, 20) % 26));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/opt4.c" > "$TMP/opt4.bin" || fail "opt4: 行き先指定の検証が訳せない"
check_tail "$TMP/opt4.bin" 'J' "opt4: 行き先指定の機能"

# --- 代数的恒等式の簡約 (定数の結合) ---
echo "== algebra: 代数的恒等式の簡約 =="
cat > "$TMP/algebra.c" <<'EOF'
int f(int x) {
    int a = (x + 3) + 5;
    int b = (x << 2) << 3;
    int c = (x & 255) & 15;
    int d = (x - 10) + 4;
    return a + b + c + d;
}
int main(void) {
    putc(65 + (f(100) % 26));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/algebra.c" > "$TMP/algebra.bin" || fail "algebra: 簡約の検証が訳せない"
check_tail "$TMP/algebra.bin" 'A' "algebra: 定数の結合の機能"

# --- v79: extern ---
echo "== v79: extern =="
cat > "$TMP/v79a.c" <<'EOF'
extern int counter;
int bump(void) { counter = counter + 1; return counter; }
EOF
cat > "$TMP/v79b.c" <<'EOF'
int counter = 41;
extern int bump(void);
int main(void) { return bump(); }
EOF
"$IWAC" --kosaba --elf "$TMP/v79a.c" > "$TMP/v79a.eo" || fail "v79: extern のオブジェクト化に失敗"
readelf -sW "$TMP/v79a.eo" | grep -q 'UND counter' || fail "v79: extern 変数が未定義シンボルにならない"
printf 'extern int x = 3;\nint main(void) { return x; }\n' > "$TMP/v79c.c"
"$IWAC" --bare "$TMP/v79c.c" >/dev/null 2>&1 && fail "v79: 初期値つき extern が通ってしまった"
echo "ok: v79: extern 変数は未定義シンボル、初期値つきはエラー"

# --- 定数伝播 ---
echo "== constprop: 定数伝播 =="
cat > "$TMP/constprop.c" <<'EOF'
int f(int x) {
    int k = 7;
    int m = -3;
    int a = x * k + m;
    return a + k;
}
int main(void) {
    putc(65 + (f(10) % 26));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/constprop.c" > "$TMP/constprop.bin" || fail "constprop: 定数伝播の検証が訳せない"
check_tail "$TMP/constprop.bin" 'W' "constprop: 定数伝播の機能"
# 負の定数と、型に収まらない定数は伝播しない
# (数ノードの負値はゼロ拡張され、切り詰め後の
# 値とも食い違うため)
"$IWAC" --bare 'int main() { long v = -1; putc(48 + (v < 0)); int32 s = 0x80000000; putc(48 + (s < 0)); return 0; }' > "$TMP/constprop2.bin"
check_tail "$TMP/constprop2.bin" 11 "constprop: 負の定数を伝播しない"
"$IWAC" --bare 'int main() { int16 h = 40000; putc(48 + (h < 0)); uint16 w = 70000; putc(48 + (w == 4464)); unsigned char c = 300; putc(48 + (c == 44)); return 0; }' > "$TMP/constprop3.bin"
check_tail "$TMP/constprop3.bin" 111 "constprop: 型に収まらない定数を伝播しない"
# else の中や for の初期化での再代入を見落とさない
"$IWAC" --bare 'int main() { int x = 5; if (1) { } else { x = 6; } putc(48 + x); int y = 5; if (0) { } else { y = 6; } putc(48 + y); int s = 0; int i = 5; for (i = 0; i < 3; i++) { s = s + i; } putc(48 + s); putc(48 + i); return 0; }' > "$TMP/constprop4.bin"
check_tail "$TMP/constprop4.bin" 5633 "constprop: else / for 初期化での再代入"
# 置き換えた定数は変数の型で演算する (型タグを
# 落とすと int32 の折り返しが消え、v60 の境界
# 一式が落ちた)。小さい幅と符号なしも同じ
"$IWAC" --bare 'int main() { int32 a = 2147483647; putc(48 + (a + 1 < 0)); int32 x = 65536; putc(48 + (x * x == 0)); int32 s = 1; putc(48 + ((s << 31) < 0)); int32 z = 100000; putc(48 + (z * z == 1410065408)); return 0; }' > "$TMP/constprop5.bin"
check_tail "$TMP/constprop5.bin" 1111 "constprop: int32 の折り返しを保つ"
"$IWAC" --bare 'int main() { int16 h = 32767; putc(48 + (h + 1 < 0)); uint16 w = 65535; putc(48 + (w + 1 == 0)); unsigned char c = 255; putc(48 + (c + 1 == 0)); uint32 u = 2147483647; putc(48 + (u + u + 2 == 0)); uint64 q = 5; putc(48 + (q > -1)); return 0; }' > "$TMP/constprop6.bin"
check_tail "$TMP/constprop6.bin" 00010 "constprop: 小さい幅は int へ昇格し、符号なしの型を保つ"
# インライン展開の複製でも型タグが付いて行くこと
cat > "$TMP/constprop7.c" <<'EOF'
int g(int y) {
    int32 a = 2147483647;
    if (a + 1 < 0) return y + 1;
    return y;
}
int main(void) {
    int s = 0;
    int i;
    for (i = 0; i < 3; i++) s = s + g(i);
    putc(48 + s);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/constprop7.c" > "$TMP/constprop7.bin"
check_tail "$TMP/constprop7.bin" 6 "constprop: インライン展開でも int32 の折り返しを保つ"
# --- 帰納変数の除去 ---
echo "== indelim: 帰納変数の除去 =="
cat > "$TMP/indelim.c" <<'EOF'
int a[64];
int f(int n) {
    int i = 0;
    int di = 5;
    int sum = 0;
    while (i < n) {
        sum = sum + a[di];
        di = di + 1;
        i = i + 1;
    }
    return sum + di + i;
}
int main(void) {
    int j = 0;
    while (j < 64) {
        a[j] = j;
        j = j + 1;
    }
    putc(65 + (f(10) % 26));
    putc(65 + (f(0) % 26));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/indelim.c" > "$TMP/indelim.bin" || fail "indelim: 帰納変数の除去の検証が訳せない"
check_tail "$TMP/indelim.bin" 'QF' "indelim: カウントダウンと出口復元の機能"

# 更新の後の読み・break、要素書き込みの値としての
# 読みがあるループは変換しない (2026-12-14、
# ie_walk が更新文で走査を打ち切っていた件の回帰)
cat > "$TMP/indelim2.c" <<'EOF'
int a[64];
int main(void) {
    int i = 0;
    int sum = 0;
    while (i < 100) {
        sum = sum + 1;
        i = i + 1;
        if (i >= 5)
            break;
    }
    putc(48 + sum);
    i = 0;
    sum = 0;
    while (i < 10) {
        if (i < 0)
            sum = sum + 100;
        else
            sum = sum + i;
        i = i + 1;
    }
    putc(48 + sum / 10);
    putc(48 + sum % 10);
    i = 0;
    while (i < 10) {
        a[0] = i;
        i = i + 1;
    }
    putc(48 + a[0]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/indelim2.c" > "$TMP/indelim2.bin" || fail "indelim: 回帰の検証が訳せない"
check_tail "$TMP/indelim2.bin" '5459' "indelim: 更新の後の読みがあるループは変換しない"

# 帰納変数除去の拡張 (for / i++ / 歩くポインタで覆われた終了判定変数 / 2べき歩幅 / 出口復元):
cat > "$TMP/indelim3.c" <<'EOF'
float dot_for(float *v, float *d, int n) {
    float acc = 0.0f;
    for (int i = 0; i < n; i++)
        acc += v[i] * d[i];
    return acc;
}
int sum_step2(int *a, int start, int bound, int le, int *out_i, int *out_j) {
    int s = 0;
    int i = start;
    int j = 10;
    if (le) {
        while (i <= bound) {
            s += a[i] + a[j];
            i = i + 2;
            j = j + 3;
        }
    } else {
        for (; i < bound; i = i + 2) {
            s += a[i] + a[j];
            j = j + 3;
        }
    }
    *out_i = i;
    *out_j = j;
    return s;
}
int sum_step4(int *a, int n, int *out_i) {
    int s = 0;
    int i = 1;
    while (i < n) {
        s += a[i];
        i = i + 4;
    }
    *out_i = i;
    return s;
}
void add_inplace(int *x, int *y, int n) {
    for (int i = 0; i < n; i++)
        x[i] = x[i] + y[i];
}
int uncovered_read(int *a, int n) {
    int s = 0;
    for (int i = 0; i < n; i++)
        s += a[i] + i;
    return s;
}
int main(void) {
    int ok = 1;
    float vf[6]; float df[6];
    for (int i = 0; i < 6; i++) { vf[i] = (float)(i + 1); df[i] = (float)((i + 1) * 2); }
    if (dot_for(vf, df, 6) != 182.0f || dot_for(vf, df, 0) != 0.0f || dot_for(vf, df, -3) != 0.0f) ok = 0;
    int a[40];
    for (int i = 0; i < 40; i++) a[i] = i + 1;
    int oi = 0, oj = 0;
    int s1 = sum_step2(a, 0, 6, 0, &oi, &oj);
    if (s1 != 51 || oi != 6 || oj != 19) ok = 0;
    if (sum_step2(a, 0, 5, 0, &oi, &oj) != 51 || oi != 6 || oj != 19) ok = 0;
    if (sum_step2(a, 4, 4, 0, &oi, &oj) != 0 || oi != 4 || oj != 10) ok = 0;
    if (sum_step2(a, 5, 4, 0, &oi, &oj) != 0 || oi != 5 || oj != 10) ok = 0;
    if (sum_step2(a, 5, 3, 0, &oi, &oj) != 0 || oi != 5 || oj != 10) ok = 0;
    if (sum_step2(a, 0, 4, 1, &oi, &oj) != 51 || oi != 6 || oj != 19) ok = 0;
    if (sum_step2(a, 0, 3, 1, &oi, &oj) != 29 || oi != 4 || oj != 16) ok = 0;
    if (sum_step2(a, 5, 4, 1, &oi, &oj) != 0 || oi != 5 || oj != 10) ok = 0;
    if (sum_step4(a, 10, &oi) != 18 || oi != 13) ok = 0;
    if (sum_step4(a, 1, &oi) != 0 || oi != 1) ok = 0;
    if (sum_step4(a, -2, &oi) != 0 || oi != 1) ok = 0;
    int x[5]; int y[5];
    for (int i = 0; i < 5; i++) { x[i] = i; y[i] = 10; }
    add_inplace(x, y, 5);
    for (int i = 0; i < 5; i++) if (x[i] != i + 10) ok = 0;
    if (uncovered_read(a, 5) != 25) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
EOF
"$IWAC" --bare "$TMP/indelim3.c" > "$TMP/indelim3.bin" || fail "indelim: 拡張の検証が訳せない"
check_tail "$TMP/indelim3.bin" 'Y' "indelim: for・i++・被覆終了変数・2べき歩幅・出口復元"
"$IWAC" --kosaba --asari "$TMP/indelim3.c" > "$TMP/indelim3.ias" || fail "indelim: .ias 生成に失敗"
python3 - "$TMP/indelim3.ias" <<'PY' || fail "indelim: dot_for がカウントダウン 8 命令ループになっていない"
import sys
lines = open(sys.argv[1]).read().splitlines()
insts = [l for l in lines if l.startswith("i ")]
meta = [l for l in lines if l.startswith("func dot_for ")]
_, _, start, cnt = meta[0].split()
body = insts[int(start):int(start)+int(cnt)]
assert any(l.startswith("i bge 0 0 ") for l in body), "countdown bge zero not emitted"
assert any("fmadd.s 8 " in l for l in body), "fmadd.s not emitted in dot_for"
PY
echo "ok: indelim: dot_for がカウントダウン + 歩くポインタ + fmadd.s で生成された"

# --- 容量レポート: --stats で使用量を集め、上限との余りを出す ---
# 合否ではなく点検のための表示。一括の代表 (nori 本体) と
# 断片 TU (各断片、iwac.h 込み) の両方を測り、項目ごとに
# 大きい方を採る (関数や再配置は断片側が縛る)。
# (段3で上限が TU 基準になり、iwac 自身の一括は上限
# 超えになったため、一括側は nori 本体で代表する)
"$IWAC" --kosaba --stats nori/nori.c libdashi/libdashi.c kosaba/kosaba_rt.c > /dev/null 2> "$TMP/cap-all.txt"
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    "$IWAC" --kosaba --elf --stats "src/$f.c" > /dev/null 2> "$TMP/cap-$f.txt"
done
capmax() {
    awk -v k="$1" '$1 == "stats" && $2 == k { if ($3 > m) m = $3 } END { print m + 0 }' "$TMP"/cap-*.txt "$TMP/cap-all.txt"
}
capmax2() {
    awk -v k="$1" '$1 == "stats" && $2 == k { if ($4 > m) m = $4 } END { print m + 0 }' "$TMP"/cap-*.txt "$TMP/cap-all.txt"
}
# frag プリセットの上限を src/01-head.c の caps_apply から読む。
# 表がポインタ化 (v65) されて以来、旧来の配列宣言を grep する
# 形では上限が取れず「/ ?」になっていた (2026-12-16 修正)
capof() {
    awk -v v="$1" '
        /PRESET_FRAG/ { infrag = 1 }
        /PRESET_BIG/ { infrag = 0 }
        infrag && $0 ~ v " = [0-9]" {
            line = $0
            sub(".*" v " = ", "", line)
            sub(";.*", "", line)
            print line
            exit
        }' src/01-head.c
}
capline() {
    # 使用量が上限の 9 割を超えたら警告を付ける (合否にはしない。
    # 上限に当たる前に気づくための表示)
    if [ -n "$3" ] && [ "$3" -gt 0 ]; then
        pct=$(( $2 * 100 / $3 ))
        warn=""
        if [ "$pct" -ge 90 ]; then warn="  <-- 上限の ${pct}%"; fi
        echo "capacity: $1 $2 / $3 (余り $(( $3 - $2 )), ${pct}%)$warn"
    else
        echo "capacity: $1 $2 / ?"
    fi
}
echo "--- 容量レポート (frag 上限に対する使用量 / 上限 / 余り) ---"
capline src "$(capmax src)" "$(capof cap_src)"
capline exp "$(capmax exp)" "$(capof cap_src)"
capline nodes "$(capmax nodes)" "$(capof cap_nodes)"
capline vars "$(capmax vars)" "$(capof cap_vars)"
capline funcs "$(capmax funcs)" "$(capof cap_funcs)"
capline arrays "$(capmax arrays)" "$(capof cap_arrs)"
capline sigs "$(capmax sigs)" "$(capof cap_sigs)"
capline arrinit "$(capmax arrinit)" "$(capof cap_arrpool)"
capline strings "$(capmax strings)" "$(capof cap_strs)"
capline strbytes "$(capmax2 strings)" "$(capof cap_strpool)"
capline typedefs "$(capmax typedefs)" "64"
capline structs "$(capmax structs)" "32"
capline smem "$(capmax smem)" "224"
capline insts "$(capmax insts)" "$(capof cap_insts)"
capline relocs "$(capmax relocs)" "$(capof cap_relocs)"
capline dfaddr "$(capmax dfaddr)" "$(capof cap_dfaddr)"
capline defs "$(capmax defs)" "$(capof cap_defs)"
capline labels "$(capmax labels)" "$(capof cap_labels)"
capline econ "$(capmax econ)" "$(capof cap_econ)"
capline sl "$(capmax sl)" "$(capof cap_sl)"
capline inls "$(capmax inls)" "$(capof cap_inls)"
capline xloops "$(capmax xloops)" "$(capof cap_xloops)"
capline xmods "$(capmax xmods)" "$(capof cap_xmods)"

# --- libdashi: 共通関数の束 ---
# ホストで小さなテストプログラムと一緒に組み、出力を見る
cat > "$TMP/ds_test.c" <<'DASHITEST'
#include <stdio.h>
int ds_strlen(char *s);
int ds_streq(char *a, char *b);
int ds_append(char *dst, int pos, char *src);
int ds_dec(char *buf, long v);
int ds_hex(char *buf, long v);
long ds_atoi(char *s);
int ds_hexval(int c);
void ds_puts(int fd, char *s);
void ds_putdec(int fd, long v);
int main(void) {
    char b[64];
    char dst[64];
    int p;
    p = 0;
    p = ds_append(dst, p, "ab");
    p = ds_append(dst, p, "cd");
    printf("%s %d %d %d\n", dst, ds_strlen(dst),
           ds_streq(dst, "abcd"), ds_streq(dst, "abc"));
    printf("%d %s\n", ds_dec(b, -12345), b);
    printf("%d %s\n", ds_hex(b, 6699), b);
    printf("%ld %d %d %d\n", ds_atoi("  -42x"),
           ds_hexval('f'), ds_hexval('F'),
           ds_hexval('z'));
    fflush(stdout);
    ds_puts(1, "puts-ok\n");
    ds_putdec(1, 777);
    printf("\n");
    return 0;
}
DASHITEST
if cc -std=c11 -O2 -o "$TMP/ds_test" "$TMP/ds_test.c" libdashi/libdashi.c 2>/dev/null; then
    "$TMP/ds_test" > "$TMP/ds_out.txt"
    cat > "$TMP/ds_expect.txt" <<'DASHIEXPECT'
abcd 4 1 0
6 -12345
4 1a2b
-42 15 15 -1
puts-ok
777
DASHIEXPECT
    cmp -s "$TMP/ds_expect.txt" "$TMP/ds_out.txt" || fail "libdashi: 関数の出力が期待と違う"
    echo "ok: libdashi: 文字列・数値変換・出力ヘルパ"
else
    echo "skip: libdashi (cc が無いため)"
fi

# --- v65: 上限のプリセット (--caps) ---
# 同じ入力への出力はプリセットに依らないことと、
# 小さいプリセットに入らない入力がクリーンに
# 失敗することを確かめる
cat > "$TMP/caps.c" <<'CAPSTEST'
int main(void) {
    int s = 0;
    for (int i = 0; i < 10; i++)
        s += i;
    return s;
}
CAPSTEST
"$IWAC" --bare "$TMP/caps.c" > "$TMP/caps-std.bin" || fail "v65: std でコンパイルできない"
for p in shirasu frag big; do
    "$IWAC" --bare --caps $p "$TMP/caps.c" > "$TMP/caps-$p.bin" || fail "v65: --caps $p でコンパイルできない"
    cmp -s "$TMP/caps-std.bin" "$TMP/caps-$p.bin" || fail "v65: --caps $p の出力が std と違う"
done
echo "ok: v65: --caps (shirasu / frag / big) の出力が std と一致"
# shirasu のソース上限 (約32KB) を超える入力は失敗する
{ echo 'int main(void) { return 0; }'; for i in $(seq 1 3000); do echo '/* 0123456789 */'; done; } > "$TMP/caps-big.c"
"$IWAC" --bare "$TMP/caps-big.c" > /dev/null || fail "v65: 大きいソースが std でコンパイルできない"
if "$IWAC" --bare --caps shirasu "$TMP/caps-big.c" > /dev/null 2>&1; then
    fail "v65: 大きいソースが --caps shirasu で通ってしまった"
fi
echo "ok: v65: --caps shirasu では上限を超えるソースが失敗する"
if "$IWAC" --bare --caps nosuch "$TMP/caps.c" > /dev/null 2>&1; then
    fail "v65: 存在しないプリセット名が通ってしまった"
fi
echo "ok: v65: 存在しないプリセット名はエラー"

# --- 段6: 断片プロファイル (小メモリでのセルフホスト) ---
# iwac 本体と nori を「断片1つ分の容量」に絞ったプロファイルで
# 作り、静的データが判定 (iwac はアリーナ拡張後の 1.5MB、
# nori は 1MB) 未満に収まることと、容量だけが違う
# こと (オブジェクト/リンク結果の一致) を確かめる。スクリプト
# 自身が判定して止まるので、ここでは成功したかだけを見る
if [ -n "$RISCV_CC" ]; then
    (cd kosaba && CC="$RISCV_CC" ./build-frag.sh > "$TMP/frag-iwac.log" 2>&1) || fail "段6: iwac の断片プロファイルに失敗"
    echo "ok: 段6: iwac 断片プロファイル (データ 1.5MB 未満、全断片のオブジェクト一致)"
    (cd nori && ./build-frag.sh > "$TMP/frag-nori.log" 2>&1) || fail "段6: nori の断片プロファイルに失敗"
    echo "ok: 段6: nori 断片プロファイル (データ 1MB 未満、リンク結果一致)"
else
    echo "skip: 段6: 断片プロファイル (RISC-V 用 gcc が無いため)"
fi

# --- 小容量ビルド「shirasu」(K210 プロファイル、v15 の節と同じ流儀) ---
# RISC-V 用 gcc が見つかるときだけ、kosaba/iwac-shirasu.elf が
# 作れて、データ量が 1MB に収まることを確かめる (スクリプト
# 自身が「標準と小容量でコンパイル結果が一致」も確認する。
# OS 上での実行確認は統合検証として別途実施)
if [ -n "$RISCV_CC" ]; then
    (cd kosaba && CC="$RISCV_CC" ./build-shirasu.sh >/dev/null 2>&1) || fail "小容量ビルド (shirasu) に失敗"
    memsz=$(readelf -l kosaba/iwac-shirasu.elf | grep -A1 'LOAD.*0x0000000040200000' | tail -1 | awk '{print $2}')
    [ -n "$memsz" ] || fail "小容量ビルド (shirasu): データセグメントが読めない"
    dec=$(printf '%d' "$memsz")
    [ "$dec" -lt 1048576 ] || fail "小容量ビルド (shirasu): データが 1MB を超えている ($dec バイト)"
    echo "ok: 小容量ビルド (shirasu): iwac-shirasu.elf のデータ $dec バイト (1MB 未満)"
else
    echo "skip: 小容量ビルド (shirasu、RISC-V 用 gcc が無いため)"
fi

# --- v63: データ配置のアライメント (doc/data-align.md) ---
# グローバル配列の先頭・配列領域の基底と締めを 8 バイト
# 境界に揃える。ずれると実機 (K210) でワードアクセスが
# misaligned のトラップエミュレーションに落ちる
# (synth のバイトパック問題の根)。ベアメタルではデータ
# 開始がコード長次第なので、プール先頭の文字列からの
# 相対位置で確かめる (kosaba では基底がページ境界
# なので相対 = 絶対)
cat > "$TMP/v63a.c" <<'EOF'
char c1[3] = { 1, 2, 3 };
int32 w1[4] = { 10, 20, 30, 40 };
char c2[5] = { 1, 2, 3, 4, 5 };
int64 q1[2] = { 100, 200 };
int32 w2[3];
int gv = 7;
char *msg = "ABCDE";
int bad = 0;
long base = 0;
void chk(long p) { if ((p - base) % 8 != 0) bad = 1; }
int main() {
    base = (long)msg;
    chk((long)c1);
    chk((long)w1);
    chk((long)c2);
    chk((long)q1);
    chk((long)w2);
    chk((long)&gv);
    int s = c1[0] + c1[2] + w1[0] + w1[3] + c2[4] + (int)q1[0] + (int)q1[1] + gv + msg[1];
    if (bad) { putc(66); return 0; }
    if (s != 432) { putc(67); return 0; }
    putc(65);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v63a.c" > "$TMP/v63a.bin" || fail "v63: ベアメタルのコンパイルに失敗"
check_tail "$TMP/v63a.bin" "A" "v63: 全配列とグローバルが 8 境界 (ベアメタル実行時)"
# kosaba 側は一括と nori 経由のバイト一致で両経路の配置が
# 同じことを確かめ、データ像の詰め物をバイト列でも見る
cat > "$TMP/v63b.c" <<'EOF'
char c1[3] = { 1, 2, 3 };
int32 w1[4] = { 10, 20, 30, 40 };
char c2[5] = { 1, 2, 3, 4, 5 };
int64 q1[2] = { 100, 200 };
char *msg = "ABCDE";
int main() { return w1[0] + (int)q1[0] + msg[1]; }
EOF
"$IWAC" --kosaba "$TMP/v63b.c" > "$TMP/v63b-one.elf" || fail "v63: 一括 (kosaba) に失敗"
if [ -x "$TMP/nori" ]; then
    "$IWAC" --kosaba --elf "$TMP/v63b.c" > "$TMP/v63b.eo" || fail "v63: オブジェクト化に失敗"
    "$TMP/nori" "$TMP/v63b.eo" > "$TMP/v63b.elf" || fail "v63: nori リンクに失敗"
    cmp -s "$TMP/v63b-one.elf" "$TMP/v63b.elf" || fail "v63: nori と一括 (kosaba) で配置が違う"
    hex=$(od -An -tx1 -v "$TMP/v63b.elf" | tr -d ' \n')
    case "$hex" in
        *4142434445000000010203*) : ;;
        *) fail "v63: 文字列プールの後ろの詰め物が無い" ;;
    esac
    case "$hex" in
        *01020300000000000a000000140000001e0000002800*) : ;;
        *) fail "v63: c1 と w1 の間の詰め物が無い" ;;
    esac
    case "$hex" in
        *010203040500000064000000000000*) : ;;
        *) fail "v63: c2 と q1 の間の詰め物が無い" ;;
    esac
    echo "ok: v63: nori と一括 (kosaba) の両経路で配列が 8 境界"
else
    echo "skip: v63: nori 経路 (nori が組み立てられなかったため)"
fi

# --- libdashi フォント (doc/libdashi.md) ---
# 字形データと ds_glyph の対応を、ホスト実行の
# ASCII アートで検品する (A・a・z・~ と、範囲外の
# DEL が空白になること)。kosaba 側は消費者
# プログラムのコンパイルで確かめる
cat > "$TMP/dsfont.c" <<'EOF'
#include <stdio.h>
char *ds_glyph(int c);
int main() {
    const char *probe;
    int i, col, row;
    probe = "Aaz~\177";
    for (i = 0; probe[i]; i++) {
        char *g;
        g = ds_glyph(probe[i]);
        for (row = 0; row < 7; row++) {
            for (col = 0; col < 5; col++)
                putchar((g[col] >> (6 - row)) & 1 ? '#' : '.');
            putchar('\n');
        }
    }
    return 0;
}
EOF
if cc -std=c11 -O2 -o "$TMP/dsfont" "$TMP/dsfont.c" libdashi/dsfont.c 2>/dev/null; then
    out=$("$TMP/dsfont")
    want='.###.
#...#
#...#
#####
#...#
#...#
#...#
.....
.....
.###.
....#
.####
#...#
.####
.....
.....
#####
...#.
..#..
.#...
#####
.....
.....
.##.#
#..#.
.....
.....
.....
.....
.....
.....
.....
.....
.....
.....'
    [ "$out" = "$want" ] || fail "libdashi フォント: 字形が期待と違う"
    echo "ok: libdashi フォント: 字形と ds_glyph の対応 (ホスト実行)"
else
    echo "skip: libdashi フォント: ホスト確認 (cc が無いため)"
fi
cat > "$TMP/dsfont-k.c" <<'EOF'
char *ds_glyph(int c);
int main() {
    char *g;
    g = ds_glyph(65);
    return g[0] + g[4];
}
EOF
"$IWAC" --kosaba "$TMP/dsfont-k.c" libdashi/libdashi.c libdashi/dsfont.c kosaba/kosaba_rt.c > "$TMP/dsfont.elf" || fail "libdashi フォント: kosaba コンパイルに失敗"
echo "ok: libdashi フォント: kosaba コンパイル"

# --- v64: 修飾子 (static / volatile / const、doc/qualifiers.md) ---
# 関数内 static: 呼び出しをまたいで残り、初期化は1回だけ。
# 関数ごとに別物で、大域の同名を隠し、再帰でも実体は1つ
cat > "$TMP/v64a.c" <<'EOF'
int count;
int next() { static int count = 10; count = count + 1; return count; }
int next2() { static int count = 100; count = count + 1; return count; }
int depth() { static int d = 0; d = d + 1; if (d < 3) depth(); return d; }
int main() {
    putc(48 + (next() == 11));
    putc(48 + (next() == 12));
    putc(48 + (next2() == 101));
    putc(48 + (count == 0));
    putc(48 + (depth() == 3));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v64a.c" > "$TMP/v64a.bin"
check_tail "$TMP/v64a.bin" '11111' "v64: 関数内 static (永続・関数ごと・隠蔽・再帰)"

# 関数内 static 配列 (初期化子つき、変更も残る)
cat > "$TMP/v64b.c" <<'EOF'
int get(int i) { static int tbl[3] = {7, 8, 9}; tbl[1] = tbl[1] + 1; return tbl[i]; }
int main() {
    putc(48 + (get(1) == 9));
    putc(48 + (get(1) == 10));
    putc(48 + (get(0) == 7));
    putc(48 + (get(2) == 9));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v64b.c" > "$TMP/v64b.bin"
check_tail "$TMP/v64b.bin" '1111' "v64: 関数内 static 配列 (初期化子つき)"
check_error 'int f() { static int x = 1; static int x = 2; return x; } int main() { return f(); }' "v64: static 局所の初期化子つき二重定義"

# ファイル範囲 static: .eo / Asari 経由でも一括とバイト一致
cat > "$TMP/v64s.c" <<'EOF'
static int helper(void) { return 3; }
static int val = 40;
static int tbl[2] = {1, 2};
int getv(void) { return helper() + val + tbl[1]; }
EOF
cat > "$TMP/v64m.c" <<'EOF'
int getv(void);
int main(void) { putc(48 + (getv() == 45)); return 0; }
EOF
elf_check 静的変数 "$TMP/v64s.c" "$TMP/v64m.c"
echo "ok: v64: ファイル範囲 static の ELF オブジェクトが一括と一致"
asari_check 静的変数 "$TMP/v64s.c"
echo "ok: v64: ファイル範囲 static の Asari 出力が内部 encode と一致"

# ファイル範囲 static: 2つの TU に同名を置いても衝突しない。
# リンクが通ること自体が衝突なしの証拠で、片側ずつの
# 一括とのバイト一致で「自分の static を見ている」も確かめる
cat > "$TMP/v64ta.c" <<'EOF'
static int helper(void) { return 3; }
static int val = 40;
int geta(void) { return helper() + val; }
EOF
cat > "$TMP/v64tb.c" <<'EOF'
static int helper(void) { return 100; }
static int val = 1;
int getb(void) { return helper() + val; }
EOF
cat > "$TMP/v64tm.c" <<'EOF'
int geta(void);
int getb(void);
int main(void) {
    putc(48 + (geta() == 43));
    putc(48 + (getb() == 101));
    return 0;
}
EOF
cat > "$TMP/v64ma.c" <<'EOF'
int geta(void);
int main(void) { putc(48 + (geta() == 43)); return 0; }
EOF
cat > "$TMP/v64mb.c" <<'EOF'
int getb(void);
int main(void) { putc(48 + (getb() == 101)); return 0; }
EOF
printf 'void kosaba_flush();\n' > "$TMP/v64pre.c"
"$IWAC" --kosaba --elf "$TMP/v64pre.c" "$TMP/v64ta.c" > "$TMP/v64ta.eo" || fail "v64: a 側の .eo 出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v64pre.c" "$TMP/v64tb.c" > "$TMP/v64tb.eo" || fail "v64: b 側の .eo 出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v64pre.c" "$TMP/v64tm.c" > "$TMP/v64tm.eo" || fail "v64: main 側の .eo 出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v64pre.c" "$TMP/v64ma.c" > "$TMP/v64ma.eo" || fail "v64: ma 側の .eo 出力に失敗"
"$IWAC" --kosaba --elf "$TMP/v64pre.c" "$TMP/v64mb.c" > "$TMP/v64mb.eo" || fail "v64: mb 側の .eo 出力に失敗"
"$IWAC" --kosaba --elf kosaba/kosaba_rt.c > "$TMP/v64rt.eo" || fail "v64: rt の .eo 出力に失敗"
"$TMP/nori" "$TMP/v64ta.eo" "$TMP/v64tb.eo" "$TMP/v64tm.eo" "$TMP/v64rt.eo" > "$TMP/v64tab.elf" || fail "v64: 同名 static を持つ2つの TU のリンクが衝突した"
echo "ok: v64: 同名のファイル範囲 static が TU をまたいで衝突しない"
"$IWAC" --kosaba "$TMP/v64pre.c" "$TMP/v64ta.c" "$TMP/v64ma.c" kosaba/kosaba_rt.c > "$TMP/v64a1.elf" || fail "v64: a 側の一括に失敗"
"$TMP/nori" "$TMP/v64ta.eo" "$TMP/v64ma.eo" "$TMP/v64rt.eo" > "$TMP/v64a2.elf" || fail "v64: a 側のリンクに失敗"
cmp -s "$TMP/v64a1.elf" "$TMP/v64a2.elf" || fail "v64: a 側のリンク結果が一括と違う (他人の static を見ている?)"
"$IWAC" --kosaba "$TMP/v64pre.c" "$TMP/v64tb.c" "$TMP/v64mb.c" kosaba/kosaba_rt.c > "$TMP/v64b1.elf" || fail "v64: b 側の一括に失敗"
"$TMP/nori" "$TMP/v64tb.eo" "$TMP/v64mb.eo" "$TMP/v64rt.eo" > "$TMP/v64b2.elf" || fail "v64: b 側のリンクに失敗"
cmp -s "$TMP/v64b1.elf" "$TMP/v64b2.elf" || fail "v64: b 側のリンク結果が一括と違う (他人の static を見ている?)"
echo "ok: v64: 各 TU が自分のファイル範囲 static を参照する"

# volatile: MMIO のポーリングの形がコンパイルできて動く
"$IWAC" --bare 'void uputc(char c) { volatile char *lsr = (volatile char *)0x10000005; while ((*lsr & 32) == 0) { } *0x10000000 = c; } uputc(86);' > "$TMP/v64v.bin"
check_tail "$TMP/v64v.bin" 'V' "v64: volatile ポインタで UART の LSR をポーリング"

# volatile: 局所変数がレジスタに保持されず、書き込みが
# 毎回メモリへ出る (.ias の sw の数で見る。int は
# LP64 で 4 バイト。非 volatile の同じ形は
# レジスタ保持で sw がずっと少ない)
cat > "$TMP/v64vol.c" <<'EOF'
int f(void) { volatile int x; x = 0; x = x + 1; x = x + 1; x = x + 1; x = x + 1; x = x + 1; return x; }
int main(void) { return f(); }
EOF
cat > "$TMP/v64nov.c" <<'EOF'
int f(void) { int x; x = 0; x = x + 1; x = x + 1; x = x + 1; x = x + 1; x = x + 1; return x; }
int main(void) { return f(); }
EOF
"$IWAC" --kosaba --asari "$TMP/v64vol.c" > "$TMP/v64vol.ias" || fail "v64: volatile 側の .ias 出力に失敗"
"$IWAC" --kosaba --asari "$TMP/v64nov.c" > "$TMP/v64nov.ias" || fail "v64: 非 volatile 側の .ias 出力に失敗"
vsd=$(grep -c '^i sw ' "$TMP/v64vol.ias")
nsd=$(grep -c '^i sw ' "$TMP/v64nov.ias")
[ "$vsd" -ge $((nsd + 4)) ] || fail "v64: volatile 局所の書き込みがメモリへ出ていない (sw $vsd vs $nsd)"
echo "ok: v64: volatile 局所はレジスタに保持されない (sw $vsd vs $nsd)"

# const: 宣言初期化と読みは通り、直接の書き込みはエラー
"$IWAC" --bare 'const int x = 65; int main() { putc(x); return 0; }' > "$TMP/v64c.bin"
check_tail "$TMP/v64c.bin" 'A' "v64: const の宣言初期化と読み"
check_error 'const int x = 3; int main() { x = 4; return 0; }' "v64: const 変数への代入"
check_error 'const int x = 3; int main() { x++; return 0; }' "v64: const 変数への ++"
check_error 'const int x = 3; int main() { x += 1; return 0; }' "v64: const 変数への複合代入"
check_error 'int main() { const int *p; int y; p = &y; *p = 9; return 0; }' "v64: const な指す先への書き込み"
check_error 'const int a[2] = {1, 2}; int main() { a[0] = 3; return 0; }' "v64: const 配列の要素への書き込み"

# typedef の修飾子: const は引き継がれ、static はエラー
"$IWAC" --bare 'typedef const int cint; cint x = 66; int main() { putc(x); return 0; }' > "$TMP/v64t.bin"
check_tail "$TMP/v64t.bin" 'B' "v64: typedef の修飾子 (const) が引き継がれる"
check_error 'typedef static int sint; sint x;' "v64: typedef への static"


# --- 比較の和のチェーン (2026-11-30 の調査の守り) ---
# 括弧つき比較を + でつないだ和が、項の数と一致すること。
# かつて「4 項で 3 になる」と記録されたが、残っていた
# 当時のスクラッチ (d1〜d5) と 19 通りの形の再試行では
# 再現しなかった (当時のテスト側の条件違いの可能性が
# 高い)。形を固定して守る
cat > "$TMP/cmpsum.c" <<'EOF'
int count;
int next(void) { static int count = 10; count = count + 1; return count; }
int next2(void) { static int count = 100; count = count + 1; return count; }
int main(void) {
    int a = 11;
    int b = 12;
    int c = 101;
    int d = 7;
    putc(48 + ((a == 11) + (b == 12) + (c == 101) + (d == 7)));
    int e = (next() == 11) + (next() == 12) + (next2() == 101) + (count == 0);
    putc(48 + e);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/cmpsum.c" > "$TMP/cmpsum.bin"
check_tail "$TMP/cmpsum.bin" '44' "比較の和のチェーン (4項・呼び出し込み)"


# --- v66: 可変長引数 (doc/varargs.md) ---
# 呼び出しは B 方式の引数領域に寄せ、va_start /
# va_arg / va_end は組み込み。名前なし引数は既定の
# 格上げ (小さい型は int32、double はそのまま)
cat > "$TMP/v66a.c" <<'EOF'
int sum(int n, ...) {
    char *ap;
    int s;
    int i;
    s = 0;
    va_start(ap, n);
    for (i = 0; i < n; i++)
        s = s + va_arg(ap, int);
    va_end(ap);
    return s;
}
int main() {
    putc(48 + (sum(3, 10, 20, 30) == 60));
    putc(48 + (sum(0) == 0));
    putc(48 + (sum(1, 42) == 42));
    putc(48 + (sum(4, 1, 2, 3, 4) == 10));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v66a.c" > "$TMP/v66a.bin"
check_tail "$TMP/v66a.bin" '1111' "v66: 可変長引数の基本 (0個〜複数個)"

cat > "$TMP/v66b.c" <<'EOF'
long mkbig() { long b; b = 1000000; b = b * 1000000 + 12345; return b; }
long bits_of(double d) { return *(long *)&d; }
int mix(int n, ...) {
    char *ap;
    int r;
    va_start(ap, n);
    r = 0;
    if (va_arg(ap, int) == 200) r = r + 1;
    if (va_arg(ap, int) == -5) r = r + 2;
    if (va_arg(ap, long) == mkbig()) r = r + 4;
    if (va_arg(ap, int) == -7) r = r + 8;
    va_end(ap);
    return r;
}
int withstr(int n, ...) {
    char *ap;
    char *s;
    double d;
    va_start(ap, n);
    s = va_arg(ap, char *);
    d = va_arg(ap, double);
    va_end(ap);
    if (s[0] != 'x') return 0;
    if (bits_of(d) != bits_of(1.5)) return 0;
    return 1;
}
int main() {
    char c;
    short h;
    c = 200; h = -5;
    putc(48 + (mix(4, c, h, mkbig(), -7) == 15));
    putc(48 + withstr(2, "xyz", 1.5));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v66b.c" > "$TMP/v66b.bin"
check_tail "$TMP/v66b.bin" '11' "v66: 格上げ (char 200 / int16 -5) と long / ポインタ / double"

cat > "$TMP/v66c.c" <<'EOF'
int vput(char *ap) {
    int a;
    int b;
    a = va_arg(ap, int);
    b = va_arg(ap, int);
    return a * 100 + b;
}
int fmt(int n, ...) {
    char *ap;
    int r;
    va_start(ap, n);
    r = vput(ap);
    va_end(ap);
    return r;
}
int first(int n, ...) {
    char *ap;
    int r;
    va_start(ap, n);
    r = va_arg(ap, int);
    va_end(ap);
    return r;
}
int main() {
    int (*fp)(int, ...);
    fp = fmt;
    putc(48 + (fmt(2, 3, 25) == 325));
    putc(48 + (fp(2, 7, 9) == 709));
    putc(48 + (first(1, first(1, 55)) == 55));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v66c.c" > "$TMP/v66c.bin"
check_tail "$TMP/v66c.bin" '111' "v66: va_list を受け取るヘルパ、関数ポインタ経由、入れ子の呼び出し"

cat > "$TMP/v66d.c" <<'EOF'
void putnum(int v) {
    if (v >= 10) putnum(v / 10);
    putc(48 + v % 10);
}
void print(char *fmt, ...) {
    char *ap;
    int i;
    va_start(ap, fmt);
    for (i = 0; fmt[i]; i++) {
        if (fmt[i] != '%') { putc(fmt[i]); continue; }
        i++;
        if (fmt[i] == 'd') putnum(va_arg(ap, int));
        else if (fmt[i] == 's') {
            char *s;
            int j;
            s = va_arg(ap, char *);
            for (j = 0; s[j]; j++) putc(s[j]);
        } else if (fmt[i] == 'c') putc(va_arg(ap, int));
        else if (fmt[i] == '%') putc('%');
    }
    va_end(ap);
}
int main() {
    print("[%d|%s|%c|%%]", 42, "hi", 65);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v66d.c" > "$TMP/v66d.bin"
check_tail "$TMP/v66d.bin" '[42|hi|A|%]' "v66: printf もどき (%d %s %c %%)"

# 分割コンパイル: 可変長関数の定義と呼び出しが別 TU
cat > "$TMP/v66s.c" <<'EOF'
int sum(int n, ...) {
    char *ap;
    int s;
    int i;
    s = 0;
    va_start(ap, n);
    for (i = 0; i < n; i++)
        s = s + va_arg(ap, int);
    va_end(ap);
    return s;
}
EOF
cat > "$TMP/v66m.c" <<'EOF'
int sum(int n, ...);
int main(void) { putc(48 + (sum(3, 10, 20, 30) == 60)); return 0; }
EOF
elf_check 可変長 "$TMP/v66s.c" "$TMP/v66m.c"
echo "ok: v66: 可変長関数の ELF オブジェクトが一括と一致"

check_error 'int f(int n, ...) { char *ap; va_start(ap, n); return va_arg(ap, char); } int main() { return f(1, 65); }' "v66: va_arg で小さい型"
check_error 'int f(int n) { char *ap; va_start(ap, n); return n; } int main() { return f(1); }' "v66: va_start を非可変長関数で"
check_error 'int f(int n, int m, ...) { char *ap; va_start(ap, n); return n; } int main() { return f(1, 2, 3); }' "v66: va_start の第2引数が最後の引数でない"
check_error 'int f(int n, int m, ...) { return n + m; } int main() { return f(1); }' "v66: 名前つきより少ない呼び出し"
check_error 'struct S { int a; int b; }; int f(struct S s, ...) { return s.a; } int main() { struct S s; return f(s, 1); }' "v66: 可変長関数に構造体の引数"
check_error 'int f(...) { return 0; } int main() { return f(1); }' "v66: 名前つき無しの ..."
check_error 'int f(int n, ...); int f(int n) { return n; } int main() { return f(1, 2); }' "v66: 宣言と定義で可変長の有無が違う"
check_error 'struct S { int a; }; int f(int n, ...) { char *ap; va_start(ap, n); return va_arg(ap, int); } int main() { struct S s; s.a = 1; return f(1, s); }' "v66: 名前なし引数に構造体の値"
check_error 'struct S { int a; }; int f(int n, ...) { char *ap; va_start(ap, n); return va_arg(ap, struct S).a; } int main() { return f(1, 2); }' "v66: va_arg で構造体"
check_error 'int f(int n, ...) { long ap; va_start(ap, n); return n; } int main() { return f(1, 2); }' "v66: va_list がポインタでない"

# --- v67: ビットフィールド (設計は doc/bitfields.md) ---
cat > "$TMP/v67a.c" <<'EOF'
struct E { unsigned : 4; unsigned a: 2; unsigned : 0; unsigned b: 2; };
struct F { uint32 a: 30; uint32 b: 3; };
struct G { uint32 a: 30; uint32 b: 2; };
struct H { char a: 3; long big: 40; unsigned c: 4; };
union  U { uint32 a: 5; char c; long l; };
int main() {
    putc(48 + (sizeof(struct E) == 8));
    putc(48 + (sizeof(struct F) == 8));
    putc(48 + (sizeof(struct G) == 4));
    putc(48 + (sizeof(struct H) == 24));
    putc(48 + (sizeof(union U) == 8));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v67a.c" > "$TMP/v67a.bin"
check_tail "$TMP/v67a.bin" '11111' "v67: レイアウト (共有・次のユニット・詰め物・union)"

cat > "$TMP/v67b.c" <<'EOF'
struct F { uint32 a: 5; uint32 b: 3; int32 s: 4; uint32 c: 20; };
struct L { long big: 40; unsigned tail: 4; };
int main() {
    struct F f;
    struct F g = { 17, 5, -3, 70000 };
    struct L l;
    int ok = 1;
    f.a = 17; f.b = 5; f.s = -3; f.c = 70000;
    if (f.a != 17 || f.b != 5 || f.s != -3 || f.c != 70000) ok = 0;
    f.b = 9;
    if (f.b != 1 || f.a != 17) ok = 0;
    f.a = f.a + 2;
    if (f.a != 19) ok = 0;
    f.c++;
    if (f.c != 70001) ok = 0;
    if (++f.b != 2) ok = 0;
    if (f.b-- != 2) ok = 0;
    if (f.b != 1) ok = 0;
    if (g.a != 17 || g.b != 5 || g.s != -3 || g.c != 70000) ok = 0;
    l.big = 268435456; l.big = l.big * 4096 + 12345;
    if (l.big != 12345) ok = 0;
    l.tail = 15;
    if (l.tail != 15 || l.big != 12345) ok = 0;
    l.big = -1;
    if (l.big != -1) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v67b.c" > "$TMP/v67b.bin"
check_tail "$TMP/v67b.bin" 'Y' "v67: 読み書き (隣・切断・符号・初期化子・40ビット)"

cat > "$TMP/v67c.c" <<'EOF'
struct F { uint32 a: 5; uint32 b: 3; };
union X { struct F f; uint32 raw; };
int main() {
    union X u;
    struct F arr[3];
    struct F *p = &arr[1];
    int ok = 1;
    u.raw = 17 + 5 * 32;
    if (u.f.a != 17 || u.f.b != 5) ok = 0;
    u.f.a = 9;
    if (u.raw != 9 + 5 * 32) ok = 0;
    arr[0].a = 1; arr[1].a = 2; arr[2].a = 3;
    arr[1].b = 7;
    if (arr[0].a != 1 || arr[1].a != 2 || arr[2].a != 3) ok = 0;
    if (arr[1].b != 7) ok = 0;
    p->a = 20;
    if (arr[1].a != 20) ok = 0;
    p->b++;
    if (p->b != 0) ok = 0;
    putc(ok ? 'Y' : 'N');
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v67c.c" > "$TMP/v67c.bin"
check_tail "$TMP/v67c.bin" 'Y' "v67: union の重なり・配列・-> "

# 分割コンパイル: ビットフィールドの構造体を別 TU で使う
cat > "$TMP/v67s.c" <<'EOF'
struct BF { uint32 a: 5; uint32 b: 3; };
int bf_sum(struct BF *p) { return p->a + p->b; }
EOF
cat > "$TMP/v67m.c" <<'EOF'
struct BF { uint32 a: 5; uint32 b: 3; };
int bf_sum(struct BF *p);
int main() {
    struct BF s;
    s.a = 10; s.b = 3;
    putc(bf_sum(&s) == 13 ? 'Y' : 'N');
    return 0;
}
EOF
elf_check ビットフィールド "$TMP/v67s.c" "$TMP/v67m.c"
echo "ok: v67: ビットフィールドの ELF オブジェクトが一括と一致"

# 回帰: -> の読み 2 つを二項演算で組むと、旧版では
# subtree_has_call が無限再帰して iwac が落ちた
# (MEMBER の rhs は ./-> の印で子のノード番号では
# ない。v55 からある素の欠陥で、v67 の分割テストが
# 初めて踏んだ)。素の構造体でも起きる
cat > "$TMP/v67r.c" <<'EOF'
struct PS { uint32 a; uint32 b; };
int ps_sum(struct PS *p) { return p->a + p->b; }
int main() {
    struct PS s;
    s.a = 10; s.b = 3;
    putc(ps_sum(&s) == 13 ? 'Y' : 'N');
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v67r.c" > "$TMP/v67r.bin"
check_tail "$TMP/v67r.bin" 'Y' "v67: -> の読み 2 つの二項演算 (回帰)"

check_error 'struct E { uint32 a: 33; }; int main() { return 0; }' "v67: 幅が型より大きい"
check_error 'struct E { uint32 a: 3; }; int main() { struct E e; uint32 *p = &e.a; return 0; }' "v67: ビットフィールドの住所"
check_error 'struct E { double d: 3; }; int main() { return 0; }' "v67: double のメンバに幅"
check_error 'struct E { uint32 a: 0; }; int main() { return 0; }' "v67: 名前つきの幅 0"
check_error 'struct E { int *p: 3; }; int main() { return 0; }' "v67: ポインタのメンバに幅"

# 回帰: 命令表の上限を超えたとき、旧版では落ちた分岐の
# 番号 (cap_insts) をパッチの鎖に繋いでしまい、鎖が
# 自分自身を指して iwac が回り続けた (v67 の断片
# コンパイルで発覚)。上限超えの後ろに条件分岐・
# if/else・三項演算子・switch を置いたソースで、
# 止まらずに「命令が多すぎます」で終わることを見る。
# timeout で囲むのは、回帰したときにスイートごと
# 止まらないようにするため
{
    echo 'int g;'
    echo 'int h(int a, int b, int c, int d, int e, int f, int i, int j) { return a + b; }'
    echo 'int main() {'
    i=0; while [ $i -lt 620 ]; do echo 'g = h(g, g, g, g, g, g, g, g);'; i=$((i + 1)); done
    echo 'while (g > 0 && g < 100) { g = g - 1; }'
    echo 'if (g == 0) { g = 1; } else { g = 2; }'
    echo 'g = (g > 1) ? 10 : 20;'
    echo 'switch (g) { case 10: g = 3; break; case 20: g = 4; break; default: g = 5; break; }'
    echo 'return g; }'
} > "$TMP/ovf.c"
if timeout 30 "$IWAC" --bare "$TMP/ovf.c" > "$TMP/ovf.bin" 2> "$TMP/ovf.err"; then
    fail "上限超え: エラーになるはずが成功してしまった"
fi
grep -q '命令が多すぎます' "$TMP/ovf.err" || fail "上限超え: 「命令が多すぎます」で終わらなかった (止まったか別の失敗)"
[ ! -s "$TMP/ovf.bin" ] || fail "上限超え: エラーなのにバイナリが出力された"
echo "ok: 命令表の上限超えは止まらずにエラーで終わる (回帰)"

# --- v68: goto とラベル (設計は doc/goto.md) ---
cat > "$TMP/v68a.c" <<'EOF'
int sumto(int n) {
    int i;
    int s;
    s = 0;
    i = 0;
loop:
    if (i >= n)
        goto done;
    s = s + i;
    i++;
    goto loop;
done:
    return s;
}
int main() {
    int r = sumto(5);
    putc(48 + r / 10);
    putc(48 + r % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68a.c" > "$TMP/v68a.bin"
check_tail "$TMP/v68a.bin" '10' "v68: 後方ジャンプのループと前方ジャンプ"

cat > "$TMP/v68b.c" <<'EOF'
int find() {
    int i;
    int j;
    for (i = 1; i <= 5; i++) {
        for (j = 1; j <= 5; j++) {
            if (i * j == 12)
                goto found;
        }
    }
    return -1;
found:
    return i * 10 + j;
}
int cleanup(int mode) {
    int r = 0;
    if (mode == 1)
        goto fail;
    r = 5;
    if (mode == 2)
        goto fail;
    return r;
fail:
    return 90 + r;
}
int main() {
    int a = find();
    putc(48 + a / 10);
    putc(48 + a % 10);
    int b = cleanup(2);
    putc(48 + b / 10);
    putc(48 + b % 10);
    int c = cleanup(0);
    putc(48 + c);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68b.c" > "$TMP/v68b.bin"
check_tail "$TMP/v68b.bin" '34955' "v68: 二重ループの脱出と後始末へのジャンプ"

cat > "$TMP/v68c.c" <<'EOF'
int main() {
    int n = 0;
    goto mid;
    while (n < 100) {
        putc(88);
mid:
        n++;
        if (n < 3)
            goto mid2;
        goto out;
mid2:
        putc(48 + n);
    }
out:
    putc(48 + n);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68c.c" > "$TMP/v68c.bin"
check_tail "$TMP/v68c.bin" '1X2X3' "v68: ループの中へのジャンプ"

cat > "$TMP/v68d.c" <<'EOF'
int a(int x) {
    if (x)
        goto end;
    return 1;
end:
    return 2;
}
int b(int x) {
    goto end;
    return 3;
end:
    return 4;
}
int main() {
    putc(48 + a(0));
    putc(48 + a(1));
    putc(48 + b(0));
    putc(48 + a(0));
    putc(48 + b(9));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68d.c" > "$TMP/v68d.bin"
check_tail "$TMP/v68d.bin" '12414' "v68: 同じラベル名を別の関数で・繰り返し呼び出し"

cat > "$TMP/v68e.c" <<'EOF'
int cls(int x) {
    switch (x) {
    case 1:
        goto one;
    case 2:
        return 2;
    default:
        goto other;
    }
one:
    return 1;
other:
    return 9;
}
int f2(int x) {
    int r = 0;
    switch (x) {
    case 1:
        r = 1;
        goto done;
    case 2:
    done:
        r = r + 2;
        break;
    default:
        r = 9;
        break;
    }
    return r;
}
int main() {
    int a = cls(1);
    int b = cls(2);
    int c = cls(7);
    int d = f2(1);
    int e = f2(2);
    int g = f2(3);
    putc(48 + a);
    putc(48 + b);
    putc(48 + c);
    putc(48 + d);
    putc(48 + e);
    putc(48 + g);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68e.c" > "$TMP/v68e.bin"
check_tail "$TMP/v68e.bin" '129329' "v68: switch の中からの goto と case 群の中のラベル"

cat > "$TMP/v68f.c" <<'EOF'
int arr[6];
int sumskip() {
    int i;
    int s = 0;
    for (i = 0; i < 6; i++) {
        if (arr[i] < 0)
            goto next;
        s = s + arr[i];
        if (s > 20)
            goto out;
next:
        s = s + 0;
    }
    return s;
out:
    return 100 + s;
}
int main() {
    arr[0] = 5; arr[1] = -1; arr[2] = 7;
    arr[3] = 8; arr[4] = 3; arr[5] = 1;
    int r = sumskip();
    putc(48 + r / 100);
    putc(48 + (r / 10) % 10);
    putc(48 + r % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v68f.c" > "$TMP/v68f.bin"
check_tail "$TMP/v68f.bin" '123' "v68: 配列を歩くループと goto の混在 (レジスタ割り付け側)"

cat > "$TMP/v68s.c" <<'EOF'
int gsum(int n) {
    int s = 0;
    int i = 0;
top:
    if (i >= n) goto done;
    s = s + i;
    i++;
    goto top;
done:
    return s;
}
EOF
cat > "$TMP/v68m.c" <<'EOF'
int gsum(int n);
int main() {
    putc(gsum(5) == 10 ? 'Y' : 'N');
    return 0;
}
EOF
elf_check goto版 "$TMP/v68s.c" "$TMP/v68m.c"
echo "ok: v68: goto の ELF オブジェクトが一括と一致"

check_error 'int main() { goto zz; return 0; }' "v68: 未定義のラベル"
check_error 'int main() { x: goto x; x: return 0; }' "v68: ラベルの二重定義"
check_error 'goto x; int main() { return 0; }' "v68: 関数の外の goto"
check_error 'int main() { goto ; }' "v68: goto の後に名前が無い"

# ============================================================
# switch の振り分けの回帰 (2026-12-02): 制御式の退避を
# 戻す命令を分岐の飛び先が全部飛び越えていて、switch を
# 通るたびにスタックが16バイトずれていた。フレームが
# fp 相対なので単体では見えず、呼び出しの引数の中で
# 直接呼んだとき (呼び出し側がスタックに保持した値の
# 読み直しがずれる) にだけ結果が化けた。修正は退避を
# やめて、値を t1 に残し差を t3 に作る形。ここの
# テストは全部「引数の中で直接呼ぶ」形で固定する
# ============================================================
echo "== switch 振り分けの回帰: 引数の中の直接呼び出し =="

cat > "$TMP/swr1.c" <<'EOF'
int cls(int x) { switch (x) { case 1: return 1; case 2: return 2; default: return 9; } }
int main() { putc(48 + cls(1)); putc(48 + cls(2)); putc(48 + cls(7)); return 0; }
EOF
"$IWAC" --bare "$TMP/swr1.c" > "$TMP/swr1.bin"
check_tail "$TMP/swr1.bin" "129" "switch回帰: return 式の switch を引数の中で呼ぶ"

cat > "$TMP/swr2.c" <<'EOF'
int cls(int x) { int r = 0; switch (x) { case 1: r = 1; break; case 2: r = 2; break; default: r = 9; break; } return r; }
int main() { putc(48 + cls(1)); putc(48 + cls(2)); putc(48 + cls(7)); return 0; }
EOF
"$IWAC" --bare "$TMP/swr2.c" > "$TMP/swr2.bin"
check_tail "$TMP/swr2.bin" "129" "switch回帰: break 式の switch を引数の中で呼ぶ"

cat > "$TMP/swr3.c" <<'EOF'
int ft(int x) { int r = 0; switch (x) { case 1: r = r + 1; case 2: r = r + 2; break; case 3: r = r + 4; default: r = r + 8; } return r; }
int main() { putc(48 + ft(1)); putc(48 + ft(2)); putc(48 + ft(3)); putc(48 + ft(9)); return 0; }
EOF
"$IWAC" --bare "$TMP/swr3.c" > "$TMP/swr3.bin"
check_tail "$TMP/swr3.bin" "32<8" "switch回帰: fallthrough と default への落ち"

cat > "$TMP/swr4.c" <<'EOF'
int ng(int x) { switch (x) { case -1: return 1; case 0: return 2; case 100: return 3; default: return 9; } }
int ch(char c) { switch (c) { case 65: return 1; case 66: return 2; default: return 9; } }
int main() { putc(48 + ng(-1)); putc(48 + ng(0)); putc(48 + ng(100)); putc(48 + ng(5)); putc(48 + ch(65)); putc(48 + ch(66)); putc(48 + ch(67)); return 0; }
EOF
"$IWAC" --bare "$TMP/swr4.c" > "$TMP/swr4.bin"
check_tail "$TMP/swr4.bin" "1239129" "switch回帰: 負の case と char の switch"

cat > "$TMP/swr5.c" <<'EOF'
int gs(int x) { switch (x) { case 1: goto one; case 2: return 2; default: return 9; } one: return 1; }
int nest(int x) { switch (x) { case 1: switch (x + 1) { case 2: return 5; default: return 6; } case 2: return 7; default: return 9; } }
int main() { putc(48 + gs(1)); putc(48 + gs(2)); putc(48 + gs(5)); putc(48 + nest(1)); putc(48 + nest(2)); putc(48 + nest(3)); return 0; }
EOF
"$IWAC" --bare "$TMP/swr5.c" > "$TMP/swr5.bin"
check_tail "$TMP/swr5.bin" "129579" "switch回帰: goto と入れ子の switch を引数の中で呼ぶ"

# --- v69: ローカル配列の初期化子 (設計は doc/local-array-init.md) ---
echo "== v69: ローカル配列の初期化子 =="

cat > "$TMP/v69a.c" <<'EOF'
int main() {
    int a[3] = {1, 2, 3};
    putc(48 + a[0]);
    putc(48 + a[1]);
    putc(48 + a[2]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69a.c" > "$TMP/v69a.bin"
check_tail "$TMP/v69a.bin" '123' "v69: 1次元の基本"

cat > "$TMP/v69b.c" <<'EOF'
int main() {
    char s[6] = "hi";
    putc(s[0]);
    putc(s[1]);
    if (s[2] == 0) putc('!');
    else putc('?');
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69b.c" > "$TMP/v69b.bin"
check_tail "$TMP/v69b.bin" 'hi!' "v69: 文字列で char 配列 (末尾の 0 埋め)"

cat > "$TMP/v69c.c" <<'EOF'
int main() {
    int a[4] = {1};
    putc(48 + a[0]);
    putc(48 + a[1]);
    putc(48 + a[3]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69c.c" > "$TMP/v69c.bin"
check_tail "$TMP/v69c.bin" '100' "v69: 部分初期化は 0 埋め"

cat > "$TMP/v69d.c" <<'EOF'
int main() {
    int a[] = {3, 2, 1};
    putc(48 + a[0]);
    putc(48 + a[1]);
    putc(48 + a[2]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69d.c" > "$TMP/v69d.bin"
check_tail "$TMP/v69d.bin" '321' "v69: 大きさの省略"

cat > "$TMP/v69e.c" <<'EOF'
int main() {
    int a[2][3] = {{1, 2, 3}, {4, 5, 6}};
    putc(48 + a[0][0]);
    putc(48 + a[0][1]);
    putc(48 + a[0][2]);
    putc(48 + a[1][0]);
    putc(48 + a[1][1]);
    putc(48 + a[1][2]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69e.c" > "$TMP/v69e.bin"
check_tail "$TMP/v69e.bin" '123456' "v69: 2次元 (入れ子の波括弧)"

cat > "$TMP/v69f.c" <<'EOF'
int f(int n) {
    int a[2] = {7, 7};
    a[0] = a[0] - n;
    if (n > 0) return f(n - 1);
    return a[0];
}
int main() {
    putc(48 + f(0));
    putc(48 + f(1));
    putc(48 + f(2));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69f.c" > "$TMP/v69f.bin"
check_tail "$TMP/v69f.bin" '777' "v69: 再帰でも各呼び出しが初期値を持つ"

cat > "$TMP/v69g.c" <<'EOF'
int main() {
    int a[100] = {40, 2};
    int s = 0;
    int i;
    for (i = 0; i < 100; i++) s += a[i];
    putc(48 + s / 10);
    putc(48 + s % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69g.c" > "$TMP/v69g.bin"
check_tail "$TMP/v69g.bin" '42' "v69: 大きい配列はループで写す (100要素)"

cat > "$TMP/v69h.c" <<'EOF'
int main() {
    char c[50] = {9};
    int s = 0;
    int i;
    for (i = 0; i < 50; i++) s += c[i];
    putc(48 + s);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69h.c" > "$TMP/v69h.bin"
check_tail "$TMP/v69h.bin" '9' "v69: char の大きい配列 (ループ経路)"

cat > "$TMP/v69i.c" <<'EOF'
int main() {
    int x = 34;
    int a[6] = {1, 2, 3, 4, 5, 6};
    int s = 0;
    int i;
    for (i = 0; i < 6; i++) s += a[i];
    int y = x + s;
    putc(48 + y / 10);
    putc(48 + y % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69i.c" > "$TMP/v69i.bin"
check_tail "$TMP/v69i.bin" '55' "v69: 宣言の前後の変数が生きる"

cat > "$TMP/v69j.c" <<'EOF'
int g() {
    int a[2] = {10, 0};
    int v = a[0];
    a[0] = 99;
    return v;
}
int main() {
    putc(87 + g());
    putc(87 + g());
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69j.c" > "$TMP/v69j.bin"
check_tail "$TMP/v69j.bin" 'aa' "v69: 書き換えても次の呼び出しでは初期値に戻る"

cat > "$TMP/v69k.c" <<'EOF'
int main() {
    int s = 0;
    int i;
    for (i = 0; i < 3; i++) {
        int a[2] = {21, 0};
        s += a[0];
        a[0] = 100;
    }
    putc(48 + s / 10);
    putc(48 + s % 10);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v69k.c" > "$TMP/v69k.bin"
check_tail "$TMP/v69k.bin" '63' "v69: ループの中の宣言 (周回ごとに初期化)"

cat > "$TMP/v69s.c" <<'EOF'
int lsum() {
    int a[5] = {1, 2, 3, 4, 5};
    int s = 0;
    int i;
    for (i = 0; i < 5; i++) s += a[i];
    return s;
}
EOF
cat > "$TMP/v69m.c" <<'EOF'
int lsum();
int main() {
    putc(lsum() == 15 ? 'Y' : 'N');
    return 0;
}
EOF
elf_check ローカル配列初期化版 "$TMP/v69s.c" "$TMP/v69m.c"
echo "ok: v69: ローカル配列初期化の ELF オブジェクトが一括と一致"

check_error 'int main() { int a[2] = {1, 2, 3}; return 0; }' "v69: 要素が多すぎる"
check_error 'int main() { int *p[2] = {0, 0}; return 0; }' "v69: ポインタの配列はまだ"
check_error 'int main() { char s[3] = "hello"; return s[0]; }' "v69: 文字列が配列より長い"

# --- v70: 出力の既定をひっくり返す (設計は doc/default-target.md) ---
echo "== v70: 既定は KosabaOS ELF、生バイナリは --bare =="

# フラグ無しで ELF が出る (マジック確認)
"$IWAC" examples/hello-kosaba.c > "$TMP/v70d.elf" || fail "v70: 既定のコンパイルに失敗"
[ "$(head -c 4 "$TMP/v70d.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "v70: 既定の出力が ELF ではない"
echo "ok: v70: フラグ無しで ELF が出た"

# --kosaba 明示は既定と一致する (互換)
"$IWAC" --kosaba examples/hello-kosaba.c > "$TMP/v70k.elf" || fail "v70: --kosaba のコンパイルに失敗"
cmp "$TMP/v70d.elf" "$TMP/v70k.elf" || fail "v70: --kosaba 明示が既定と違う"
echo "ok: v70: --kosaba 明示は既定と一致"

# --bare は生バイナリ (ELF ではなく、QEMU でそのまま走る)
"$IWAC" --bare '65+1' > "$TMP/v70b.bin" || fail "v70: --bare のコンパイルに失敗"
[ "$(head -c 4 "$TMP/v70b.bin" | od -An -tx1 | tr -d ' \n')" != "7f454c46" ] || fail "v70: --bare の出力が ELF になっている"
check_run "$TMP/v70b.bin" B "v70: --bare '65+1'"

# --elf は単独で使える
"$IWAC" --elf examples/hello-kosaba.c > "$TMP/v70e.eo" || fail "v70: --elf 単独に失敗"
[ "$(head -c 4 "$TMP/v70e.eo" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "v70: --elf の出力が ELF ではない"
echo "ok: v70: --elf が単独で使える"

# 併用のエラー
if "$IWAC" --bare --kosaba examples/hello-kosaba.c > /dev/null 2>&1; then
    fail "v70: --bare --kosaba が成功してしまった"
fi
echo "ok: v70: --bare と --kosaba の併用はエラー"
if "$IWAC" --kosaba --bare examples/hello-kosaba.c > /dev/null 2>&1; then
    fail "v70: --kosaba --bare が成功してしまった"
fi
echo "ok: v70: --kosaba と --bare の併用はエラー"
if "$IWAC" --bare --elf examples/hello-kosaba.c > /dev/null 2>&1; then
    fail "v70: --bare --elf が成功してしまった"
fi
echo "ok: v70: --bare と --elf の併用はエラー"

# --- v71: 構造体ポインタを返す関数 (libc の fopen が動機) ---
echo "== v71: 構造体ポインタを返す関数 =="

# FILE *fopen の形。v45 の構造体の値返し (sret) と
# 取り違えて「構造体を返す関数からは構造体を返します」
# で止まっていた。値返しと並べて両方確かめる
cat > "$TMP/v71.c" <<'EOF'
struct Point { int x; int y; };
struct Point origin;
struct Point *get_origin(void) { return &origin; }
struct Point make_point(int x, int y) {
    struct Point p;
    p.x = x;
    p.y = y;
    return p;
}
struct Point *pick(struct Point *a, struct Point *b, int which) {
    if (which)
        return a;
    return b;
}
int main(void) {
    struct Point *p;
    struct Point q;
    struct Point r;
    origin.x = 3;
    origin.y = 4;
    putc(118);
    putc(55);
    putc(49);
    putc(58);
    p = get_origin();
    putc(48 + p->x);
    putc(48 + get_origin()->y);
    q = make_point(5, 6);
    putc(48 + q.x);
    putc(48 + q.y);
    r = make_point(7, 8);
    p = pick(&q, &r, 0);
    putc(48 + p->x);
    p = pick(&q, &r, 1);
    putc(48 + p->y);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v71.c" > "$TMP/v71.bin" || fail "v71: 構造体ポインタ返しが訳せない"
check_tail "$TMP/v71.bin" 'v71:345676' "v71: 構造体ポインタ返しと値返しの並存"

# --- v73: ブロックのスコープとシャドーイング (設計は doc/scope.md) ---
echo "== v73: ブロックのスコープ =="
cat > "$TMP/v73.c" <<'EOF'
/* v73 ブロックのスコープとシャドーイングの検証 */
static int g;

static int f(int addr) {
    int r;
    r = addr;
    {
        long addr;
        addr = 66;
        r = addr;
    }
    return r + addr;
}

int main(void) {
    int x;
    int i;
    x = 1;
    {
        int x;
        x = 66;
        putc(x);
    }
    putc(64 + x);
    putc(f(1));
    g = 2;
    {
        int g;
        g = 67;
        putc(g);
    }
    putc(64 + g);
    {
        int a[2];
        a[0] = 68;
        putc(a[0]);
    }
    {
        int a[2];
        a[0] = 69;
        putc(a[0]);
    }
    if (x == 1) {
        y = 70;
    }
    putc(y);
    for (i = 0; i < 1; i++) {
        int x;
        x = 71;
        putc(x);
    }
    putc(64 + x);
    switch (x) {
    case 1:
        {
            int x;
            x = 72;
            putc(x);
        }
        break;
    default:
        putc(33);
    }
    putc(64 + x);
    {
        static int s;
        s = 73;
        putc(s);
    }
    {
        static int s;
        s = 74;
        putc(s);
    }
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v73.c" > "$TMP/v73.bin" || fail "v73: シャドーイングの検証が訳せない"
check_tail "$TMP/v73.bin" 'BACCBDEFGAHAIJ' "v73: 内側の宣言が外側を隠し、出れば戻る"

# --- v74: キャストの型が残る (倍率の残りを修正) ---
echo "== v74: キャスト =="
cat > "$TMP/v74.c" <<'EOF'
/* v74 キャストの型が残ることの検証 */
struct point {
    long x;
    long y;
};

static long words[8];

int main(void) {
    long *hdr;
    char *c;
    long addr;
    struct point pt;
    struct point *pp;
    hdr = words;
    addr = (long)hdr + 48;
    putc(64 + (addr - (long)hdr) / 16);
    c = (char *)hdr + 3;
    putc(64 + (c - (char *)hdr));
    hdr = (long *)((long)words + 16);
    putc(64 + (hdr - words));
    pt.x = 4;
    pt.y = 5;
    pp = (struct point *)((long)&pt + 0);
    putc(64 + pp->y);
    putc(64 + sizeof((char *)hdr));
    putc(64 + sizeof((long)hdr));
    putc(64 + ((struct point *)((long)&pt))->x);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v74.c" > "$TMP/v74.bin" || fail "v74: キャストの検証が訳せない"
check_tail "$TMP/v74.bin" 'CCBEHHD' "v74: (long)ptr + n に倍率が付かない"

# --- v75: 代入が式になる・(void) キャスト・コンマ区切り宣言 ---
echo "== v75: 代入式とコンマ宣言 =="
cat > "$TMP/v75a.c" <<'EOF'
static char buf[8];
int main(void) {
    int a;
    int b;
    int n;
    char *p;
    a = b = 66;
    putc(a);
    putc(b);
    n = 3;
    while ((n = n - 1) > 0) {
        putc(67);
    }
    p = buf;
    *p = 68;
    putc(buf[0]);
    buf[1] = buf[2] = 69;
    putc(buf[1]);
    putc(buf[2]);
    a += 1;
    putc(a);
    putc((b = 70));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v75a.c" > "$TMP/v75a.bin" || fail "v75: 代入式の検証が訳せない"
check_tail "$TMP/v75a.bin" 'BBCCDEECF' "v75: 連鎖代入と条件の中の代入"
cat > "$TMP/v75b.c" <<'EOF'
int g1, g2 = 66, g3;
static char buf[4], other[2];
int main(void) {
    int a, b = 67, c;
    char *p, *q;
    int arr[3], n;
    a = 65;
    c = 68;
    p = buf;
    q = other;
    *p = 69;
    *q = 70;
    arr[0] = 71;
    n = 72;
    putc(a); putc(g2); putc(b); putc(c);
    putc(buf[0]); putc(other[0]); putc(arr[0]); putc(n);
    putc(g1 + 73);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v75b.c" > "$TMP/v75b.bin" || fail "v75: コンマ宣言の検証が訳せない"
check_tail "$TMP/v75b.bin" 'ABCDEFGHI' "v75: コンマ区切りの宣言"
cat > "$TMP/v75c.c" <<'EOF'
int f(void) { putc(65); return 1; }
int main(void) {
    int x;
    x = 66;
    (void)f();
    (void)x;
    putc(x);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v75c.c" > "$TMP/v75c.bin" || fail "v75: (void) キャストの検証が訳せない"
check_tail "$TMP/v75c.bin" 'AB' "v75: (void) キャストの文"

# --- v76: 配列の形の引数 (char *argv[]) ---
echo "== v76: 配列引数 =="
cat > "$TMP/v76.c" <<'EOF'
int sum(int a[], int n) {
    int s;
    int i;
    s = 0;
    for (i = 0; i < n; i++)
        s += a[i];
    return s;
}
int main(int argc, char *argv[]) {
    int v[3];
    char *args[2];
    v[0] = 20;
    v[1] = 20;
    v[2] = 25;
    putc(sum(v, 3));
    args[0] = "x";
    args[1] = "BC";
    char *s;
    s = args[1];
    putc(s[0]);
    putc(s[1]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v76.c" > "$TMP/v76.bin" || fail "v76: 配列引数の検証が訳せない"
check_tail "$TMP/v76.bin" 'ABC' "v76: char *argv[] と int a[]"

# --- v77: 二重添字 (argv[i][0]) ---
echo "== v77: 二重添字 =="
cat > "$TMP/v77.c" <<'EOF'
int main(int argc, char *argv[]) {
    char *args[2];
    char buf[4];
    int *ptrs[2];
    int vals[2];
    args[0] = "x";
    args[1] = "BC";
    putc(args[1][0]);
    putc(args[1][1]);
    buf[0] = 68;
    buf[1] = 69;
    args[0] = buf;
    args[0][1] = 70;
    putc(buf[0]);
    putc(buf[1]);
    vals[0] = 71;
    vals[1] = 72;
    ptrs[0] = vals;
    putc(ptrs[0][0]);
    ptrs[0][1] = 73;
    putc(vals[1]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/v77.c" > "$TMP/v77.bin" || fail "v77: 二重添字の検証が訳せない"
check_tail "$TMP/v77.bin" 'BCDFGI' "v77: args[1][0] の読み書き"

# --- libc 段1〜段4: 標準名の小さい C ライブラリ (設計は doc/libc.md) ---
echo "== libc: printf 一族 / FILE / wc =="

# 入門 C 言語の hello world がそのまま書ける。
# fd の相手はメモリ FS (テスト用。write(1/2) は
# QEMU virt の UART へ出る)。
# KosabaOS では libc/kosaba_io.c が相手になる
cat > "$TMP/libc_memio.c" <<'EOF'
/* テスト用のメモリ FS: fd の相手 (kosaba_io.c の代わり)。
 * write(1/2) は UART へ、ファイルは静的な表に置く */
#include <string.h>
#include <errno.h>
#include <sys/mman.h>

static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}

#define MEM_NFILE 6
#define MEM_SIZE 4096

static char mem_names[MEM_NFILE][32];
static char mem_data[MEM_NFILE][MEM_SIZE];
static long mem_len[MEM_NFILE];
static long mem_pos[MEM_NFILE];
static int mem_used[MEM_NFILE];
static char stdin_data[256];
static long stdin_len;
static long stdin_pos;

void memio_set_stdin(char *s) {
    long i;
    i = 0;
    while (s[i] != 0 && i < 255) {
        stdin_data[i] = s[i];
        i = i + 1;
    }
    stdin_len = i;
    stdin_pos = 0;
}

static int mem_find(char *path) {
    int i;
    for (i = 0; i < MEM_NFILE; i++) {
        if (mem_used[i] && strcmp(mem_names[i], path) == 0)
            return i;
    }
    return -1;
}

long lseek(int fd, long offset, int whence);
int fstat(int fd, void *sb) {
    /* メモリ FS 相手の代用: lseek で大きさを測る */
    int *mode;
    long *size;
    long *blk;
    long cur;
    long end;
    mode = (int *)((char *)sb + 16);
    size = (long *)((char *)sb + 40);  /* st_size (LP64 配置) */
    blk = (long *)((char *)sb + 72);  /* st_blksize (LP64 配置) */
    *blk = 512;
    cur = lseek(fd, 0, 1);
    if (cur < 0) {
        *mode = 8192;
        *size = 0;
        return 0;
    }
    end = lseek(fd, 0, 2);
    lseek(fd, cur, 0);
    *mode = 32768;
    *size = end;
    return 0;
}

int open(char *path, int flags, ...) {
    int i;
    i = mem_find(path);
    if (flags & 64) {
        /* O_CREAT: 無ければ作り、あれば空にする */
        if (i < 0) {
            int j;
            for (j = 0; j < MEM_NFILE; j++) {
                if (!mem_used[j]) {
                    i = j;
                    break;
                }
            }
            if (i < 0) {
                errno = ENOMEM;
                return -1;
            }
            strcpy(mem_names[i], path);
            mem_used[i] = 1;
        }
        mem_len[i] = 0;
        mem_pos[i] = 0;
        return i + 3;
    }
    if (i < 0) {
        errno = ENOENT;
        return -1;
    }
    mem_pos[i] = 0;
    return i + 3;
}

long read(int fd, void *buf, unsigned long count) {
    char *dst;
    long n;
    long i;
    dst = buf;
    if (fd == 0) {
        n = stdin_len - stdin_pos;
        if (n > count)
            n = count;
        for (i = 0; i < n; i++)
            dst[i] = stdin_data[stdin_pos + i];
        stdin_pos = stdin_pos + n;
        return n;
    }
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    n = mem_len[i] - mem_pos[i];
    if (n > count)
        n = count;
    {
        long k;
        char *src;
        src = mem_data[i];
        for (k = 0; k < n; k++)
            dst[k] = src[mem_pos[i] + k];
    }
    mem_pos[i] = mem_pos[i] + n;
    return n;
}

long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
        return count;
    }
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    {
        long k;
        char *dst;
        dst = mem_data[i];
        for (k = 0; k < count; k++) {
            if (mem_pos[i] < MEM_SIZE)
                dst[mem_pos[i]] = src[k];
            mem_pos[i] = mem_pos[i] + 1;
        }
        if (mem_pos[i] > mem_len[i])
            mem_len[i] = mem_pos[i];
    }
    return count;
}

int close(int fd) {
    if (fd < 3)
        return 0;
    return 0;
}

long lseek(int fd, long offset, int whence) {
    int i;
    long base;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    base = 0;
    if (whence == 1)
        base = mem_pos[i];
    if (whence == 2)
        base = mem_len[i];
    mem_pos[i] = base + offset;
    if (mem_pos[i] < 0)
        mem_pos[i] = 0;
    return mem_pos[i];
}

void _exit(int status) {
    char *msg;
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc(48 + status);
    uart_putc(93);
    uart_putc(10);
    while (1) {
    }
}

/* mmap の相手: 静的アリーナからページ整列で配る。
 * munmap は何もしない (テスト用) */
static long mmap_arena[262144];  /* 2MB */
static long mmap_used;

void *mmap(void *addr, unsigned long length, int prot,
           int flags, int fd, long offset) {
    long len;
    char *p;
    if (addr != NULL || fd != -1 || !(flags & MAP_ANONYMOUS) ||
        (flags & MAP_SHARED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    len = (length + 4095) & (-4096);
    {
        long base;
        long aligned;
        base = (long)mmap_arena;
        aligned = (base + mmap_used + 4095) & (-4096);
        if (aligned + len > base + 2097152) {
            errno = ENOMEM;
            return MAP_FAILED;
        }
        mmap_used = (aligned - base) + len;
        p = (char *)aligned;
    }
    return p;
}

int munmap(void *addr, unsigned long length) {
    return 0;
}

/* tail 用の受け口: stat は失敗、sleep は即戻り、
 * kqueue は無い (利用側が sleep 経路へ落ちる) */
int stat(char *path, void *sb) {
    int *mode;
    mode = (int *)((char *)sb + 16);
    if (strcmp(path, "/d") == 0) {
        *mode = 16877;      /* 0040755 */
        return 0;
    }
    if (strcmp(path, "/d/sub") == 0) {
        *mode = 16877;      /* 0040755 */
        return 0;
    }
    if (strcmp(path, "/d/a.txt") == 0) {
        *mode = 33188;      /* 0100644 */
        return 0;
    }
    errno = ENOENT;
    return -1;
}

/* dirent 用の受け口: /d に a.txt と sub がある */
int memio_readdir_calls;
int kosaba_readdir(int index, char *name, char *path) {
    memio_readdir_calls = memio_readdir_calls + 1;
    if (strcmp(path, "/d") != 0)
        return -1;
    if (index == 0) {
        strcpy(name, "a.txt");
        return 1;
    }
    if (index == 1) {
        strcpy(name, "sub");
        return 2;
    }
    return 0;
}

unsigned int sleep(unsigned int seconds) {
    return 0;
}

int kqueue(void) {
    return -1;
}

int kevent(int kq, void *changelist, int nchanges,
           void *eventlist, int nevents, void *timeout) {
    return -1;
}

/* ls 用の受け口 */
int isatty(int fd) { return 0; }
int getuid(void) { return 1000; }
long readlink(char *path, char *buf, unsigned long bufsize) {
    return -1;
}
int pledge(char *promises, char *execpromises) { return 0; }
int ioctl(int fd, unsigned long request, ...) { return -1; }

/* signal 用の受け口: OS の sig_disposition /
 * kill / getpid の代わり。動作と保留を表に
 * 持ち、kill の引数を控える。実挙動ではなく
 * libc/signal.c の写しの論理を見るためのもの。
 * 自分の PID は 42、親は 4 とする */
static int mem_sig_mode[16];
static int mem_sig_pending[16];
int memio_last_pid;
int memio_last_sig;
int getpid(void) { return 42; }
int getppid(void) { return 4; }
void memio_set_pending(int sig) {
    mem_sig_pending[sig] = 1;
}
int kosaba_sig_disposition(int sig, int mode) {
    int prev;
    if (sig < 0 || sig >= 16)
        return -1;
    if (mode == -1)
        return mem_sig_mode[sig];
    if (mode == 3) {
        prev = mem_sig_pending[sig];
        mem_sig_pending[sig] = 0;
        return prev;
    }
    if (sig == 9)
        return -1;
    prev = mem_sig_mode[sig];
    mem_sig_mode[sig] = mode;
    return prev;
}
/* sig_mask の代わり: マスクを1つ持ち、
 * how (0 追加 / 1 解除 / 2 置き換え /
 * -1 問い合わせ) で更新して変更前を返す。
 * SIGKILL (1<<9) と存在しない番号のビットは
 * カーネルと同じく黙って落とす */
static unsigned long long mem_sig_mask;
long kosaba_sig_mask(int how,
                     unsigned long long mask) {
    unsigned long long prev;
    mask &= (1ULL << 2) | (1ULL << 15);
    prev = mem_sig_mask;
    if (how == 0)
        mem_sig_mask |= mask;
    else if (how == 1)
        mem_sig_mask &= ~mask;
    else if (how == 2)
        mem_sig_mask = mask;
    else if (how != -1)
        return -1;
    return (long)prev;
}
int kosaba_kill(int pid, int sig) {
    char *msg;
    int i;
    memio_last_pid = pid;
    memio_last_sig = sig;
    /* kill 本体は exit するので、引数はここで出す */
    msg = "kill ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    if (pid >= 10)
        uart_putc(48 + pid / 10);
    uart_putc(48 + pid % 10);
    uart_putc(32);
    if (sig >= 10)
        uart_putc(48 + sig / 10);
    uart_putc(48 + sig % 10);
    uart_putc(10);
    /* 存在するのは PID 100 までとする */
    if (pid < 1 || pid > 100)
        return -1;
    return 0;
}
EOF
cat > "$TMP/libc_hello.c" <<'EOF'
#include <stdio.h>

int main(void) {
    printf("Hello, World!\n");
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_hello.c" libc/stdio.c libc/fmt_float.c libc/string.c "$TMP/libc_memio.c" > "$TMP/libc_hello.bin" || fail "libc: hello world が訳せない"
run_qemu "$TMP/libc_hello.bin" "$TMP/libc_serial.log" grep 'Hello, World!' 3
grep -q 'Hello, World!' "$TMP/libc_serial.log" || fail "libc: hello world が出ていない"
echo "ok: libc: hello world そのまま"

# -I が無いと <stdio.h> は見つからない
if "$IWAC" --bare "$TMP/libc_hello.c" libc/stdio.c libc/fmt_float.c libc/string.c "$TMP/libc_memio.c" > /dev/null 2>&1; then
    fail "libc: -I 無しで <stdio.h> が見つかってしまった"
fi
echo "ok: libc: -I 無しでは <stdio.h> が見つからない"

# KosabaOS 向け: kosaba_io.c を相手に ELF が出る
"$IWAC" -I libc "$TMP/libc_hello.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_hello.elf" || fail "libc: KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_hello.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: 出力が ELF ではない"
echo "ok: libc: KosabaOS 向け ELF"

# snprintf マトリクスと文字列系 (73 件)。
# チェックは関数に分けてある: 73 件を 1 つの main に
# 並べると誤コンパイルする件が未解決のため
# (2026-12-12 発見)
cat > "$TMP/libc_fmt.c" <<'EOF'
/* libc 段1 の検証: snprintf マトリクスと文字列系 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

int fails;
int total;

void check(char *got, char *want) {
    total = total + 1;
    if (strcmp(got, want) != 0) {
        fails = fails + 1;
        printf("NG: got [%s] want [%s]\n", got, want);
    }
}

void check_n(long got, long want) {
    total = total + 1;
    if (got != want) {
        fails = fails + 1;
        printf("NG: got %d want %d\n", got, want);
    }
}

void test_fmt(void) {
    char buf[128];
    long big;
    big = 1;
    big = (big << 62) + 12345;

    snprintf(buf, 128, "%d", 0); check(buf, "0");
    snprintf(buf, 128, "%d", 42); check(buf, "42");
    snprintf(buf, 128, "%d", -42); check(buf, "-42");
    snprintf(buf, 128, "%d", big); check(buf, "4611686018427400249");
    snprintf(buf, 128, "%5d", 42); check(buf, "   42");
    snprintf(buf, 128, "%-5d|", 42); check(buf, "42   |");
    snprintf(buf, 128, "%05d", 42); check(buf, "00042");
    snprintf(buf, 128, "%05d", -42); check(buf, "-0042");
    snprintf(buf, 128, "%+d", 42); check(buf, "+42");
    snprintf(buf, 128, "% d", 42); check(buf, " 42");
    snprintf(buf, 128, "%.5d", 42); check(buf, "00042");
    snprintf(buf, 128, "%8.5d", 42); check(buf, "   00042");
    snprintf(buf, 128, "%-8.5d|", 42); check(buf, "00042   |");
    snprintf(buf, 128, "%08.5d", 42); check(buf, "   00042");
    snprintf(buf, 128, "%.0d", 0); check(buf, "");
    snprintf(buf, 128, "%5.0d|", 0); check(buf, "     |");
    snprintf(buf, 128, "%x", 255); check(buf, "ff");
    snprintf(buf, 128, "%X", 255); check(buf, "FF");
    snprintf(buf, 128, "%#x", 255); check(buf, "0xff");
    snprintf(buf, 128, "%#x", 0); check(buf, "0");
    snprintf(buf, 128, "%#08x", 255); check(buf, "0x0000ff");
    snprintf(buf, 128, "%o", 8); check(buf, "10");
    snprintf(buf, 128, "%#o", 8); check(buf, "010");
    snprintf(buf, 128, "%u", 42); check(buf, "42");
    snprintf(buf, 128, "%ld %lld %zu %ju", 1, 2, 3, 4);
    check(buf, "1 2 3 4");
    snprintf(buf, 128, "%s", "hello"); check(buf, "hello");
    snprintf(buf, 128, "%10s", "hi"); check(buf, "        hi");
    snprintf(buf, 128, "%-10s|", "hi"); check(buf, "hi        |");
    snprintf(buf, 128, "%.3s", "hello"); check(buf, "hel");
    snprintf(buf, 128, "%10.3s", "hello"); check(buf, "       hel");
    snprintf(buf, 128, "%s", NULL); check(buf, "(null)");
    snprintf(buf, 128, "%c", 65); check(buf, "A");
    snprintf(buf, 128, "%5c|", 65); check(buf, "    A|");
    snprintf(buf, 128, "%-5c|", 65); check(buf, "A    |");
    snprintf(buf, 128, "100%%"); check(buf, "100%");
    snprintf(buf, 128, "%p", NULL); check(buf, "(nil)");
    snprintf(buf, 128, "%*d", 5, 42); check(buf, "   42");
    snprintf(buf, 128, "%*d|", -5, 42); check(buf, "42   |");
    snprintf(buf, 128, "%.*s", 3, "hello"); check(buf, "hel");
    snprintf(buf, 128, "%d-%s-%x", 7, "mid", 255);
    check(buf, "7-mid-ff");

    /* snprintf の切り詰めと戻り値 */
    check_n(snprintf(buf, 5, "%s", "hello world"), 11);
    check(buf, "hell");
    check_n(snprintf(buf, 1, "%s", "hi"), 2);
    check(buf, "");
    check_n(snprintf(buf, 0, "%s", "hi"), 2);
    check_n(sprintf(buf, "%d", 123), 3);
    check(buf, "123");

}
void test_string(void) {
    char buf[128];
    long big;
    big = 1;
    big = (big << 62) + 12345;
    /* 文字列系 */
    strcpy(buf, "abc");
    strcat(buf, "def");
    check(buf, "abcdef");
    check_n(strlen(buf), 6);
    strncpy(buf, "xy", 5);
    check(buf, "xy");
    check_n(buf[4], 0);
    check_n(strcmp("abc", "abc"), 0);
    check_n(strcmp("abc", "abd") < 0, 1);
    check_n(strncmp("abc", "abd", 2), 0);
    check(strchr("hello", 'l'), "llo");
    check_n(strchr("hello", 'z') == NULL, 1);
    memcpy(buf, "memcpy!", 8);
    check(buf, "memcpy!");
    strcpy(buf, "0123456789");
    memmove(buf + 2, buf, 6);
    check(buf, "0101234589");
    memset(buf, 'A', 3);
    buf[3] = 0;
    check(buf, "AAA");
    check_n(memcmp("abc", "abc", 3), 0);
    check_n(memcmp("abc", "abd", 3) < 0, 1);

}
void test_ctype(void) {
    char buf[128];
    long big;
    big = 1;
    big = (big << 62) + 12345;
    /* ctype / stdlib */
    check_n(isdigit('5'), 1);
    check_n(isdigit('a'), 0);
    check_n(isalpha('a'), 1);
    check_n(isspace(' '), 1);
    check_n(isspace('\t'), 1);
    check_n(tolower('A'), 'a');
    check_n(toupper('a'), 'A');
    check_n(atoi("  -123abc"), -123);
    check_n(atoi("+45"), 45);
    check_n(atoi("xyz"), 0);
    check_n(abs(-7), 7);
    check_n(abs(7), 7);


}

int main(void) {
    fails = 0;
    total = 0;
    test_fmt();
    test_string();
    test_ctype();
    printf("total %d fails %d\n", total, fails);
    putchar('!');
    putchar('\n');
    if (fails == 0)
        printf("ALL OK\n");
    else
        printf("SOME FAILED\n");
    return fails;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_fmt.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c "$TMP/libc_memio.c" > "$TMP/libc_fmt.bin" || fail "libc: マトリクスが訳せない"
run_qemu "$TMP/libc_fmt.bin" "$TMP/libc_fmt.log" grep 'ALL OK' 3
grep -qx 'ALL OK' "$TMP/libc_fmt.log" || fail "libc: snprintf マトリクスと文字列系 73 件が通っていない"
echo "ok: libc: snprintf マトリクスと文字列系 73 件"

# printf の浮動小数点変換 (設計は doc/printf-float.md)。
# 期待値はホストの printf で作ったもの
cat > "$TMP/libc_float.c" <<'EOF'
#include <stdio.h>
#include <string.h>
int main(void) {
    double z;
    double nanv;
    unsigned long bits;
    z = 0.0;
    bits = (unsigned long)0x7ff80000 << 32;
    memcpy(&nanv, &bits, 8);
    printf("%f|%e|%g|%a\n", 0.1, 123.456, 1000000.0, 1.5);
    printf("%.20f|%.17g\n", 0.1, 1.0 / 3.0);
    printf("%.2f|%.0f|%.0f|%.1f|%f|%f\n",
           0.125, 0.5, 1.5, 0.25, nanv, 1.0 / z);
    printf("%g|%g|%E|%A|%#g|%08.2f|",
           0.00001, 100000.0, 0.0, -0.0, 1.0, -1.5);
    printf("%+f|%-10.3f|\n", 2.5, 3.14159);
    printf("%.3a|%#.0a|%.0a|%F|%G\n",
           1.5, 1.0, 1.5, -2.5, 1e300);
    printf("%e|%.60f\n", 1e-300, 0.1);
    float ff = 1.5f;
    float f01 = 0.1f;
    printf("%.2f|%.9f\n", ff, f01);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_float.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c "$TMP/libc_memio.c" > "$TMP/libc_float.bin" || fail "libc: 浮動小数点変換の検証が訳せない"
run_qemu "$TMP/libc_float.bin" "$TMP/libc_float.log" grep '0x1.8p+0' 3
grep -qxF '0.100000|1.234560e+02|1e+06|0x1.8p+0' "$TMP/libc_float.log" || fail "libc: %f %e %g %a の基本形が違う"
grep -qxF '0.10000000000000000555|0.33333333333333331' "$TMP/libc_float.log" || fail "libc: %.20f / %.17g の正確変換が違う"
grep -qxF '0.12|0|2|0.2|nan|inf' "$TMP/libc_float.log" || fail "libc: 丸め (最近接偶数) か inf/nan が違う"
grep -qxF '1e-05|100000|0.000000E+00|-0X0P+0|1.00000|-0001.50|+2.500000|3.142     |' "$TMP/libc_float.log" || fail "libc: %g の形分けかフラグが違う"
grep -qxF '0x1.800p+0|0x1.p+0|0x2p+0|-2.500000|1E+300' "$TMP/libc_float.log" || fail "libc: %a の精度・#・丸めが違う"
grep -qxF '1.000000e-300|0.100000000000000005551115123125782702118158340454101562500000' "$TMP/libc_float.log" || fail "libc: 大きい精度の正確展開が違う"
grep -qxF '1.50|0.100000001' "$TMP/libc_float.log" || fail "libc: float の可変長引数昇格 printf が違う"
echo "ok: libc: printf 浮動小数点変換 (%f %e %g %a)"

# Misoni のマニフェストに -I 行を書くと、探索経路が
# iwac の -I へ順番に渡る (libc のヘッダの置き場は
# ここに書く)。同名ヘッダは先の -I が勝つ
if [ -x "$TMP/nori" ]; then
    mkdir -p "$TMP/libc_misoni/inc1" "$TMP/libc_misoni/inc2"
    printf 'char *msg = "first";\n' > "$TMP/libc_misoni/inc1/answer.h"
    printf 'char *msg = "second";\n' > "$TMP/libc_misoni/inc2/answer.h"
    cat > "$TMP/libc_misoni/hello.c" <<'EOF'
#include <stdio.h>
#include <answer.h>
int main(void) {
    printf("%s\n", msg);
    return 0;
}
EOF
    cat > "$TMP/libc_misoni/misoni.txt" <<EOF
out hello.elf
-I inc1
-Iinc2
-I $PWD/libc
obj hello.eo hello.c
obj stdio.eo $PWD/libc/stdio.c
obj fmt_float.eo $PWD/libc/fmt_float.c
obj string.eo $PWD/libc/string.c
obj malloc.eo $PWD/libc/malloc.c
obj kosaba_io.eo $PWD/libc/kosaba_io.c
EOF
    IWAC="$IWAC" NORI="$TMP/nori" ./misoni/misoni.sh "$TMP/libc_misoni/misoni.txt" > "$TMP/libc_misoni/log" 2>&1 || fail "libc: Misoni の -I 行つきビルドに失敗"
    strings "$TMP/libc_misoni/hello.elf" | grep -qx 'first' || fail "libc: -I の順番が効いていない (先の -I が勝つはず)"
    echo "ok: libc: Misoni の -I 行 (複数・順番) で hello が組める"
else
    echo "skip: libc: Misoni の -I 行の確認 (nori が無いため)"
fi


# FILE / getopt / warn (段2)。fd の相手はメモリ FS
# (libc_memio.c) で、write(1/2) は UART へ出る
cat > "$TMP/libc_file.c" <<'EOF'
/* libc 段2 の検証: FILE / getopt / warn */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <err.h>
#include <errno.h>

static int fails;

static void check(int cond, char *name) {
    if (!cond) {
        printf("FAIL: %s\n", name);
        fails = fails + 1;
    }
}

static void test_file(void) {
    FILE *fp;
    char buf[64];
    int c;
    fp = fopen("out.txt", "w");
    check(fp != NULL, "fopen w");
    fprintf(fp, "hello %d\n", 42);
    fputs("second line\n", fp);
    fputc(88, fp);
    check(fclose(fp) == 0, "fclose w");

    fp = fopen("out.txt", "r");
    check(fp != NULL, "fopen r");
    check(fgets(buf, 64, fp) != NULL, "fgets 1");
    check(strcmp(buf, "hello 42\n") == 0, "fgets 1 content");
    check(fgets(buf, 64, fp) != NULL, "fgets 2");
    check(strcmp(buf, "second line\n") == 0, "fgets 2 content");
    c = fgetc(fp);
    check(c == 88, "fgetc");
    c = fgetc(fp);
    check(c == EOF, "fgetc eof");
    check(feof(fp) != 0, "feof");
    check(ferror(fp) == 0, "ferror clear");
    check(fseek(fp, 0, SEEK_SET) == 0, "fseek set");
    check(ftell(fp) == 0, "ftell 0");
    check(fread(buf, 1, 5, fp) == 5, "fread");
    buf[5] = 0;
    check(strcmp(buf, "hello") == 0, "fread content");
    check(fseek(fp, -2, SEEK_END) == 0, "fseek end");
    check(fgetc(fp) == 10, "fseek end read");
    fclose(fp);

    fp = fopen("nope.txt", "r");
    check(fp == NULL, "fopen missing");
    check(errno == ENOENT, "errno ENOENT");
}

static void test_getopt(void) {
    char *argv[6];
    int ch;
    int seen_l;
    int seen_w;
    argv[0] = "prog";
    argv[1] = "-lw";
    argv[2] = "-o";
    argv[3] = "out";
    argv[4] = "file";
    argv[5] = NULL;
    seen_l = 0;
    seen_w = 0;
    ch = getopt(5, argv, "lwo:");
    while (ch != -1) {
        if (ch == 'l')
            seen_l = 1;
        if (ch == 'w')
            seen_w = 1;
        if (ch == 'o')
            check(strcmp(optarg, "out") == 0, "optarg");
        ch = getopt(5, argv, "lwo:");
    }
    check(seen_l && seen_w, "getopt lw");
    check(optind == 4, "optind");
    check(strcmp(argv[optind], "file") == 0, "argv rest");
}

static void test_warn(void) {
    __progname = "prog";
    errno = ENOENT;
    warn("%s", "nope.txt");
    warnx("plain %d", 7);
}

int main(void) {
    fails = 0;
    test_file();
    test_getopt();
    test_warn();
    if (fails == 0)
        printf("ALL OK\n");
    else
        printf("%d FAILS\n", fails);
    return fails;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_file.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_file.bin" || fail "libc: FILE の検証が訳せない"
run_qemu "$TMP/libc_file.bin" "$TMP/libc_file.log" grep 'ALL OK' 3
grep -qx 'ALL OK' "$TMP/libc_file.log" || fail "libc: FILE / getopt の検証が通っていない"
grep -qx 'prog: nope.txt: No such file or directory' "$TMP/libc_file.log" || fail "libc: warn の表示が違う"
grep -qx 'prog: plain 7' "$TMP/libc_file.log" || fail "libc: warnx の表示が違う"
echo "ok: libc: FILE / getopt / warn"

# wc 移植 (段3 の受け入れ確認)。userland/ports/wc/wc.c を
# main 改名で取り込み、メモリ FS のファイルで数える
cat > "$TMP/libc_wc.c" <<'EOF'
/* wc 移植の検証: userland/ports/wc/wc.c を main 改名で取り込む。
 * #undef が無いので、取り込みはファイルの最後に置く。
 * 最新版は main から return するので、終了ステータスは
 * exit(wc_main(...)) で受ける */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wc_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[4];
    make_file("a.txt", "hello world\nfoo bar baz\n");
    make_file("b.txt", "one\n");
    argv[0] = "wc";
    argv[1] = "a.txt";
    argv[2] = "b.txt";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    exit(wc_main(3, argv));
    return 0;
}

#define main wc_main
#include "wc.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/wc "$TMP/libc_wc.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_wc.bin" || fail "libc: wc が訳せない"
run_qemu "$TMP/libc_wc.bin" "$TMP/libc_wc.log" grep '[exit 0]' 3
grep -qx '       2       5      24 a.txt' "$TMP/libc_wc.log" || fail "libc: wc の a.txt の数が違う"
grep -qx '       1       1       4 b.txt' "$TMP/libc_wc.log" || fail "libc: wc の b.txt の数が違う"
grep -qx '       3       6      28 total' "$TMP/libc_wc.log" || fail "libc: wc の total が違う"
grep -qx '\[exit 0\]' "$TMP/libc_wc.log" || fail "libc: wc の終了ステータスが違う"
echo "ok: libc: wc (2 ファイル + total)"

# 終了ステータスは main の戻り値 (printf の戻り文字数
# 14 ではない。2026-12-17、入口が t1 を退避していた)
cat > "$TMP/libc_exit.c" <<'EOF'
#include <stdio.h>
int main(void) {
    printf("Hello, World!\n");
    return 7;
}
EOF
# 入口は main の戻り値 a0 を退避して flush 後に戻す
# (sd a0 / ld a0)。t1 (6) の退避に戻っていないこと
"$IWAC" --asari -I libc "$TMP/libc_exit.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_exit.asari" || fail "libc: 終了ステータスの検証が訳せない"
sed -n '6,13p' "$TMP/libc_exit.asari" | grep -qx 'i sd 0 2 10 0' || fail "libc: 入口が main の戻り値 a0 を退避していない"
sed -n '6,13p' "$TMP/libc_exit.asari" | grep -qx 'i ld 10 2 0 0' || fail "libc: 入口が main の戻り値 a0 を戻していない"
echo "ok: libc: 終了ステータスは main の戻り値"

# fmt_scaled (util.h) の単体確認
cat > "$TMP/libc_fmt.c" <<'EOF'
#include <stdio.h>
#include <util.h>
int main(void) {
    char buf[FMT_SCALED_STRSIZE];
    fmt_scaled(512, buf); printf("%s\n", buf);
    fmt_scaled(1536, buf); printf("%s\n", buf);
    fmt_scaled(1048576, buf); printf("%s\n", buf);
    fmt_scaled(123456789, buf); printf("%s\n", buf);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_fmt.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/fmt_scaled.c "$TMP/libc_memio.c" > "$TMP/libc_fmt.bin" || fail "libc: fmt_scaled が訳せない"
run_qemu "$TMP/libc_fmt.bin" "$TMP/libc_fmt.log" grep '[exit 0]' 3
grep -qx '512' "$TMP/libc_fmt.log" || fail "libc: fmt_scaled 512 が違う"
grep -qx '1.5K' "$TMP/libc_fmt.log" || fail "libc: fmt_scaled 1536 が違う"
grep -qx '1.0M' "$TMP/libc_fmt.log" || fail "libc: fmt_scaled 1048576 が違う"
grep -qx '118M' "$TMP/libc_fmt.log" || fail "libc: fmt_scaled 123456789 が違う"
echo "ok: libc: fmt_scaled"

cat > "$TMP/libc_wc2.c" <<'EOF'
/* wc 移植の検証: userland/ports/wc/wc.c を main 改名で取り込む。
 * #undef が無いので、取り込みはファイルの最後に置く */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wc_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[5];
    make_file("a.txt", "hello world\nfoo bar baz\n");
    make_file("b.txt", "one\n");
    argv[0] = "wc";
    argv[1] = "-l";
    argv[2] = "a.txt";
    argv[3] = "nope.txt";
    argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    exit(wc_main(4, argv));
    return 0;
}

#define main wc_main
#include "wc.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/wc "$TMP/libc_wc2.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_wc2.bin" || fail "libc: wc (-l) が訳せない"
run_qemu "$TMP/libc_wc2.bin" "$TMP/libc_wc2.log" grep '[exit 1]' 3
grep -qx '       2 a.txt' "$TMP/libc_wc2.log" || fail "libc: wc -l の数が違う"
grep -qx 'wc: nope.txt: No such file or directory' "$TMP/libc_wc2.log" || fail "libc: wc の warn が違う"
grep -qx '\[exit 1\]' "$TMP/libc_wc2.log" || fail "libc: wc の終了ステータス (1) が違う"
echo "ok: libc: wc -l と無いファイルの warn"

# wc -c は fstat の近道を通る
sed 's/"-l"/"-c"/; s/"nope.txt"/"b.txt"/' "$TMP/libc_wc2.c" > "$TMP/libc_wc3.c"
"$IWAC" --bare -I libc -I userland/ports/wc "$TMP/libc_wc3.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_wc3.bin" || fail "libc: wc (-c) が訳せない"
run_qemu "$TMP/libc_wc3.bin" "$TMP/libc_wc3.log" grep '[exit 0]' 3
grep -qx '      24 a.txt' "$TMP/libc_wc3.log" || fail "libc: wc -c の a.txt が違う"
grep -qx '       4 b.txt' "$TMP/libc_wc3.log" || fail "libc: wc -c の b.txt が違う"
grep -qx '      28 total' "$TMP/libc_wc3.log" || fail "libc: wc -c の total が違う"
echo "ok: libc: wc -c (fstat の近道)"

# wc -m は文字数 (最新版 v1.32 本体の実装)。
# 日本語と全角空白: 7 文字、単語 2、バイト数とは分かれる
cat > "$TMP/libc_wc4.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int wc_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

int main(void) {
    char *argv[4];
    FILE *fp;
    fp = fopen("jp.txt", "w");
    fputs("あいう　えお\n", fp);
    fclose(fp);
    argv[0] = "wc";
    argv[1] = "-mlw";
    argv[2] = "jp.txt";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    exit(wc_main(3, argv));
    return 0;
}

#define main wc_main
#include "wc.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/wc "$TMP/libc_wc4.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_wc4.bin" || fail "libc: wc (-m) が訳せない"
run_qemu "$TMP/libc_wc4.bin" "$TMP/libc_wc4.log" grep '[exit 0]' 3
grep -qx '       1       2       7 jp.txt' "$TMP/libc_wc4.log" || fail "libc: wc -mlw の数が違う"
echo "ok: libc: wc -m (日本語と全角空白)"

# wc -h は単位接尾辞つき
sed 's/"-mlw"/"-hc"/' "$TMP/libc_wc4.c" > "$TMP/libc_wc5.c"
"$IWAC" --bare -I libc -I userland/ports/wc "$TMP/libc_wc5.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_wc5.bin" || fail "libc: wc (-h) が訳せない"
run_qemu "$TMP/libc_wc5.bin" "$TMP/libc_wc5.log" grep '[exit 0]' 3
grep -qx '     19 jp.txt' "$TMP/libc_wc5.log" || fail "libc: wc -hc の表示が違う"
echo "ok: libc: wc -h"

# wc の KosabaOS 向け ELF が組める
"$IWAC" -I libc userland/ports/wc/wc.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_wc.elf" || fail "libc: wc の KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_wc.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: wc の出力が ELF ではない"
echo "ok: libc: wc の KosabaOS 向け ELF"

# cat 移植の検証: userland/ports/cat/cat.c を main 改名で取り込む
# 最新版は main から戻る形なので、終了ステータスは
# exit(cat_main(...)) で受ける
cat > "$TMP/libc_cat.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cat_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[5];
    make_file("a.txt", "hello\n\nworld\n");
    make_file("b.txt", "one\n");
    argv[0] = "cat";
    argv[1] = "-n";
    argv[2] = "a.txt";
    argv[3] = "b.txt";
    argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    exit(cat_main(4, argv));
    return 0;
}

#define main cat_main
#include "cat.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/cat "$TMP/libc_cat.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_cat.bin" || fail "libc: cat が訳せない"
run_qemu "$TMP/libc_cat.bin" "$TMP/libc_cat.log" grep '[exit 0]' 3
grep -qx '     1	hello' "$TMP/libc_cat.log" || fail "libc: cat -n の1行目が違う"
grep -qx '     3	world' "$TMP/libc_cat.log" || fail "libc: cat -n の3行目が違う"
grep -qx '     1	one' "$TMP/libc_cat.log" || fail "libc: cat -n の b.txt が違う"
echo "ok: libc: cat -n"

# cat の素の形 (raw) と無いファイルの warn
sed 's/"-n"/"a.txt"/; s/argv\[2\] = "a.txt"/argv[2] = "nope.txt"/; s/argv\\[3\\] = "b.txt"/argv[3] = NULL/; s/kosaba_init(4/kosaba_init(3/; s/cat_main(4/cat_main(3/' "$TMP/libc_cat.c" > "$TMP/libc_cat2.c"
"$IWAC" --bare -I libc -I userland/ports/cat "$TMP/libc_cat2.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_cat2.bin" || fail "libc: cat (raw) が訳せない"
run_qemu "$TMP/libc_cat2.bin" "$TMP/libc_cat2.log" grep '[exit 1]' 3
grep -qx 'hello' "$TMP/libc_cat2.log" || fail "libc: cat raw の出力が違う"
grep -qx 'cat: nope.txt: No such file or directory' "$TMP/libc_cat2.log" || fail "libc: cat の warn が違う"
echo "ok: libc: cat raw と無いファイルの warn"

# cat の -b/-e/-s/-t/-v (空行の圧縮、行末の $、
# タブと制御文字の可視化)
cat > "$TMP/libc_cat3.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cat_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[4];
    make_file("ctrl.txt", "hello\n\n\n\tworld\001\177\n");
    argv[0] = "cat";
    argv[1] = "-bestv";
    argv[2] = "ctrl.txt";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    exit(cat_main(3, argv));
    return 0;
}

#define main cat_main
#include "cat.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/cat "$TMP/libc_cat3.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_cat3.bin" || fail "libc: cat (-bestv) が訳せない"
run_qemu "$TMP/libc_cat3.bin" "$TMP/libc_cat3.log" grep '[exit 0]' 3
grep -qxF '     1	hello$' "$TMP/libc_cat3.log" || fail "libc: cat -bestv の1行目が違う"
grep -qxF '      	$' "$TMP/libc_cat3.log" || fail "libc: cat -bestv の空行が違う"
grep -qxF '     2	^Iworld^A^?$' "$TMP/libc_cat3.log" || fail "libc: cat -bestv の制御文字表示が違う"
echo "ok: libc: cat -bestv"

# cat の stdin (-u) と日本語表示
cat > "$TMP/libc_cat4.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cat_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);
void memio_set_stdin(char *s);

int main(void) {
    char *argv[3];
    memio_set_stdin("日本語\nstdin\n");
    argv[0] = "cat";
    argv[1] = "-u";
    argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    exit(cat_main(2, argv));
    return 0;
}

#define main cat_main
#include "cat.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/cat "$TMP/libc_cat4.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_cat4.bin" || fail "libc: cat (stdin) が訳せない"
run_qemu "$TMP/libc_cat4.bin" "$TMP/libc_cat4.log" grep '[exit 0]' 3
grep -qx '日本語' "$TMP/libc_cat4.log" || fail "libc: cat stdin の日本語表示が違う"
grep -qx 'stdin' "$TMP/libc_cat4.log" || fail "libc: cat stdin の2行目が違う"
echo "ok: libc: cat -u と stdin の日本語表示"

# cat の KosabaOS 向け ELF が組める
"$IWAC" -I libc userland/ports/cat/cat.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_cat.elf" || fail "libc: cat の KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_cat.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: cat の出力が ELF ではない"
echo "ok: libc: cat の KosabaOS 向け ELF"

# head 移植の検証: userland/ports/head/head.c を main 改名で取り込む
# 最新版は main から戻る形なので、終了ステータスは
# exit(head_main(...)) で受ける
cat > "$TMP/libc_head.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int head_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[6];
    make_file("a.txt", "a1\na2\na3\n");
    make_file("b.txt", "b1\nb2\nb3\n");
    argv[0] = "head";
    argv[1] = "-n";
    argv[2] = "2";
    argv[3] = "a.txt";
    argv[4] = "b.txt";
    argv[5] = NULL;
    kosaba_init(5, argv, NULL);
    exit(head_main(5, argv));
    return 0;
}

#define main head_main
#include "head.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/head "$TMP/libc_head.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_head.bin" || fail "libc: head が訳せない"
run_qemu "$TMP/libc_head.bin" "$TMP/libc_head.log" grep '[exit 0]' 3
grep -qx '==> a.txt <==' "$TMP/libc_head.log" || fail "libc: head の見出しが違う"
grep -qx 'a2' "$TMP/libc_head.log" || fail "libc: head -n 2 の2行目が違う"
grep -qx 'b2' "$TMP/libc_head.log" || fail "libc: head -n 2 の b.txt が違う"
if grep -qx 'a3' "$TMP/libc_head.log"; then fail "libc: head が3行目まで出した"; fi
echo "ok: libc: head -n 2"

# head の旧形式 -1 と単独ファイル (見出しなし)
sed 's/argv\[1\] = "-n"/argv[1] = "-1"/; s/argv\[2\] = "2"/argv[2] = "a.txt"/; s/argv\[3\] = "a.txt"/argv[3] = NULL/; s/kosaba_init(5/kosaba_init(3/; s/head_main(5/head_main(3/' "$TMP/libc_head.c" > "$TMP/libc_head2.c"
"$IWAC" --bare -I libc -I userland/ports/head "$TMP/libc_head2.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_head2.bin" || fail "libc: head (旧形式) が訳せない"
run_qemu "$TMP/libc_head2.bin" "$TMP/libc_head2.log" grep '[exit 0]' 3
grep -qx 'a1' "$TMP/libc_head2.log" || fail "libc: head -1 の出力が違う"
if grep -qx 'a2' "$TMP/libc_head2.log"; then fail "libc: head -1 が2行目まで出した"; fi
echo "ok: libc: head 旧形式 -1"

# head の -c (日本語の先頭6バイト) と無いファイルの warn
cat > "$TMP/libc_head3.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int head_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[6];
    make_file("jp.txt", "日本語\n二行目\n");
    argv[0] = "head";
    argv[1] = "-c";
    argv[2] = "6";
    argv[3] = "jp.txt";
    argv[4] = "nope.txt";
    argv[5] = NULL;
    kosaba_init(5, argv, NULL);
    exit(head_main(5, argv));
    return 0;
}

#define main head_main
#include "head.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/head "$TMP/libc_head3.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_head3.bin" || fail "libc: head (-c) が訳せない"
run_qemu "$TMP/libc_head3.bin" "$TMP/libc_head3.log" grep '[exit 1]' 3
grep -qx '==> jp.txt <==' "$TMP/libc_head3.log" || fail "libc: head -c の見出しが違う"
grep -q '日本' "$TMP/libc_head3.log" || fail "libc: head -c の日本語表示が違う"
grep -qx 'head: nope.txt: No such file or directory' "$TMP/libc_head3.log" || fail "libc: head の warn が違う"
echo "ok: libc: head -c と無いファイルの warn"

# head の stdin と日本語表示
cat > "$TMP/libc_head4.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int head_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);
void memio_set_stdin(char *s);

int main(void) {
    char *argv[4];
    memio_set_stdin("日本語\n二行目\n");
    argv[0] = "head";
    argv[1] = "-n";
    argv[2] = "1";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    exit(head_main(3, argv));
    return 0;
}

#define main head_main
#include "head.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/head "$TMP/libc_head4.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_head4.bin" || fail "libc: head (stdin) が訳せない"
run_qemu "$TMP/libc_head4.bin" "$TMP/libc_head4.log" grep '[exit 0]' 3
grep -qx '日本語' "$TMP/libc_head4.log" || fail "libc: head stdin の日本語表示が違う"
if grep -qx '二行目' "$TMP/libc_head4.log"; then fail "libc: head stdin が2行目まで出した"; fi
echo "ok: libc: head stdin の日本語表示"

# head の KosabaOS 向け ELF が組める
"$IWAC" -I libc userland/ports/head/head.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_head.elf" || fail "libc: head の KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_head.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: head の出力が ELF ではない"
echo "ok: libc: head の KosabaOS 向け ELF"

# tail 移植の検証: userland/ports/tail/ を main 改名で取り込む
cat > "$TMP/libc_tail.c" <<'EOF'
#include <stdio.h>
#include <string.h>

int tail_main(int argc, char **argv);
void kosaba_init(int argc, char **argv, char **envp);

static void make_file(char *name, char *content) {
    FILE *fp;
    fp = fopen(name, "w");
    fputs(content, fp);
    fclose(fp);
}

int main(void) {
    char *argv[6];
    make_file("a.txt", "a1\na2\na3\n");
    make_file("b.txt", "b1\nb2\nb3\n");
    argv[0] = "tail";
    argv[1] = "-n";
    argv[2] = "2";
    argv[3] = "a.txt";
    argv[4] = "b.txt";
    argv[5] = NULL;
    kosaba_init(5, argv, NULL);
    tail_main(5, argv);
    return 0;
}

#define main tail_main
#include "tail.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/tail "$TMP/libc_tail.c" userland/ports/tail/forward.c userland/ports/tail/reverse.c userland/ports/tail/read.c userland/ports/tail/misc.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_tail.bin" || fail "libc: tail が訳せない"
run_qemu "$TMP/libc_tail.bin" "$TMP/libc_tail.log" grep '[exit 0]' 3
grep -qx '==> a.txt <==' "$TMP/libc_tail.log" || fail "libc: tail の見出しが違う"
grep -qx 'a3' "$TMP/libc_tail.log" || fail "libc: tail -n 2 の最終行が違う"
grep -qx 'b2' "$TMP/libc_tail.log" || fail "libc: tail -n 2 の b.txt が違う"
if grep -qx 'a1' "$TMP/libc_tail.log"; then fail "libc: tail が1行目まで出した"; fi
echo "ok: libc: tail -n 2"

# tail -r (逆順) と旧形式 +2 (2行目から)
sed 's/argv\[1\] = "-n"/argv[1] = "-r"/; s/argv\[2\] = "2"/argv[2] = "a.txt"/; s/argv\[3\] = "a.txt"/argv[3] = NULL/; s/kosaba_init(5/kosaba_init(3/; s/tail_main(5/tail_main(3/' "$TMP/libc_tail.c" > "$TMP/libc_tail2.c"
"$IWAC" --bare -I libc -I userland/ports/tail "$TMP/libc_tail2.c" userland/ports/tail/forward.c userland/ports/tail/reverse.c userland/ports/tail/read.c userland/ports/tail/misc.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_tail2.bin" || fail "libc: tail -r が訳せない"
run_qemu "$TMP/libc_tail2.bin" "$TMP/libc_tail2.log" grep '[exit 0]' 3
grep -a -A2 -x 'a3' "$TMP/libc_tail2.log" | grep -qx 'a2' || fail "libc: tail -r の順序が違う"
echo "ok: libc: tail -r"

# tail の KosabaOS 向け ELF が組める
"$IWAC" -I libc userland/ports/tail/tail.c userland/ports/tail/forward.c userland/ports/tail/reverse.c userland/ports/tail/read.c userland/ports/tail/misc.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_tail.elf" || fail "libc: tail の KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_tail.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: tail の出力が ELF ではない"
echo "ok: libc: tail の KosabaOS 向け ELF"

# opendir / readdir / closedir (ls 移植の土台)
cat > "$TMP/libc_dirent.c" <<'EOF'
#include <stdio.h>
#include <dirent.h>
#include <errno.h>
int main(void) {
    DIR *d;
    struct dirent *e;
    d = opendir("/d");
    if (d == NULL) {
        printf("opendir failed\n");
        return 1;
    }
    while ((e = readdir(d)) != NULL)
        printf("%s %d %d\n", e->d_name, e->d_type, e->d_namlen);
    rewinddir(d);
    e = readdir(d);
    printf("again %s\n", e->d_name);
    closedir(d);
    if (opendir("/d/a.txt") != NULL)
        printf("notdir accepted\n");
    else
        printf("errno %d\n", errno);
    printf("octal %d %d\n", 010, 0100000);
    if (opendir("/nope") != NULL)
        printf("missing accepted\n");
    else
        printf("errno %d\n", errno);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_dirent.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/malloc.c libc/dirent.c "$TMP/libc_memio.c" > "$TMP/libc_dirent.bin" || fail "libc: dirent の検証が訳せない"
run_qemu "$TMP/libc_dirent.bin" "$TMP/libc_dirent.log" grep '[exit 0]' 3
grep -qx 'a.txt 8 5' "$TMP/libc_dirent.log" || fail "libc: readdir のファイルが違う"
grep -qx 'sub 4 3' "$TMP/libc_dirent.log" || fail "libc: readdir のディレクトリが違う"
grep -qx 'again a.txt' "$TMP/libc_dirent.log" || fail "libc: rewinddir が効いていない"
grep -qx 'errno 20' "$TMP/libc_dirent.log" || fail "libc: opendir の ENOTDIR が違う"
grep -qx 'errno 2' "$TMP/libc_dirent.log" || fail "libc: opendir の ENOENT が違う"
grep -qx 'octal 8 32768' "$TMP/libc_dirent.log" || fail "libc: 8進リテラルが違う"
echo "ok: libc: opendir / readdir / closedir"

# fts (ls 移植の土台。木を辿って子リストを返す)
cat > "$TMP/libc_fts.c" <<'EOF'
#include <stdio.h>
#include <fts.h>
#include <string.h>
extern int memio_readdir_calls;
static int cmp(const FTSENT **a, const FTSENT **b) {
    return strcmp((*a)->fts_name, (*b)->fts_name);
}
int main(void) {
    char *argv[3];
    FTS *f;
    FTSENT *p;
    FTSENT *q;
    argv[0] = "/d";
    argv[1] = "/nope";
    argv[2] = NULL;
    f = fts_open(argv, FTS_PHYSICAL, cmp);
    printf("readdir after open %d\n", memio_readdir_calls);
    if (f == NULL) {
        printf("fts_open failed\n");
        return 1;
    }
    for (q = fts_children(f, 0); q != NULL; q = q->fts_link)
        printf("root %s %d %d\n", q->fts_name, q->fts_info, q->fts_errno);
    while ((p = fts_read(f)) != NULL) {
        printf("read %s %d %d %s\n", p->fts_name, p->fts_info,
               p->fts_level, p->fts_path);
        if (p->fts_info == FTS_D && p->fts_level == 0) {
            for (q = fts_children(f, 0); q != NULL; q = q->fts_link)
                printf("child %s %d\n", q->fts_name, q->fts_info);
            fts_set(f, p, FTS_SKIP);
        }
    }
    fts_close(f);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_fts.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/malloc.c libc/dirent.c libc/fts.c "$TMP/libc_memio.c" > "$TMP/libc_fts.bin" || fail "libc: fts の検証が訳せない"
run_qemu "$TMP/libc_fts.bin" "$TMP/libc_fts.log" grep '[exit 0]' 3
grep -qx 'readdir after open 0' "$TMP/libc_fts.log" || fail "libc: fts_open で木を全部作っている (遅延構築でない)"
grep -qx 'root /d 1 0' "$TMP/libc_fts.log" || fail "libc: fts の根 (ディレクトリ) が違う"
grep -qx 'root /nope 10 2' "$TMP/libc_fts.log" || fail "libc: fts の根 (無いパス) が違う"
grep -qx 'child a.txt 8' "$TMP/libc_fts.log" || fail "libc: fts の子 (ファイル) が違う"
grep -qx 'child sub 1' "$TMP/libc_fts.log" || fail "libc: fts の子 (ディレクトリ) が違う"
grep -qx 'read /d 6 0 /d' "$TMP/libc_fts.log" || fail "libc: fts の後始末 (FTS_DP) が違う"
if grep -qx 'read a.txt 8 1 /d/a.txt' "$TMP/libc_fts.log"; then fail "libc: fts の FTS_SKIP が効いていない"; fi
echo "ok: libc: fts_open / fts_read / fts_children"

# ls 移植 (段0)。/d の中身を -1 と -l で出す
cat > "$TMP/libc_ls.c" <<'EOF'
#include <stdio.h>
void kosaba_init(int argc, char **argv, char **envp);
int ls_main(int argc, char *argv[]);
int main(void) {
    char *argv[4];
    argv[0] = "ls";
    argv[1] = "-l";
    argv[2] = "/d";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    ls_main(3, argv);
    return 0;
}
#define main ls_main
#include "ls.c"
EOF
"$IWAC" --bare --caps big -I libc -I userland/ports/ls "$TMP/libc_ls.c" userland/ports/ls/print.c userland/ports/ls/cmp.c userland/ports/ls/util.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/env.c libc/getopt.c libc/locale.c libc/stat.c libc/fmt_scaled.c libc/dirent.c libc/fts.c libc/util.c libc/time.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_ls.bin" || fail "libc: ls が訳せない"
run_qemu "$TMP/libc_ls.bin" "$TMP/libc_ls.log" grep '[exit 0]' 3
grep -q ' a.txt$' "$TMP/libc_ls.log" || fail "libc: ls -l に a.txt が無い"
grep -q ' sub$' "$TMP/libc_ls.log" || fail "libc: ls -l に sub が無い"
grep -q '^-rw-r--r-- ' "$TMP/libc_ls.log" || fail "libc: ls -l のモード表示が違う"
grep -q '^drwxr-xr-x ' "$TMP/libc_ls.log" || fail "libc: ls -l のディレクトリ表示が違う"
echo "ok: libc: ls -l"

# 小物移植: echo / tr / cut / uniq / true / false
# fgrep は自前の固定文字列検索、od は OpenBSD hexdump の移植
for u in echo tr cut uniq fgrep od; do
    case $u in
        echo) set -- "hello world" ;;
        tr) set -- "HELLO" ;;
        cut) set -- "b" ;;
        uniq) set -- ".*2 a" ;;
        fgrep) set -- "hello" ;;
        od) set -- "0000000   41  42  0a.*" ;;
    esac
    cat > "$TMP/libc_$u.c" <<EOF2
#include <stdio.h>
void kosaba_init(int argc, char **argv, char **envp);
void memio_set_stdin(char *s);
int ${u}_main(int argc, char *argv[]);
int main(void) {
    char *argv[5];
EOF2
    case $u in
        echo)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    argv[0] = "echo"; argv[1] = "-n"; argv[2] = "hello";
    argv[3] = "world"; argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    echo_main(4, argv);
    printf("\n");
EOF2
            ;;
        tr)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    memio_set_stdin("hello\n");
    argv[0] = "tr"; argv[1] = "a-z"; argv[2] = "A-Z";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    tr_main(3, argv);
EOF2
            ;;
        cut)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    memio_set_stdin("a:b:c\n");
    argv[0] = "cut"; argv[1] = "-d:"; argv[2] = "-f2";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    cut_main(3, argv);
EOF2
            ;;
        uniq)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    memio_set_stdin("a\na\nb\n");
    argv[0] = "uniq"; argv[1] = "-c"; argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    uniq_main(2, argv);
EOF2
            ;;
        fgrep)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    memio_set_stdin("hello\nworld\nHELLO\n");
    argv[0] = "fgrep"; argv[1] = "-i"; argv[2] = "ell";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    fgrep_main(3, argv);
EOF2
            ;;
        od)
            cat >> "$TMP/libc_$u.c" <<'EOF2'
    memio_set_stdin("AB\n");
    argv[0] = "od"; argv[1] = "-A"; argv[2] = "x";
    argv[3] = "-t"; argv[4] = "x1";
    kosaba_init(5, argv, NULL);
    od_main(5, argv);
EOF2
            ;;
    esac
    inc="$u.c"
    if [ "$u" = "od" ]; then inc="hexdump.c"; fi
    cat >> "$TMP/libc_$u.c" <<EOF2
    return 0;
}
#define main ${u}_main
#include "$inc"
EOF2
    dir="userland/ports/$u"
    if [ "$u" = "fgrep" ]; then dir="userland/own/fgrep"; fi
    extra=""
    if [ "$u" = "tr" ]; then extra="userland/ports/tr/str.c"; fi
    if [ "$u" = "od" ]; then extra="userland/ports/od/conv.c userland/ports/od/display.c userland/ports/od/hexsyntax.c userland/ports/od/odsyntax.c userland/ports/od/parse.c libc/strdup.c"; fi
    # wchar.c は mblen / mbtowc を使う cut / uniq だけ
    # (全部に入れると od がノード数上限に当たる)
    if [ "$u" = "cut" ] || [ "$u" = "uniq" ]; then extra="$extra libc/wchar.c"; fi
    "$IWAC" --bare -I libc -I "$dir" "$TMP/libc_$u.c" $extra libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/getline.c "$TMP/libc_memio.c" > "$TMP/libc_$u.bin" || fail "libc: $u が訳せない"
    run_qemu "$TMP/libc_$u.bin" "$TMP/libc_$u.log" grep '[exit 0]' 3
    grep -qx "$1" "$TMP/libc_$u.log" || fail "libc: $u の出力が違う"
    echo "ok: libc: $u"
done
# tee / true / false / kod はコンパイル確認
# (kod は自前実装 od の残し)
for u in tee true false kod; do
    dir="userland/ports/$u"
    if [ "$u" = "kod" ]; then dir="userland/own/kod"; fi
    extra=""
    if [ "$u" = "tee" ]; then extra="libc/signal.c"; fi
    "$IWAC" -I libc -I "$dir" "$dir/$u.c" $extra libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_$u.elf" || fail "libc: $u が訳せない"
    echo "ok: libc: $u (コンパイル)"
done

# signal / kill: memio 相手に libc/signal.c の
# 写しの論理と、OpenBSD kill の引数解釈を見る。
# OS の実挙動 (Ctrl-C 等) はここでは確かめられない
cat > "$TMP/libc_signal.c" <<'EOF'
#include <stdio.h>
#include <signal.h>
#include <errno.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memio_set_pending(int sig);
extern int memio_last_pid;
extern int memio_last_sig;
int kill_main(int argc, char *argv[]);
static void on_int(int sig) {
}
static int check_signal(void) {
    int bad;
    bad = 0;
    if (signal(SIGINT, SIG_IGN) != SIG_DFL) bad++;
    if (sig_get_disposition(SIGINT) != 1) bad++;
    if (signal(SIGINT, on_int) != SIG_IGN) bad++;
    if (sig_get_disposition(SIGINT) != 2) bad++;
    if (signal(SIGINT, SIG_DFL) != on_int) bad++;
    if (signal(SIGKILL, SIG_IGN) != SIG_ERR) bad++;
    if (errno != EINVAL) bad++;
    if (signal(1, SIG_IGN) != SIG_ERR) bad++;
    if (sig_take_pending(SIGINT) != 0) bad++;
    memio_set_pending(SIGINT);
    if (sig_take_pending(SIGINT) != 1) bad++;
    if (sig_take_pending(SIGINT) != 0) bad++;
    if (getpid() != 42) bad++;
    if (getppid() != 4) bad++;
    if (kill(42, SIGTERM) != 0) bad++;
    if (memio_last_pid != 42 || memio_last_sig != 15) bad++;
    if (kill(9999, SIGTERM) != -1 || errno != ESRCH) bad++;
    if (kill(0, SIGTERM) != -1 || errno != ESRCH) bad++;
    if (kill(-1, SIGTERM) != -1 || errno != ESRCH) bad++;
    if (kill(42, 1) != -1 || errno != EINVAL) bad++;
    if (kill(42, 0) != 0) bad++;
    if (memio_last_pid != 42 || memio_last_sig != 0) bad++;
    if (kill(9999, 0) != -1 || errno != ESRCH) bad++;
    if (raise(SIGINT) != 0) bad++;
    if (memio_last_pid != 42 || memio_last_sig != 2) bad++;
    if (raise(1) != -1 || errno != EINVAL) bad++;
    return bad;
}
static int check_sigset(void) {
    sigset_t set;
    sigset_t oset;
    int bad;
    bad = 0;
    /* 集合の操作 */
    if (sigemptyset(&set) != 0) bad++;
    if (sigismember(&set, SIGINT) != 0) bad++;
    if (sigaddset(&set, SIGINT) != 0) bad++;
    if (sigismember(&set, SIGINT) != 1) bad++;
    if (sigismember(&set, SIGTERM) != 0) bad++;
    if (sigdelset(&set, SIGINT) != 0) bad++;
    if (sigismember(&set, SIGINT) != 0) bad++;
    if (sigfillset(&set) != 0) bad++;
    if (sigismember(&set, SIGINT) != 1) bad++;
    if (sigismember(&set, SIGTERM) != 1) bad++;
    if (sigaddset(&set, 0) != -1) bad++;
    if (errno != EINVAL) bad++;
    if (sigaddset(&set, NSIG) != -1) bad++;
    if (sigismember(&set, -1) != -1) bad++;
    /* マスクの変更と問い合わせ。初期値は空 */
    if (sigprocmask(SIG_BLOCK, NULL, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 0) bad++;
    if (sigemptyset(&set) != 0) bad++;
    if (sigaddset(&set, SIGINT) != 0) bad++;
    if (sigprocmask(SIG_BLOCK, &set, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 0) bad++;
    if (sigprocmask(SIG_BLOCK, NULL, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 1) bad++;
    if (sigismember(&oset, SIGTERM) != 0) bad++;
    /* 追加で SIGTERM も止める */
    if (sigemptyset(&set) != 0) bad++;
    if (sigaddset(&set, SIGTERM) != 0) bad++;
    if (sigprocmask(SIG_BLOCK, &set, NULL) != 0)
        bad++;
    if (sigprocmask(0, NULL, &oset) != 0) bad++;
    if (sigismember(&oset, SIGINT) != 1) bad++;
    if (sigismember(&oset, SIGTERM) != 1) bad++;
    /* SIGINT だけ解除 */
    if (sigemptyset(&set) != 0) bad++;
    if (sigaddset(&set, SIGINT) != 0) bad++;
    if (sigprocmask(SIG_UNBLOCK, &set, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 1) bad++;
    if (sigprocmask(SIG_UNBLOCK, NULL, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 0) bad++;
    if (sigismember(&oset, SIGTERM) != 1) bad++;
    /* 全入りで置き換え。SIGKILL は止まらない */
    if (sigfillset(&set) != 0) bad++;
    if (sigprocmask(SIG_SETMASK, &set, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGTERM) != 1) bad++;
    if (sigprocmask(SIG_SETMASK, NULL, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 1) bad++;
    if (sigismember(&oset, SIGTERM) != 1) bad++;
    if (sigismember(&oset, SIGKILL) != 0) bad++;
    /* 空で置き換えて戻す (BDB の形) */
    if (sigemptyset(&set) != 0) bad++;
    if (sigprocmask(SIG_SETMASK, &set, NULL) != 0)
        bad++;
    if (sigprocmask(SIG_SETMASK, NULL, &oset) != 0)
        bad++;
    if (sigismember(&oset, SIGINT) != 0) bad++;
    if (sigismember(&oset, SIGTERM) != 0) bad++;
    /* 不正な how は EINVAL、問い合わせでは無視 */
    if (sigprocmask(99, &set, NULL) != -1) bad++;
    if (errno != EINVAL) bad++;
    if (sigprocmask(99, NULL, &oset) != 0) bad++;
    return bad;
}
int main(void) {
    char *argv[4];
    int bad;
    bad = check_signal();
    bad += check_sigset();
    printf("signal bad=%d\n", bad);
    /* kill 本体は exit する。引数は memio が出す */
    argv[0] = "kill"; argv[1] = "-TERM"; argv[2] = "3";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    kill_main(3, argv);
    return 0;
}
#define main kill_main
#include "kill.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/kill "$TMP/libc_signal.c" libc/signal.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_signal.bin" || fail "libc: signal / kill が訳せない"
run_qemu "$TMP/libc_signal.bin" "$TMP/libc_signal.log" grep '[exit 0]' 3
grep -qx 'signal bad=0' "$TMP/libc_signal.log" || fail "libc: signal の写しが違う"
grep -qx 'kill 3 15' "$TMP/libc_signal.log" || fail "libc: kill の引数解釈が違う"
cat > "$TMP/libc_kill_l.c" <<'EOF'
#include <stdio.h>
void kosaba_init(int argc, char **argv, char **envp);
int kill_main(int argc, char *argv[]);
int main(void) {
    char *argv[3];
    argv[0] = "kill"; argv[1] = "-l"; argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    kill_main(2, argv);
    return 0;
}
#define main kill_main
#include "kill.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/kill "$TMP/libc_kill_l.c" libc/signal.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_kill_l.bin" || fail "libc: kill -l が訳せない"
run_qemu "$TMP/libc_kill_l.bin" "$TMP/libc_kill_l.log" grep '[exit 0]' 3
grep -qx 'INT KILL TERM ' "$TMP/libc_kill_l.log" || fail "libc: kill -l の一覧が違う"
echo "ok: libc: signal / kill"

# ktime: memio 相手に解決の順序 (/bin/hello に
# 当たる) と -p 表示、終了ステータスの受け渡しを
# 見る。OS の実挙動はここでは確かめられない。
# 受け口は共通の memio へ入れず ktime 専用にする:
# 共通側へ足すと全 libc テストのバイナリが膨らみ、
# FILE / getopt の検証が壊れた (2026-12-19 CI)
cat > "$TMP/libc_ktime_memio.c" <<'EOF'
/* ktime 用の受け口: job_run / job_wait /
 * clock_gettime の代わり。/bin/hello だけ
 * 起動でき、終了ステータスは 3、時計は
 * 読むたび 1500ms 進む。実挙動ではなく
 * 解決の順序と表示の論理を見るためのもの */
#include <time.h>
static long mem_clock_ms;
int clock_gettime(int clk_id, struct timespec *tp) {
    if (clk_id != CLOCK_MONOTONIC)
        return -1;
    mem_clock_ms += 1500;
    tp->tv_sec = mem_clock_ms / 1000;
    tp->tv_nsec = (mem_clock_ms % 1000) * 1000000;
    return 0;
}
int kosaba_job_run(char *path, char *args) {
    int i;
    char *want;
    want = "/bin/hello";
    for (i = 0; want[i] != 0; i++) {
        if (path[i] != want[i])
            return -1;
    }
    if (path[i] != 0)
        return -1;
    return 1;
}
int kosaba_job_wait(int job) {
    if (job != 1)
        return -1;
    return 3;
}
EOF
cat > "$TMP/libc_ktime.c" <<'EOF'
#include <stdio.h>
void kosaba_init(int argc, char **argv, char **envp);
int ktime_main(int argc, char *argv[]);
int main(void) {
    char *argv[5];
    int st;
    argv[0] = "ktime"; argv[1] = "-p"; argv[2] = "hello";
    argv[3] = "x"; argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    st = ktime_main(4, argv);
    printf("ktime status=%d\n", st);
    return 0;
}
#define main ktime_main
#include "ktime.c"
EOF
"$IWAC" --bare -I libc -I userland/own/ktime "$TMP/libc_ktime.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/env.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/time.c "$TMP/libc_memio.c" "$TMP/libc_ktime_memio.c" > "$TMP/libc_ktime.bin" || fail "libc: ktime が訳せない"
run_qemu "$TMP/libc_ktime.bin" "$TMP/libc_ktime.log" grep '[exit 0]' 3
grep -qx 'real 1.50' "$TMP/libc_ktime.log" || fail "libc: ktime の実時間表示が違う"
grep -qx 'ktime status=3' "$TMP/libc_ktime.log" || fail "libc: ktime の終了ステータスが違う"
echo "ok: libc: ktime"

# cp / mv / rm / mkdir / rmdir: メモリ FS 相手に
# 本体と libc/file.c の論理を見る。OS の実挙動
# (syscall 12〜16 / 60 の実体) はここでは
# 確かめられない。受け口は共通の memio へ入れず
# 専用にする (ktime と同じ理由)
cat > "$TMP/libc_fileops_fs.c" <<'EOF'
/* file-utils 用の受け口: kosaba_io.c の代わり。
 * 小さいメモリ FS を持ち、open / stat /
 * kosaba_* の相手をする。OS の実挙動ではなく
 * cp/mv/rm/mkdir/rmdir 本体と libc/file.c の
 * 論理を見るためのもの */
#include <string.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdarg.h>

static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}

#define MEM_NFILE 24
#define MEM_SIZE 1024
#define MEM_PATH 64

static char mem_names[MEM_NFILE][MEM_PATH];
static char mem_data[MEM_NFILE][MEM_SIZE];
static long mem_len[MEM_NFILE];
static long mem_pos[MEM_NFILE];
static int mem_used[MEM_NFILE];
static int mem_isdir[MEM_NFILE];
static int mem_mode[MEM_NFILE];
static char mem_cwd[MEM_PATH];
static mode_t mem_umask;

static void mem_add(char *path, int isdir, int mode,
                    char *data) {
    int i;
    int j;
    for (i = 0; i < MEM_NFILE; i++) {
        if (!mem_used[i])
            break;
    }
    strcpy(mem_names[i], path);
    mem_used[i] = 1;
    mem_isdir[i] = isdir;
    mem_mode[i] = mode;
    mem_pos[i] = 0;
    mem_len[i] = 0;
    if (data != NULL) {
        for (j = 0; data[j] != 0; j++)
            mem_data[i][j] = data[j];
        mem_len[i] = j;
    }
}

void memfs_init(void) {
    strcpy(mem_cwd, "/");
    mem_umask = 022;
    mem_add("/", 1, 0755, NULL);
    mem_add("/src.txt", 0, 0644, "hello\n");
    mem_add("/exec.sh", 0, 0755, "x\n");
    mem_add("/d", 1, 0755, NULL);
    mem_add("/d/a.txt", 0, 0644, "aaa\n");
    mem_add("/d/sub", 1, 0755, NULL);
    mem_add("/d/sub/b.txt", 0, 0644, "bbb\n");
    mem_add("/empty", 1, 0755, NULL);
    mem_add("/p", 1, 0755, NULL);
    mem_add("/p/q", 1, 0755, NULL);
}

/* 相対パスを cwd とつないで正規化する
 * (末尾の / は落とす。"." ".." は扱わない) */
static void mem_resolve(char *path, char *out) {
    int n;
    if (path[0] == '/') {
        strcpy(out, path);
    } else {
        strcpy(out, mem_cwd);
        if (strcmp(mem_cwd, "/") != 0)
            strcat(out, "/");
        strcat(out, path);
    }
    n = strlen(out);
    while (n > 1 && out[n - 1] == '/') {
        out[n - 1] = 0;
        n--;
    }
}

static int mem_find(char *path) {
    char full[MEM_PATH];
    int i;
    mem_resolve(path, full);
    for (i = 0; i < MEM_NFILE; i++) {
        if (mem_used[i] &&
            strcmp(mem_names[i], full) == 0)
            return i;
    }
    return -1;
}

static int mem_parent_ok(char *full) {
    char parent[MEM_PATH];
    char *slash;
    int i;
    strcpy(parent, full);
    slash = strrchr(parent, '/');
    if (slash == parent)
        return 1;
    *slash = 0;
    for (i = 0; i < MEM_NFILE; i++) {
        if (mem_used[i] && mem_isdir[i] &&
            strcmp(mem_names[i], parent) == 0)
            return 1;
    }
    return 0;
}

mode_t umask(mode_t mask) {
    mode_t old;
    old = mem_umask;
    mem_umask = mask & 0777;
    return old;
}

int open(char *path, int flags, ...) {
    char full[MEM_PATH];
    int i;
    int mode;
    va_list ap;
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    mem_resolve(path, full);
    i = mem_find(path);
    if (flags & O_CREAT) {
        if (i < 0) {
            if (!mem_parent_ok(full)) {
                errno = ENOENT;
                return -1;
            }
            mem_add(full, 0, 0644, NULL);
            i = mem_find(path);
            if (mode != 0)
                mem_mode[i] = mode & 07777 & ~mem_umask;
        }
        if (mem_isdir[i]) {
            errno = EISDIR;
            return -1;
        }
        if (flags & O_TRUNC)
            mem_len[i] = 0;
        mem_pos[i] = 0;
        if (flags & O_APPEND)
            mem_pos[i] = mem_len[i];
        return i + 3;
    }
    if (i < 0) {
        errno = ENOENT;
        return -1;
    }
    mem_pos[i] = 0;
    return i + 3;
}

long read(int fd, void *buf, unsigned long count) {
    char *dst;
    long n;
    long i;
    long k;
    dst = buf;
    if (fd == 0)
        return 0;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    n = mem_len[i] - mem_pos[i];
    if (n > count)
        n = count;
    for (k = 0; k < n; k++)
        dst[k] = mem_data[i][mem_pos[i] + k];
    mem_pos[i] = mem_pos[i] + n;
    return n;
}

long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    long k;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
        return count;
    }
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    for (k = 0; k < count; k++) {
        if (mem_pos[i] < MEM_SIZE)
            mem_data[i][mem_pos[i]] = src[k];
        mem_pos[i] = mem_pos[i] + 1;
    }
    if (mem_pos[i] > mem_len[i])
        mem_len[i] = mem_pos[i];
    return count;
}

int close(int fd) {
    return 0;
}

long lseek(int fd, long offset, int whence) {
    int i;
    long base;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    base = 0;
    if (whence == 1)
        base = mem_pos[i];
    if (whence == 2)
        base = mem_len[i];
    mem_pos[i] = base + offset;
    if (mem_pos[i] < 0)
        mem_pos[i] = 0;
    return mem_pos[i];
}

static void mem_fill_stat(int i, struct stat *sb) {
    sb->st_dev = 1;
    sb->st_ino = i + 1;
    sb->st_mode = mem_mode[i] |
        (mem_isdir[i] ? S_IFDIR : S_IFREG);
    sb->st_nlink = 1;
    sb->st_uid = 1000;
    sb->st_gid = 1000;
    sb->st_rdev = 0;
    sb->st_size = mem_len[i];
    sb->st_atime = 0;
    sb->st_mtime = 0;
    sb->st_ctime = 0;
    sb->st_blksize = 512;
    sb->st_blocks = 1;
    sb->st_flags = 0;
    sb->st_atim.tv_sec = 0;
    sb->st_atim.tv_nsec = 0;
    sb->st_mtim.tv_sec = 0;
    sb->st_mtim.tv_nsec = 0;
    sb->st_ctim.tv_sec = 0;
    sb->st_ctim.tv_nsec = 0;
}

int stat(char *path, struct stat *sb) {
    int i;
    i = mem_find(path);
    if (i < 0) {
        errno = ENOENT;
        return -1;
    }
    mem_fill_stat(i, sb);
    return 0;
}

int lstat(char *path, struct stat *sb) {
    return stat(path, sb);
}

int fstat(int fd, struct stat *sb) {
    int i;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i]) {
        errno = EBADF;
        return -1;
    }
    mem_fill_stat(i, sb);
    return 0;
}

int kosaba_readdir(int index, char *name, char *path) {
    char full[MEM_PATH];
    int i;
    int seen;
    int plen;
    mem_resolve(path, full);
    if (mem_find(path) < 0)
        return -1;
    plen = strlen(full);
    seen = 0;
    for (i = 0; i < MEM_NFILE; i++) {
        char *rest;
        char *row;
        if (!mem_used[i])
            continue;
        if (strcmp(mem_names[i], full) == 0)
            continue;
        /* 2次元配列の行へ直接足すと行の大きさで
         * 増えるので、いったんポインタへ受ける */
        row = mem_names[i];
        if (plen == 1) {
            /* 根: 先頭の / の次に / が無いもの */
            rest = row + 1;
            if (strchr(rest, '/') != NULL)
                continue;
        } else {
            if (strncmp(mem_names[i], full, plen) != 0)
                continue;
            if (mem_names[i][plen] != '/')
                continue;
            rest = row + plen + 1;
            if (strchr(rest, '/') != NULL)
                continue;
        }
        if (seen == index) {
            strcpy(name, rest);
            return mem_isdir[i] ? 2 : 1;
        }
        seen++;
    }
    return 0;
}

int kosaba_unlink(char *path) {
    int i;
    i = mem_find(path);
    if (i < 0 || mem_isdir[i])
        return -1;
    mem_used[i] = 0;
    return 0;
}

int kosaba_mkdir(char *path) {
    char full[MEM_PATH];
    mem_resolve(path, full);
    if (mem_find(path) >= 0)
        return -1;
    if (!mem_parent_ok(full))
        return -1;
    mem_add(full, 1, 0755, NULL);
    return 0;
}

int kosaba_rmdir(char *path) {
    char full[MEM_PATH];
    int i;
    int plen;
    i = mem_find(path);
    if (i < 0 || !mem_isdir[i])
        return -1;
    mem_resolve(path, full);
    plen = strlen(full);
    for (i = 0; i < MEM_NFILE; i++) {
        if (!mem_used[i])
            continue;
        if (strncmp(mem_names[i], full, plen) == 0 &&
            mem_names[i][plen] == '/')
            return -1;
    }
    i = mem_find(path);
    mem_used[i] = 0;
    return 0;
}

int kosaba_chdir(char *path) {
    char full[MEM_PATH];
    int i;
    i = mem_find(path);
    if (i < 0 || !mem_isdir[i])
        return -1;
    mem_resolve(path, full);
    strcpy(mem_cwd, full);
    return 0;
}

int kosaba_getcwd(char *buf, int size) {
    if (strlen(mem_cwd) + 1 > size)
        return -1;
    strcpy(buf, mem_cwd);
    return strlen(mem_cwd) + 1;
}

int kosaba_chmod(char *path, int mode) {
    int i;
    i = mem_find(path);
    if (i < 0)
        return -1;
    mem_mode[i] = mode & 07777;
    return 0;
}

/* flock / fsync / ftruncate の相手 (87〜89)。
 * 失敗は負の errno で返す形に合わせる。
 * ロックの競合は相手がいないので成功だけ */
int kosaba_flock(int fd, int operation) {
    int i;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i])
        return -EBADF;
    return 0;
}

int kosaba_fsync(int fd) {
    int i;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i])
        return -EBADF;
    return 0;
}

int kosaba_ftruncate(int fd, long length) {
    int i;
    long k;
    i = fd - 3;
    if (i < 0 || i >= MEM_NFILE || !mem_used[i])
        return -EBADF;
    if (length < 0)
        return -EINVAL;
    if (length > MEM_SIZE)
        length = MEM_SIZE;
    for (k = mem_len[i]; k < length; k++)
        mem_data[i][k] = 0;
    mem_len[i] = length;
    return 0;
}

/* mv のように exit する本体の後始末確認用。
 * 設定されていれば _exit の前に1回呼ぶ */
void (*memfs_on_exit)(int);

void _exit(int status) {
    char *msg;
    void (*hook)(int);
    if (memfs_on_exit != NULL) {
        hook = memfs_on_exit;
        memfs_on_exit = NULL;
        (*hook)(status);
    }
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc(48 + status);
    uart_putc(93);
    uart_putc(10);
    while (1) {
    }
}

static long mmap_arena[262144];
static long mmap_used;

void *mmap(void *addr, unsigned long length, int prot,
           int flags, int fd, long offset) {
    long len;
    char *p;
    long base;
    long aligned;
    if (addr != NULL || fd != -1 ||
        !(flags & MAP_ANONYMOUS) ||
        (flags & MAP_SHARED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    len = (length + 4095) & (-4096);
    base = (long)mmap_arena;
    aligned = (base + mmap_used + 4095) & (-4096);
    if (aligned + len > base + 2097152) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    mmap_used = (aligned - base) + len;
    p = (char *)aligned;
    return p;
}

int munmap(void *addr, unsigned long length) {
    return 0;
}

int isatty(int fd) { return 0; }
int getuid(void) { return 1000; }
int getpid(void) { return 42; }
int getppid(void) { return 4; }
long readlink(char *path, char *buf,
              unsigned long bufsize) {
    errno = ENOSYS;
    return -1;
}
int pledge(char *promises, char *execpromises) {
    return 0;
}
int ioctl(int fd, unsigned long request, ...) {
    errno = ENOSYS;
    return -1;
}
unsigned int sleep(unsigned int seconds) {
    return 0;
}
EOF
cat > "$TMP/libc_cp.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
int cp_main(int argc, char *argv[]);
static int check_file(char *path, char *want) {
    FILE *fp;
    char buf[64];
    fp = fopen(path, "r");
    if (fp == NULL)
        return 1;
    if (fgets(buf, sizeof buf, fp) == NULL)
        return 1;
    fclose(fp);
    return strcmp(buf, want) != 0;
}
int main(void) {
    char *argv[5];
    struct stat sb;
    int bad;
    bad = 0;
    memfs_init();
    argv[0] = "cp"; argv[1] = "/src.txt";
    argv[2] = "/dst.txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (cp_main(3, argv) != 0) bad++;
    if (check_file("/dst.txt", "hello\n")) bad++;
    argv[0] = "cp"; argv[1] = "-R"; argv[2] = "/d";
    argv[3] = "/e"; argv[4] = NULL;
    optind = 1;
    kosaba_init(4, argv, NULL);
    if (cp_main(4, argv) != 0) bad++;
    if (check_file("/e/a.txt", "aaa\n")) bad++;
    if (check_file("/e/sub/b.txt", "bbb\n")) bad++;
    argv[0] = "cp"; argv[1] = "/exec.sh";
    argv[2] = "/exec2"; argv[3] = NULL;
    optind = 1;
    kosaba_init(3, argv, NULL);
    if (cp_main(3, argv) != 0) bad++;
    if (stat("/exec2", &sb) != 0) bad++;
    else if (!(sb.st_mode & 0100)) bad++;
    printf("cp bad=%d\n", bad);
    return 0;
}
#define main cp_main
#include "cp.c"
#include "utils.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/cp "$TMP/libc_cp.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_cp.bin" || fail "libc: cp が訳せない"
run_qemu "$TMP/libc_cp.bin" "$TMP/libc_cp.log" grep 'cp bad=' 3
grep -qx 'cp bad=0' "$TMP/libc_cp.log" || fail "libc: cp の結果が違う"
echo "ok: libc: cp"
cat > "$TMP/libc_mv.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
extern void (*memfs_on_exit)(int);
int mv_main(int argc, char *argv[]);
static int check_file(char *path, char *want) {
    FILE *fp;
    char buf[64];
    fp = fopen(path, "r");
    if (fp == NULL)
        return 1;
    if (fgets(buf, sizeof buf, fp) == NULL)
        return 1;
    fclose(fp);
    return strcmp(buf, want) != 0;
}
static void after_file(int status) {
    struct stat sb;
    int bad;
    bad = 0;
    if (status != 0) bad++;
    if (stat("/src.txt", &sb) == 0) bad++;
    if (check_file("/moved.txt", "hello\n")) bad++;
    printf("mv bad=%d\n", bad);
}
int main(void) {
    char *argv[4];
    memfs_init();
    argv[0] = "mv"; argv[1] = "/src.txt";
    argv[2] = "/moved.txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    memfs_on_exit = after_file;
    mv_main(3, argv);
    return 0;
}
#define main mv_main
#include "mv.c"
#include "cp.c"
#include "rm.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/mv "$TMP/libc_mv.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_mv.bin" || fail "libc: mv が訳せない"
run_qemu "$TMP/libc_mv.bin" "$TMP/libc_mv.log" grep 'mv bad=' 3
grep -qx 'mv bad=0' "$TMP/libc_mv.log" || fail "libc: mv の結果が違う"
echo "ok: libc: mv"
cat > "$TMP/libc_rm.c" <<'EOF'
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
int rm_main(int argc, char *argv[]);
int main(void) {
    char *argv[5];
    struct stat sb;
    int bad;
    bad = 0;
    memfs_init();
    argv[0] = "rm"; argv[1] = "/src.txt";
    argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    if (rm_main(2, argv) != 0) bad++;
    if (stat("/src.txt", &sb) == 0) bad++;
    optind = 1;
    argv[0] = "rm"; argv[1] = "-r"; argv[2] = "/d";
    argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (rm_main(3, argv) != 0) bad++;
    if (stat("/d", &sb) == 0) bad++;
    if (stat("/d/a.txt", &sb) == 0) bad++;
    optind = 1;
    argv[0] = "rm"; argv[1] = "-f";
    argv[2] = "/nonexistent"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (rm_main(3, argv) != 0) bad++;
    printf("rm bad=%d\n", bad);
    return 0;
}
#define main rm_main
#include "rm.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/rm "$TMP/libc_rm.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_rm.bin" || fail "libc: rm が訳せない"
run_qemu "$TMP/libc_rm.bin" "$TMP/libc_rm.log" grep 'rm bad=' 3
grep -qx 'rm bad=0' "$TMP/libc_rm.log" || fail "libc: rm の結果が違う"
echo "ok: libc: rm"
cat > "$TMP/libc_mkdir.c" <<'EOF'
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
int mkdir_main(int argc, char *argv[]);
int main(void) {
    char *argv[6];
    struct stat sb;
    int bad;
    bad = 0;
    memfs_init();
    argv[0] = "mkdir"; argv[1] = "-p";
    argv[2] = "/x/y/z"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (mkdir_main(3, argv) != 0) bad++;
    if (stat("/x/y/z", &sb) != 0) bad++;
    else if (!S_ISDIR(sb.st_mode)) bad++;
    optind = 1;
    argv[0] = "mkdir"; argv[1] = "-m";
    argv[2] = "700"; argv[3] = "/secret";
    argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    if (mkdir_main(4, argv) != 0) bad++;
    if (stat("/secret", &sb) != 0) bad++;
    else if ((sb.st_mode & 0777) != 0700) bad++;
    printf("mkdir bad=%d\n", bad);
    return 0;
}
#define main mkdir_main
#include "mkdir.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/mkdir "$TMP/libc_mkdir.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_mkdir.bin" || fail "libc: mkdir が訳せない"
run_qemu "$TMP/libc_mkdir.bin" "$TMP/libc_mkdir.log" grep 'mkdir bad=' 3
grep -qx 'mkdir bad=0' "$TMP/libc_mkdir.log" || fail "libc: mkdir の結果が違う"
echo "ok: libc: mkdir"
cat > "$TMP/libc_rmdir.c" <<'EOF'
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
int rmdir_main(int argc, char *argv[]);
int main(void) {
    char *argv[5];
    struct stat sb;
    int bad;
    bad = 0;
    memfs_init();
    argv[0] = "rmdir"; argv[1] = "/empty";
    argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    if (rmdir_main(2, argv) != 0) bad++;
    if (stat("/empty", &sb) == 0) bad++;
    optind = 1;
    argv[0] = "rmdir"; argv[1] = "-p";
    argv[2] = "/p/q"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (rmdir_main(3, argv) != 0) bad++;
    if (stat("/p", &sb) == 0) bad++;
    printf("rmdir bad=%d\n", bad);
    return 0;
}
#define main rmdir_main
#include "rmdir.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/rmdir "$TMP/libc_rmdir.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_rmdir.bin" || fail "libc: rmdir が訳せない"
run_qemu "$TMP/libc_rmdir.bin" "$TMP/libc_rmdir.log" grep 'rmdir bad=' 3
grep -qx 'rmdir bad=0' "$TMP/libc_rmdir.log" || fail "libc: rmdir の結果が違う"
echo "ok: libc: rmdir"
# chmod / basename / dirname / yes / pwd 移植
# (2026-12-24)。chmod はメモリ FS 相手に
# 実行ビットの付け外しと -R を見る
cat > "$TMP/libc_chmod.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
int chmod_main(int argc, char *argv[]);
static int mode_of(char *path) {
    struct stat sb;
    if (stat(path, &sb) != 0)
        return -1;
    return sb.st_mode & 07777;
}
int main(void) {
    char *argv[6];
    int bad;
    bad = 0;
    memfs_init();
    /* +x で実行ビットが立つ (0644 -> 0755) */
    argv[0] = "chmod"; argv[1] = "+x";
    argv[2] = "/src.txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (chmod_main(3, argv) != 0) bad++;
    if (mode_of("/src.txt") != 0755) bad++;
    /* 8進で付け直す */
    optind = 1;
    argv[0] = "chmod"; argv[1] = "600";
    argv[2] = "/src.txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (chmod_main(3, argv) != 0) bad++;
    if (mode_of("/src.txt") != 0600) bad++;
    /* u+x は所有者だけ */
    optind = 1;
    argv[0] = "chmod"; argv[1] = "u+x";
    argv[2] = "/src.txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (chmod_main(3, argv) != 0) bad++;
    if (mode_of("/src.txt") != 0700) bad++;
    /* -R で木を辿る */
    optind = 1;
    argv[0] = "chmod"; argv[1] = "-R";
    argv[2] = "go-rwx"; argv[3] = "/d";
    argv[4] = NULL;
    kosaba_init(4, argv, NULL);
    if (chmod_main(4, argv) != 0) bad++;
    if (mode_of("/d/a.txt") != 0600) bad++;
    if (mode_of("/d/sub/b.txt") != 0600) bad++;
    if (mode_of("/d") != 0700) bad++;
    /* 無いファイルは失敗を返す */
    optind = 1;
    argv[0] = "chmod"; argv[1] = "+x";
    argv[2] = "/nonexistent"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    if (chmod_main(3, argv) == 0) bad++;
    printf("chmod bad=%d\n", bad);
    return 0;
}
#define main chmod_main
#include "chmod.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/chmod "$TMP/libc_chmod.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c libc/pwcache.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_chmod.bin" || fail "libc: chmod が訳せない"
run_qemu "$TMP/libc_chmod.bin" "$TMP/libc_chmod.log" grep 'chmod bad=' 3
grep -qx 'chmod bad=0' "$TMP/libc_chmod.log" || fail "libc: chmod の結果が違う"
echo "ok: libc: chmod"
cat > "$TMP/libc_libgen.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <libgen.h>
#include <stdlib.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
int basename_main(int argc, char *argv[]);
int dirname_main(int argc, char *argv[]);
int main(void) {
    char *argv[4];
    int bad;
    bad = 0;
    if (strcmp(basename("/usr/lib/libc.a"), "libc.a")) bad++;
    if (strcmp(basename("/usr/lib/"), "lib")) bad++;
    if (strcmp(basename("/"), "/")) bad++;
    if (strcmp(basename(""), ".")) bad++;
    if (strcmp(basename("file"), "file")) bad++;
    if (strcmp(dirname("/usr/lib/libc.a"), "/usr/lib")) bad++;
    if (strcmp(dirname("/usr/"), "/")) bad++;
    if (strcmp(dirname("usr/lib"), "usr")) bad++;
    if (strcmp(dirname("file"), ".")) bad++;
    if (strcmp(dirname("/"), "/")) bad++;
    if (strcmp(dirname(""), ".")) bad++;
    printf("libgen bad=%d\n", bad);
    argv[0] = "basename"; argv[1] = "/a/b.txt";
    argv[2] = ".txt"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    basename_main(3, argv);
    optind = 1;
    argv[0] = "dirname"; argv[1] = "/a/b.txt";
    argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    dirname_main(2, argv);
    return 0;
}
#define main basename_main
#include "basename.c"
#undef main
#define main dirname_main
#define usage dirname_usage
#include "dirname.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/basename -I userland/ports/dirname "$TMP/libc_libgen.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/libgen.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_libgen.bin" || fail "libc: basename/dirname が訳せない"
run_qemu "$TMP/libc_libgen.bin" "$TMP/libc_libgen.log" grep '[exit 0]' 3
grep -qx 'libgen bad=0' "$TMP/libc_libgen.log" || fail "libc: basename/dirname の結果が違う"
grep -qx 'b' "$TMP/libc_libgen.log" || fail "libc: basename コマンドの出力が違う"
grep -qx '/a' "$TMP/libc_libgen.log" || fail "libc: dirname コマンドの出力が違う"
echo "ok: libc: basename / dirname"
cat > "$TMP/libc_pwd.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
extern void (*memfs_on_exit)(int);
int pwd_main(int argc, char *argv[]);
static void after_pwd(int status) {
    printf("pwd status=%d\n", status);
}
int main(void) {
    char *argv[3];
    char *cwd;
    int bad;
    bad = 0;
    memfs_init();
    if (chdir("/d") != 0) bad++;
    cwd = getcwd(NULL, 0);
    if (cwd == NULL || strcmp(cwd, "/d") != 0) bad++;
    free(cwd);
    printf("pwd bad=%d\n", bad);
    argv[0] = "pwd"; argv[1] = "-P"; argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    memfs_on_exit = after_pwd;
    pwd_main(2, argv);
    return 0;
}
#define main pwd_main
#include "pwd.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/pwd "$TMP/libc_pwd.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/env.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_pwd.bin" || fail "libc: pwd が訳せない"
run_qemu "$TMP/libc_pwd.bin" "$TMP/libc_pwd.log" grep 'pwd status=' 3
grep -qx 'pwd bad=0' "$TMP/libc_pwd.log" || fail "libc: getcwd(NULL, 0) の結果が違う"
grep -qx '/d' "$TMP/libc_pwd.log" || fail "libc: pwd の出力が違う"
grep -qx 'pwd status=0' "$TMP/libc_pwd.log" || fail "libc: pwd の終了ステータスが違う"
echo "ok: libc: pwd"
cat > "$TMP/libc_yes.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
int yes_main(int argc, char *argv[]);
static int yes_count;
static int yes_puts(char *s) {
    if (strcmp(s, "hello") != 0)
        printf("yes bad=1\n");
    yes_count++;
    if (yes_count >= 3) {
        printf("yes bad=0 count=%d\n", yes_count);
        _exit(0);
    }
    return 0;
}
int main(void) {
    char *argv[3];
    argv[0] = "yes"; argv[1] = "hello"; argv[2] = NULL;
    kosaba_init(2, argv, NULL);
    yes_main(2, argv);
    return 0;
}
#define main yes_main
#define puts yes_puts
#include "yes.c"
#undef puts
EOF
"$IWAC" --bare -I libc -I userland/ports/yes "$TMP/libc_yes.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_yes.bin" || fail "libc: yes が訳せない"
run_qemu "$TMP/libc_yes.bin" "$TMP/libc_yes.log" grep 'yes bad=' 3
grep -qx 'yes bad=0 count=3' "$TMP/libc_yes.log" || fail "libc: yes の結果が違う"
echo "ok: libc: yes"
cat > "$TMP/libc_mvdir.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void kosaba_init(int argc, char **argv, char **envp);
void memfs_init(void);
extern void (*memfs_on_exit)(int);
int mv_main(int argc, char *argv[]);
static int check_file(char *path, char *want) {
    FILE *fp;
    char buf[64];
    fp = fopen(path, "r");
    if (fp == NULL)
        return 1;
    if (fgets(buf, sizeof buf, fp) == NULL)
        return 1;
    fclose(fp);
    return strcmp(buf, want) != 0;
}
static void after_dir(int status) {
    struct stat sb;
    int bad;
    bad = 0;
    if (status != 0) bad++;
    if (stat("/d", &sb) == 0) bad++;
    if (check_file("/f/a.txt", "aaa\n")) bad++;
    if (check_file("/f/sub/b.txt", "bbb\n")) bad++;
    printf("mv bad=%d\n", bad);
}
int main(void) {
    char *argv[4];
    memfs_init();
    argv[0] = "mv"; argv[1] = "/d";
    argv[2] = "/f"; argv[3] = NULL;
    kosaba_init(3, argv, NULL);
    memfs_on_exit = after_dir;
    mv_main(3, argv);
    return 0;
}
#define main mv_main
#include "mv.c"
#include "cp.c"
#include "rm.c"
EOF
"$IWAC" --bare -I libc -I userland/ports/mv "$TMP/libc_mvdir.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/stat.c libc/malloc.c libc/file.c libc/dirent.c libc/fts.c libc/util.c "$TMP/libc_fileops_fs.c" > "$TMP/libc_mvdir.bin" || fail "libc: mv (dir) が訳せない"
run_qemu "$TMP/libc_mvdir.bin" "$TMP/libc_mvdir.log" grep 'mv bad=' 3
grep -qx 'mv bad=0' "$TMP/libc_mvdir.log" || fail "libc: mv (dir) の結果が違う"
echo "ok: libc: mv (ディレクトリ)"

# 関数マクロの検証 (設計は doc/function-macros.md)
cat > "$TMP/libc_macro.c" <<'EOF'
#include <stdio.h>
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define TWICE(x) ((x) + (x))
#define ARG(units, forward) { \
    off = (units); \
    style = (forward); \
}
#define A B
#define B 42
int main(void) {
    int off;
    int style;
    ARG(512, 3);
    printf("%d %d %d %d %d\n", MAX(3, 7), TWICE(MAX(2, 5)), off, style, A);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_macro.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/libc_memio.c" > "$TMP/libc_macro.bin" || fail "libc: 関数マクロが訳せない"
run_qemu "$TMP/libc_macro.bin" "$TMP/libc_macro.log" grep '[exit 0]' 3
grep -qx '7 10 512 3 42' "$TMP/libc_macro.log" || fail "libc: 関数マクロの結果が違う"
echo "ok: libc: 関数マクロ"


# malloc 一族 (段4)。土台は匿名 mmap で、検証側は
# memio の静的アリーナが相手をする
cat > "$TMP/libc_malloc.c" <<'EOF'
/* libc malloc 一族の検証 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

static int fails;

static void check(int cond, char *name) {
    if (!cond) {
        printf("FAIL: %s\n", name);
        fails = fails + 1;
    }
}

static void fill(char *p, long n, int v) {
    long i;
    for (i = 0; i < n; i++)
        p[i] = v;
}

static int filled(char *p, long n, int v) {
    long i;
    for (i = 0; i < n; i++) {
        if (p[i] != v)
            return 0;
    }
    return 1;
}

static void test_basic(void) {
    char *a;
    char *b;
    char *c;

    a = malloc(100);
    check(a != NULL, "malloc 100");
    check(((long)a & 15) == 0, "alignment 16");
    fill(a, 100, 65);
    b = malloc(200);
    check(b != NULL && b != a, "malloc 200");
    fill(b, 200, 66);
    check(filled(a, 100, 65), "a intact");
    free(a);
    c = malloc(50);
    check(c != NULL, "malloc after free");
    check(filled(b, 200, 66), "b intact");
    free(b);
    free(c);
    free(NULL);

}

static void test_calloc(void) {
    char *a;
    a = calloc(10, 8);
    check(a != NULL, "calloc");
    check(filled(a, 80, 0), "calloc zero");
    free(a);
    check(calloc(1073741824, 1073741824) == NULL, "calloc overflow");

}

static void test_realloc(void) {
    char *a;
    a = malloc(16);
    strcpy(a, "hello");
    a = realloc(a, 1000);
    check(a != NULL, "realloc grow");
    check(strcmp(a, "hello") == 0, "realloc keeps data");
    a = realloc(a, 8);
    check(a != NULL, "realloc shrink");
    check(strcmp(a, "hello") == 0, "realloc shrink keeps data");
    free(a);
    check(realloc(NULL, 32) != NULL, "realloc NULL");

}

static void test_large(void) {
    char *a;
    /* 大きい確保 (mmap 直取り) */
    a = malloc(200000);
    check(a != NULL, "malloc large");
    fill(a, 200000, 67);
    check(filled(a, 200000, 67), "large intact");
    a = realloc(a, 300000);
    check(a != NULL, "realloc large grow");
    check(filled(a, 200000, 67), "large realloc keeps data");
    free(a);

}

static void test_fragment(void) {
    char *a;
    char *ptrs[64];
    int i;
    /* 断片化と合体: 交互に解放して大きい塊を取る */
    for (i = 0; i < 64; i++) {
        ptrs[i] = malloc(1024);
        check(ptrs[i] != NULL, "many malloc");
        fill(ptrs[i], 1024, 68 + (i & 7));
    }
    for (i = 0; i < 64; i = i + 2)
        free(ptrs[i]);
    for (i = 1; i < 64; i = i + 2) {
        check(filled(ptrs[i], 1024, 68 + (i & 7)), "survivors intact");
        free(ptrs[i]);
    }
    a = malloc(60000);
    check(a != NULL, "malloc after coalesce");
    free(a);

}

static void test_chunks(void) {
    char *a;
    char *b;
    char *c;
    /* チャンクをまたぐ確保 */
    a = malloc(100000);
    b = malloc(100000);
    c = malloc(100000);
    check(a != NULL && b != NULL && c != NULL, "chunk spanning");
    fill(a, 100000, 69);
    fill(b, 100000, 70);
    fill(c, 100000, 71);
    check(filled(a, 100000, 69), "chunk a intact");
    check(filled(b, 100000, 70), "chunk b intact");
    check(filled(c, 100000, 71), "chunk c intact");
    free(a);
    free(b);
    free(c);

}

int main(void) {
    fails = 0;
    test_basic();
    test_calloc();
    test_realloc();
    test_large();
    test_fragment();
    test_chunks();
    if (fails == 0)
        printf("ALL OK\n");
    else
        printf("%d FAILS\n", fails);
    exit(fails);
    return fails;
}
EOF
"$IWAC" --bare -I libc "$TMP/libc_malloc.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/malloc.c "$TMP/libc_memio.c" > "$TMP/libc_malloc.bin" || fail "libc: malloc の検証が訳せない"
run_qemu "$TMP/libc_malloc.bin" "$TMP/libc_malloc.log" grep '[exit 0]' 5
grep -qx 'ALL OK' "$TMP/libc_malloc.log" || fail "libc: malloc 一族の結果が違う ($(grep -a FAIL "$TMP/libc_malloc.log" | head -1))"
grep -qx '\[exit 0\]' "$TMP/libc_malloc.log" || fail "libc: malloc 検証の終了ステータスが違う"
echo "ok: libc: malloc 一族"

# malloc 入りの KosabaOS 向け ELF が組める
# (kosaba_io.c の mmap 受け口まで含む)
"$IWAC" -I libc "$TMP/libc_malloc.c" libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/malloc.c libc/kosaba_io.c > "$TMP/libc_malloc.elf" || fail "libc: malloc 入りの KosabaOS 向け ELF が出ない"
[ "$(head -c 4 "$TMP/libc_malloc.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "libc: malloc 入りの出力が ELF ではない"
echo "ok: libc: malloc 入りの KosabaOS 向け ELF"

# --- 圧縮・伸長 段0・段1: DEFLATE / gzip の核 ---
# 主成果物は核 (libc/deflate.c)。核単体テストを
# QEMU で回し、ホスト gzip との相互運用は
# test/deflate-host.py で見る。gzip / gunzip / zcat は
# 核の副産物として薄く、ELF が組めることだけ
# ここで確かめる (実挙動は KosabaOS 側)。
echo "== deflate: 伸長・圧縮の核 =="
cat > "$TMP/deflate_memio.c" <<'EOF'
/* 核テスト用の受け口: write(1/2) は UART へ。
 * 終了は [exit N] を出して止まる形にし、
 * QEMU 側の判定に使う。 */
static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}
long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
    }
    return count;
}
long read(int fd, void *buf, unsigned long count) { return 0; }
int open(char *path, int flags, ...) { return -1; }
int close(int fd) { return 0; }
long lseek(int fd, long offset, int whence) { return -1; }
void _exit(int status) {
    char *msg;
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc('0' + status);
    uart_putc(']');
    uart_putc(10);
    while (1) {
    }
}
EOF
"$IWAC" --bare --caps big -I libc test/deflate-test.c libc/deflate.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/deflate_memio.c" > "$TMP/deflate_test.bin" || fail "deflate: 核テストが訳せない"
run_qemu "$TMP/deflate_test.bin" "$TMP/deflate_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/deflate_test.log" || fail "deflate: 核テストが失敗 ($(grep -a FAIL "$TMP/deflate_test.log" | head -1))"
echo "ok: deflate: 核単体テスト ($(grep -a 'ALL OK' "$TMP/deflate_test.log" | head -1))"
python3 test/deflate-host.py > "$TMP/deflate_host.log" 2>&1 || fail "deflate: ホスト gzip 相互運用が失敗 ($(cat "$TMP/deflate_host.log"))"
echo "ok: deflate: ホスト gzip 相互運用 ($(tail -1 "$TMP/deflate_host.log"))"
"$IWAC" --caps big -I libc userland/own/gunzip/gunzip.c libc/deflate.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/file.c libc/kosaba_io.c > "$TMP/gunzip.elf" || fail "deflate: gunzip が訳せない"
[ "$(head -c 4 "$TMP/gunzip.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "deflate: gunzip の出力が ELF ではない"
echo "ok: deflate: gzip / gunzip / zcat の KosabaOS 向け ELF"


# --- diff 段0: 差分の核と薄いコマンド ---
# 主成果物は核 (libc/diffseq.c)。核単体テストを
# QEMU で回し、ホスト diff との相互運用は
# test/diff-host.py で見る。diff コマンドは
# 核の副産物として薄く、ELF が組めることだけ
# ここで確かめる (実挙動は KosabaOS 側)。
echo "== diff: 差分の核 =="
cat > "$TMP/diff_memio.c" <<'DIFFEOF'
static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}
long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
    }
    return count;
}
long read(int fd, void *buf, unsigned long count) { return 0; }
int open(char *path, int flags, ...) { return -1; }
int close(int fd) { return 0; }
long lseek(int fd, long offset, int whence) { return -1; }
void _exit(int status) {
    char *msg;
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc('0' + status);
    uart_putc(']');
    uart_putc(10);
    while (1) {
    }
}
DIFFEOF
"$IWAC" --bare --caps big -I libc test/diffseq-test.c libc/diffseq.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/diff_memio.c" > "$TMP/diffseq_test.bin" || fail "diff: 核テストが訳せない"
run_qemu "$TMP/diffseq_test.bin" "$TMP/diffseq_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/diffseq_test.log" || fail "diff: 核テストが失敗 ($(grep -a FAIL "$TMP/diffseq_test.log" | head -1))"
echo "ok: diff: 核単体テスト ($(grep -a 'ALL OK' "$TMP/diffseq_test.log" | head -1))"
python3 test/diff-host.py > "$TMP/diff_host.log" 2>&1 || fail "diff: ホスト diff 相互運用が失敗 ($(cat "$TMP/diff_host.log"))"
echo "ok: diff: ホスト diff 相互運用 ($(tail -1 "$TMP/diff_host.log"))"
"$IWAC" --caps big -I libc userland/own/diff/diff.c libc/diffseq.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/file.c libc/kosaba_io.c > "$TMP/diff.elf" || fail "diff: diff が訳せない"
[ "$(head -c 4 "$TMP/diff.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "diff: diff の出力が ELF ではない"
echo "ok: diff: diff の KosabaOS 向け ELF"

# --- patch 段0: 解析と適用の核と薄いコマンド ---
# 主成果物は核 (libc/patchcore.c)。核単体テストを
# QEMU で回し、ホスト diff / git diff との
# 相互運用は test/patch-host.py で見る。patch
# コマンドは核の副産物として薄く、ELF が組める
# ことだけここで確かめる (実挙動は KosabaOS 側)。
echo "== patch: 解析と適用の核 =="
"$IWAC" --bare --caps big -I libc test/patchcore-test.c libc/patchcore.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/diff_memio.c" > "$TMP/patchcore_test.bin" || fail "patch: 核テストが訳せない"
run_qemu "$TMP/patchcore_test.bin" "$TMP/patchcore_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/patchcore_test.log" || fail "patch: 核テストが失敗 ($(grep -a FAIL "$TMP/patchcore_test.log" | head -1))"
echo "ok: patch: 核単体テスト ($(grep -a 'ALL OK' "$TMP/patchcore_test.log" | head -1))"
python3 test/patch-host.py > "$TMP/patch_host.log" 2>&1 || fail "patch: 相互運用が失敗 ($(cat "$TMP/patch_host.log"))"
echo "ok: patch: 相互運用 ($(tail -1 "$TMP/patch_host.log"))"
"$IWAC" --caps big -I libc userland/own/patch/patch.c libc/patchcore.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/file.c libc/kosaba_io.c > "$TMP/patch.elf" || fail "patch: patch が訳せない"
[ "$(head -c 4 "$TMP/patch.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "patch: patch の出力が ELF ではない"
echo "ok: patch: patch の KosabaOS 向け ELF"

# --- tar 段0: 読み書きの核と薄いコマンド ---
# 主成果物は核 (libc/tarcore.c)。核単体テストを
# QEMU で回し、ホスト tar との相互運用は
# test/tar-host.py で見る。tar コマンドは核の
# 副産物として薄く、ELF が組めることだけ
# ここで確かめる (実挙動は KosabaOS 側)。
# リンクする libc は構造体メンバの合計上限に
# 当たらないよう必要なものだけに絞る
# (err / getopt / locale / stat 等を足すと
# 上限を超える。userland/own/tar/README.md)。
echo "== tar: 読み書きの核 =="
"$IWAC" --bare --caps big -I libc test/tarcore-test.c libc/tarcore.c libc/deflate.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/diff_memio.c" > "$TMP/tarcore_test.bin" || fail "tar: 核テストが訳せない"
run_qemu "$TMP/tarcore_test.bin" "$TMP/tarcore_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/tarcore_test.log" || fail "tar: 核テストが失敗 ($(grep -a FAIL "$TMP/tarcore_test.log" | head -1))"
echo "ok: tar: 核単体テスト ($(grep -a 'ALL OK' "$TMP/tarcore_test.log" | head -1))"
python3 test/tar-host.py > "$TMP/tar_host.log" 2>&1 || fail "tar: 相互運用が失敗 ($(cat "$TMP/tar_host.log"))"
echo "ok: tar: 相互運用 ($(tail -1 "$TMP/tar_host.log"))"
"$IWAC" --caps big -I libc userland/own/tar/tar.c libc/tarcore.c libc/deflate.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/malloc.c libc/file.c libc/kosaba_io.c libc/dirent.c > "$TMP/tar.elf" || fail "tar: tar が訳せない"
[ "$(head -c 4 "$TMP/tar.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "tar: tar の出力が ELF ではない"
echo "ok: tar: tar の KosabaOS 向け ELF"

# --- bignum 段0: 多倍長計算の核と dc ---
# 主成果物は核 (libc/bignum.c + libc/decnum.c)。
# 核単体テストを QEMU で回し、相互運用は
# test/bignum-host.py で見る (ホストに dc が
# 無いため Python 多倍長を相手にする)。dc
# コマンドは核の副産物として薄く、ELF が
# 組めることだけここで確かめる (実挙動は
# KosabaOS 側)。リンクする libc は必要な
# ものだけに絞る (userland/own/dc/README.md)。
echo "== bignum: 多倍長計算の核 =="
"$IWAC" --bare --caps big -I libc test/bignum-test.c libc/bignum.c libc/decnum.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/diff_memio.c" > "$TMP/bignum_test.bin" || fail "bignum: 核テストが訳せない"
run_qemu "$TMP/bignum_test.bin" "$TMP/bignum_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/bignum_test.log" || fail "bignum: 核テストが失敗 ($(grep -a FAIL "$TMP/bignum_test.log" | head -1))"
echo "ok: bignum: 核単体テスト ($(grep -a 'ALL OK' "$TMP/bignum_test.log" | head -1))"
python3 test/bignum-host.py > "$TMP/bignum_host.log" 2>&1 || fail "bignum: 相互運用が失敗 ($(cat "$TMP/bignum_host.log"))"
echo "ok: bignum: 相互運用 ($(tail -1 "$TMP/bignum_host.log"))"
"$IWAC" --caps big -I libc userland/own/dc/dc.c libc/bignum.c libc/decnum.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/malloc.c libc/file.c libc/kosaba_io.c > "$TMP/dc.elf" || fail "bignum: dc が訳せない"
[ "$(head -c 4 "$TMP/dc.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "bignum: dc の出力が ELF ではない"
echo "ok: bignum: dc の KosabaOS 向け ELF"

# --- bc 段1: decnum 核の利用者としての bc ---
# 相互運用は test/bc-host.py で見る (ホストに
# bc が無ければ Python 多倍長と Decimal の
# 級数モデルを相手にする)。bc コマンドは核の
# 副産物として薄く、ELF が組めることまで
# ここで確かめる (実挙動は KosabaOS 側)。
# リンクする libc は dc と同じ並び
# (userland/own/bc/README.md)。
echo "== bc: 多倍長電卓の言語 =="
python3 test/bc-host.py > "$TMP/bc_host.log" 2>&1 || fail "bc: 相互運用が失敗 ($(cat "$TMP/bc_host.log"))"
echo "ok: bc: 相互運用 ($(tail -1 "$TMP/bc_host.log"))"
"$IWAC" --caps big -I libc userland/own/bc/bc.c libc/bignum.c libc/decnum.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/malloc.c libc/file.c libc/kosaba_io.c > "$TMP/bc.elf" || fail "bc: bc が訳せない"
[ "$(head -c 4 "$TMP/bc.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "bc: bc の出力が ELF ではない"
echo "ok: bc: bc の KosabaOS 向け ELF"


# --- locale: C と C.UTF-8 の2ロケール ---
# 設計は doc/locale-design.md。単体テストを
# QEMU で回し、wc の KosabaOS 向け ELF が
# 組めることまで確かめる (wc -m の実挙動は
# KosabaOS 側のシナリオで見る)。
echo "== locale: ロケールとワイド文字 =="
cat > "$TMP/locale_memio.c" <<'LOCEOF'
static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}
long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
    }
    return count;
}
long read(int fd, void *buf, unsigned long count) { return 0; }
int open(char *path, int flags, ...) { return -1; }
int close(int fd) { return 0; }
long lseek(int fd, long offset, int whence) { return -1; }
void _exit(int status) {
    char *msg;
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc('0' + status);
    uart_putc(']');
    uart_putc(10);
    while (1) {
    }
}
LOCEOF
"$IWAC" --bare --caps big -I libc test/locale-test.c libc/locale.c libc/wchar.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c "$TMP/locale_memio.c" > "$TMP/locale_test.bin" || fail "locale: 単体テストが訳せない"
run_qemu "$TMP/locale_test.bin" "$TMP/locale_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/locale_test.log" || fail "locale: 単体テストが失敗 ($(grep -a FAIL "$TMP/locale_test.log" | head -1))"
echo "ok: locale: 単体テスト ($(grep -a 'ALL OK' "$TMP/locale_test.log" | head -1))"
"$IWAC" -I libc userland/ports/wc/wc.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/wchar.c libc/getline.c libc/stat.c libc/fmt_scaled.c libc/malloc.c libc/kosaba_io.c > "$TMP/locale_wc.elf" || fail "locale: wc が訳せない"
[ "$(head -c 4 "$TMP/locale_wc.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "locale: wc の出力が ELF ではない"
echo "ok: locale: wc の KosabaOS 向け ELF"


# --- env: 環境変数 (environ 一族と env コマンド) ---
# 設計は KosabaOS doc/env-design.md 段0・段1。
# 単体テストを QEMU で回し、env コマンドの
# KosabaOS 向け ELF が組めることまで確かめる
# (実挙動は KosabaOS 側のシナリオ CE で見る)。
echo "== env: 環境変数 =="
cat > "$TMP/env_memio.c" <<'ENVEOF'
#include <errno.h>
#include <sys/mman.h>
static void uart_putc(int c) {
    while ((*0x10000005 & 32) == 0) {
    }
    *0x10000000 = c;
}
long write(int fd, void *buf, unsigned long count) {
    char *src;
    long i;
    src = buf;
    if (fd == 1 || fd == 2) {
        for (i = 0; i < count; i++)
            uart_putc(src[i]);
    }
    return count;
}
long read(int fd, void *buf, unsigned long count) { return 0; }
int open(char *path, int flags, ...) { return -1; }
int close(int fd) { return 0; }
long lseek(int fd, long offset, int whence) { return -1; }
void _exit(int status) {
    char *msg;
    int i;
    msg = "[exit ";
    for (i = 0; msg[i] != 0; i++)
        uart_putc(msg[i]);
    uart_putc('0' + status);
    uart_putc(']');
    uart_putc(10);
    while (1) {
    }
}
static long mmap_arena[65536];  /* 512KB */
static long mmap_used;
void *mmap(void *addr, unsigned long length, int prot,
           int flags, int fd, long offset) {
    long len;
    long base;
    long aligned;
    if (addr != NULL || fd != -1 ||
        !(flags & MAP_ANONYMOUS) || (flags & MAP_SHARED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    len = (length + 4095) & (-4096);
    base = (long)mmap_arena;
    aligned = (base + mmap_used + 4095) & (-4096);
    if (aligned + len > base + 524288) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    mmap_used = (aligned - base) + len;
    return (void *)aligned;
}
int munmap(void *addr, unsigned long length) {
    return 0;
}
ENVEOF
"$IWAC" --bare -I libc test/env-test.c libc/env.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/locale.c libc/malloc.c "$TMP/env_memio.c" > "$TMP/env_test.bin" || fail "env: 単体テストが訳せない"
run_qemu "$TMP/env_test.bin" "$TMP/env_test.log" grep 'ALL OK' 10
grep -q 'ALL OK' "$TMP/env_test.log" || fail "env: 単体テストが失敗 ($(grep -a FAIL "$TMP/env_test.log" | head -1))"
echo "ok: env: 単体テスト ($(grep -a 'ALL OK' "$TMP/env_test.log" | head -1))"
"$IWAC" -I libc userland/own/env/env.c libc/env.c libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c libc/getopt.c libc/locale.c libc/stat.c libc/malloc.c libc/kosaba_io.c > "$TMP/env.elf" || fail "env: env コマンドが訳せない"
[ "$(head -c 4 "$TMP/env.elf" | od -An -tx1 | tr -d ' \n')" = "7f454c46" ] || fail "env: env コマンドの出力が ELF ではない"
echo "ok: env: env / printenv の KosabaOS 向け ELF"

# --- プリプロセッサ段0: 式の #if / #elif / #undef / 名前63文字 ---
# 設計は doc/preproc-design.md。基準は C17 6.10.1 (条件付き
# 取り込み) と 6.10.3.5 (#undef)。以下は仕様の節から導いた
# ケースで、旧ビルド (単純形の #if のみ) では落ちる
# BDB 1.85 の冒頭行の形 (30ファイルがここで止まっていた)
"$IWAC" --bare '#if defined(LIBC_SCCS) && !defined(lint)
putc(65);
#else
putc(66);
#endif' > "$TMP/pp0a.bin"
check_run "$TMP/pp0a.bin" B "pp段0: BDB冒頭行 (未定義側は else)"
"$IWAC" --bare '#define LIBC_SCCS 1
#if defined(LIBC_SCCS) && !defined(lint)
putc(65);
#else
putc(66);
#endif' > "$TMP/pp0b.bin"
check_run "$TMP/pp0b.bin" A "pp段0: BDB冒頭行 (定義側は if)"
# 式の各形: 演算と優先順位、defined、マクロ展開 (関数マクロ
# 含む)、残った識別子は0、文字定数と各進数、unsigned 比較、
# 三項と評価されない側の0除算
"$IWAC" --bare '#define X 3
#define V(x) ((x) + 1)
#if X * 2 + 1 == 7 && (1 << 4) == 16
putc(65);
#else
putc(88);
#endif
#if V(2) == 3 && defined X && !defined(Y)
putc(66);
#else
putc(88);
#endif
#if UNDEF_NAME >= 4
putc(88);
#else
putc(67);
#endif
#if 010 == 8 && 0x10 == 16 && 0b101 == 5
putc(68);
#else
putc(88);
#endif
#if -1 < 1U
putc(88);
#else
putc(69);
#endif
#if (1 ? 0 : 1 / 0) == 0 && !(0 && 1 / 0)
putc(70);
#else
putc(88);
#endif' > "$TMP/pp0c.bin"
check_tail "$TMP/pp0c.bin" ABCDEF "pp段0: 式の #if の各形"
# #elif の枝選びと、評価しない枝の式を読まないこと
"$IWAC" --bare '#if 0
putc(88);
#elif 2 > 1
putc(65);
#else
putc(88);
#endif
#if 1
putc(66);
#elif 1 / 0 +
putc(88);
#else
putc(88);
#endif
#if 0
#if 1 / 0 +
putc(88);
#endif
#else
putc(67);
#endif' > "$TMP/pp0d.bin"
check_tail "$TMP/pp0d.bin" ABC "pp段0: #elif と評価しない枝"
# #undef: 再定義、未定義の #undef、定義済みマクロの取り消し
"$IWAC" --bare '#define A 65
#undef A
#define A 66
putc(A);
#undef NOPE
#undef __IWAC__
#ifdef __IWAC__
putc(88);
#else
putc(67);
#endif' > "$TMP/pp0e.bin"
check_tail "$TMP/pp0e.bin" BC "pp段0: #undef 後の再定義"
# define / undef の繰り返しで枠が尽きない (上限256を超える回数)
{ i=0; while [ $i -lt 300 ]; do echo "#define R $i"; echo "#undef R"; i=$((i + 1)); done;
  echo "#define R 65"; echo "putc(R);"; } > "$TMP/pp0f.c"
"$IWAC" --bare "$TMP/pp0f.c" > "$TMP/pp0f.bin"
check_run "$TMP/pp0f.bin" A "pp段0: define/undef 300回 (枠の再利用)"
# マクロ名63文字 (C17 5.2.4.1)。64文字はエラー
LONG63=""; i=0; while [ $i -lt 63 ]; do LONG63="${LONG63}A"; i=$((i + 1)); done
printf '#define %s 65\n#if defined(%s)\nputc(%s);\n#else\nputc(88);\n#endif\n' \
    "$LONG63" "$LONG63" "$LONG63" > "$TMP/pp0g.c"
"$IWAC" --bare "$TMP/pp0g.c" > "$TMP/pp0g.bin"
check_run "$TMP/pp0g.bin" A "pp段0: マクロ名63文字"
check_error "#define ${LONG63}A 65
putc(65);" "pp段0: マクロ名64文字"
# 同じ定義の再定義は字句の並びで見る (空白の違いは同じ)
"$IWAC" --bare '#define F(x)  x + 1
#define F(x) x+1
putc(F(64));' > "$TMP/pp0h.bin"
check_run "$TMP/pp0h.bin" A "pp段0: 同じ定義の再定義 (空白違い)"
check_error '#define F(x) x + 1
#define F(y) x + 1
putc(65);' "pp段0: 引数が違う再定義"
check_error '#if 1 / 0
putc(65);
#endif' "pp段0: 評価される側の0除算"
check_error '#elif 1
putc(65);' "pp段0: 対応の無い #elif"
check_error '#if 0
putc(88);
#else
putc(65);
#elif 1
putc(66);
#endif' "pp段0: #else の後ろの #elif"
check_error '#if sizeof(int)
putc(65);
#endif' "pp段0: #if の sizeof"

# --- プリプロセッサ段1: 文字列化 # と連結 ## ---
# 設計は doc/preproc-design.md。基準は C17 6.10.3.2
# (文字列化) と 6.10.3.3 (連結)、相手は raw 実引数
# (6.10.3.1)。以下は仕様の節から導いたケースで、
# 旧ビルド (# と ## をそのまま出す) では落ちる
# 文字列化: 空白の畳み、raw が使われること (S(N) は
# "N" で、展開してから文字列化する XSTR(N) は "65")
"$IWAC" --bare '#define S(x) #x
#define XSTR(x) S(x)
#define N 65
char *a = S(  hello   world );
char *b = S(N);
char *c = XSTR(N);
putc(a[0]); putc(a[5]); putc(a[6]);
putc(b[0]); putc(c[0]); putc(c[1]);' > "$TMP/pp1a.bin"
check_tail "$TMP/pp1a.bin" 'h wN65' "pp段1: 文字列化の空白畳みと raw"
# 文字列化: " と \ のエスケープ、リテラル中の空白は
# 残る、コメントは空白1つ、空引数は ""
"$IWAC" --bare '#define S(x) #x
char *s = S("a  b" /*c*/ 65);
char *t = S(a /*c*/   b);
char *u = S();
putc(s[0] == 34 ? 65 : 88);
putc(s[1]);
putc(s[4]);
putc(s[5] == 34 ? 66 : 88);
putc(t[0]); putc(t[1]); putc(t[2]);
putc(u[0] == 0 ? 67 : 88);' > "$TMP/pp1b.bin"
check_tail "$TMP/pp1b.bin" 'AabBa bC' "pp段1: 文字列化のエスケープとコメントと空引数"
# 連結: 識別子・数値を作る、結果の再走査でマクロに
# なる、空引数との連結 (placemarker)、オブジェクト
# 形式の ##、コメントを挟んだ ##
"$IWAC" --bare '#define CAT(a,b) a##b
#define CAT2(a,b) a /*c*/ ## /*d*/ b
#define AB 66
#define OBJ a##b
#define ab 67
int CAT(he,llo) = 65;
putc(hello);
putc(CAT(A,B));
putc(OBJ);
putc(CAT(6,8));
putc(CAT(,69));
putc(CAT(70,));
putc(CAT2(7,1));' > "$TMP/pp1c.bin"
check_tail "$TMP/pp1c.bin" 'ABCDEFG' "pp段1: 連結と再走査と空引数"
# 連結の相手は raw: X は Y に展開されるが、CAT(X,Y) は
# XY になって 65。展開済みを使うと YY になって落ちる
"$IWAC" --bare '#define CAT(a,b) a##b
#define X Y
#define XY 65
putc(CAT(X,Y));' > "$TMP/pp1d.bin"
check_run "$TMP/pp1d.bin" A "pp段1: 連結は raw 実引数"
check_error '#define F(x) #y
putc(F(1));' "pp段1: # の後ろが引数名でない"
check_error '#define F(x) ##x
putc(F(1));' "pp段1: 本体先頭の ##"
check_error '#define F(x) x##
putc(F(1));' "pp段1: 本体末尾の ##"
check_error '#define F ##x
putc(65);' "pp段1: オブジェクト形式の先頭の ##"


# --- プリプロセッサ段2: 可変長マクロと __VA_OPT__ ---
# 設計は doc/preproc-design.md。基準は C17 6.10.3
# (可変長マクロ)、__VA_OPT__ は C23 6.10.3 系を
# 個別判断で先取り。空の可変長部分は gcc / C23 の
# 形で許す。以下は仕様の節から導いたケースで、
# 旧ビルド (... を引数として読めない) では落ちる
# 基本形: 固定引数 + 複数の可変長、固定引数なし、
# 可変長が空 (コンマあり・なし)、実引数の事前展開、
# 引数の総数が8を超える呼び出し
"$IWAC" --bare '#define LIST(...) __VA_ARGS__
#define N 65
int a[3] = { LIST(60, 2, 3) };
int b[1] = { LIST(66) };
int m[10] = { LIST(1, 2, 3, 4, 5, 6, 7, 8, 9, 20) };
putc(a[0] + a[1] + a[2]);
putc(b[0]);
putc(m[0] + m[9] + 46);
putc(LIST(N));' > "$TMP/pp2a.bin"
check_tail "$TMP/pp2a.bin" ABCA "pp段2: 可変長マクロの基本形"
# __VA_OPT__: 空でないときだけ中身が出る。コンマの
# 手当て (printf の包みの形) と、中身に __VA_ARGS__
# を含む形
"$IWAC" --bare '#define G(a, ...) a __VA_OPT__(,) __VA_ARGS__
#define H(a, ...) a __VA_OPT__(+ __VA_ARGS__)
int a[1] = { G(65) };
int b[3] = { G(60, 2, 4) };
putc(a[0]);
putc(b[0] + b[1] + b[2]);
putc(H(67));
putc(H(66,));
putc(H(60, 8));' > "$TMP/pp2b.bin"
check_tail "$TMP/pp2b.bin" ABCBD "pp段2: __VA_OPT__ の有無とコンマ"
# 文字列化: #__VA_ARGS__ は raw (N は展開されない)、
# 空は ""
"$IWAC" --bare '#define S(...) #__VA_ARGS__
#define N 65
char *s = S(65,  66);
char *t = S(N);
char *u = S();
putc(s[0]); putc(s[1]); putc(s[2]); putc(s[3]);
putc(t[0]);
putc(u[0] == 0 ? 65 : 88);' > "$TMP/pp2c.bin"
check_tail "$TMP/pp2c.bin" '65, NA' "pp段2: #__VA_ARGS__ の文字列化"
# 連結: __VA_ARGS__ の両側、空との連結 (placemarker)
"$IWAC" --bare '#define CAT(a, ...) a##__VA_ARGS__
#define PRE(...) __VA_ARGS__##y
#define xy 65
int x = 66;
int y = 67;
putc(CAT(x, y));
putc(CAT(6, 8));
putc(CAT(x,));
putc(PRE(x));
putc(PRE());' > "$TMP/pp2d.bin"
check_tail "$TMP/pp2d.bin" ADBAC "pp段2: __VA_ARGS__ との連結"
# GNU 拡張 , ## __VA_ARGS__: 空ならコンマも消える
"$IWAC" --bare '#define G(a, ...) a, ## __VA_ARGS__
int a[1] = { G(65) };
int b[3] = { G(60, 2, 4) };
putc(a[0]);
putc(b[0] + b[1] + b[2]);' > "$TMP/pp2e.bin"
check_tail "$TMP/pp2e.bin" AB "pp段2: , ## __VA_ARGS__ (GNU 拡張)"
# 同じ定義の再定義 (可変長) は許す
"$IWAC" --bare '#define F(a, ...) a __VA_OPT__(+ __VA_ARGS__)
#define F(a, ...) a __VA_OPT__(+ __VA_ARGS__)
putc(F(65));' > "$TMP/pp2f.bin"
check_run "$TMP/pp2f.bin" A "pp段2: 可変長の同じ定義の再定義"
check_error '#define F(x) __VA_ARGS__
putc(F(1));' "pp段2: 非可変長の __VA_ARGS__"
check_error '#define F(x) __VA_OPT__(x)
putc(F(1));' "pp段2: 非可変長の __VA_OPT__"
check_error '#define F __VA_OPT__(1)
putc(F);' "pp段2: オブジェクト形式の __VA_OPT__"
check_error '#define F(...) __VA_OPT__(__VA_OPT__(1))
putc(F(1));' "pp段2: __VA_OPT__ の入れ子"
check_error '#define F(...) __VA_OPT__ 1
putc(F(1));' "pp段2: __VA_OPT__ に括弧が無い"
check_error '#define F(..., a) a
putc(F(1));' "pp段2: ... が最後でない"
check_error '#define F(args...) args
putc(F(1));' "pp段2: 名前付き可変長 (対象外)"
check_error '#define F(a, b, ...) a
putc(F(1));' "pp段2: 固定引数が足りない"
check_error '#define F(__VA_ARGS__) 1
putc(F(1));' "pp段2: __VA_ARGS__ を引数名にする"
check_error '#define F(...) __VA_OPT__(## 1)
putc(F(1));' "pp段2: __VA_OPT__ の中身の先頭の ##"
check_error '#define F(a, ...) a
#define F(a) a
putc(F(1));' "pp段2: 可変長かどうかが違う再定義"

# --- BDB 段1: __signed と sys/uio.h (readv / writev) ---
# Berkeley DB 1.85 までの最初の一個 (doc/bdb-probe.md)。
# __signed / __signed__ は GNU/BSD 拡張で signed と
# 同じ扱い。旧ビルドでは型の言葉として読めず落ちる
cat > "$TMP/bdb_signed.c" <<'EOF'
typedef __signed char int8_t;
int main(void) {
    int8_t c;
    __signed int x;
    __signed__ long y;
    __signed z;
    c = -1; x = 66; y = 67; z = 68;
    putc(c < 0 ? 65 : 88);
    putc(x); putc(y); putc(z);
    putc((__signed char)-1 < 0 ? 69 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_signed.c" > "$TMP/bdb_signed.bin" || fail "BDB段1: __signed が訳せない"
check_tail "$TMP/bdb_signed.bin" ABCDE "BDB段1: __signed の各形"
# readv / writev: 実体はシステムコール 68 / 69
# (libc/kosaba_io.c の kosaba_readv / kosaba_writev)。
# ここでは相手をメモリバッファで差し替え、
# uio.c の検証と「1 回だけ呼ぶ」形を見る。
# 長さ0のバッファ、EOF、EINVAL で呼ばないこと、
# 個数0、EINTR の写し
cat > "$TMP/bdb_uio.c" <<'EOF'
#include <sys/uio.h>
#include <errno.h>
static char data[64];
static long dlen;
static long dpos;
static int calls;
long kosaba_readv(int fd, void *iov, int iovcnt) {
    struct iovec *v; long done; int i;
    calls = calls + 1;
    if (fd == 99) { errno = EINTR; return -1; }
    v = iov; done = 0;
    for (i = 0; i < iovcnt; i++) {
        char *d; long n; long j;
        d = v[i].iov_base; n = dlen - dpos;
        if (n > (long)v[i].iov_len) n = v[i].iov_len;
        for (j = 0; j < n; j++) d[j] = data[dpos + j];
        dpos = dpos + n; done = done + n;
        if (n < (long)v[i].iov_len) break;
    }
    return done;
}
long kosaba_writev(int fd, void *iov, int iovcnt) {
    struct iovec *v; long done; int i;
    calls = calls + 1;
    if (fd == 99) { errno = EINTR; return -1; }
    v = iov; done = 0;
    for (i = 0; i < iovcnt; i++) {
        char *src; long j;
        src = v[i].iov_base;
        for (j = 0; j < (long)v[i].iov_len; j++)
            data[dlen + j] = src[j];
        dlen = dlen + v[i].iov_len;
        done = done + v[i].iov_len;
    }
    return done;
}
int main(void) {
    struct iovec v[3];
    char a[4]; char b[4];
    v[0].iov_base = "AB"; v[0].iov_len = 2;
    v[1].iov_base = "x"; v[1].iov_len = 0;
    v[2].iov_base = "CD"; v[2].iov_len = 2;
    putc(writev(3, v, 3) == 4 ? 65 : 88);
    dpos = 0;
    v[0].iov_base = a; v[0].iov_len = 3;
    v[1].iov_base = b; v[1].iov_len = 3;
    putc(readv(3, v, 2) == 4 ? 66 : 88);
    putc(a[0]); putc(a[2]); putc(b[0]);
    putc(writev(3, v, -1) == -1 && errno == EINVAL ? 67 : 88);
    putc(calls == 2 ? 69 : 88);
    putc(readv(3, v, 0) == 0 ? 68 : 88);
    putc(writev(99, v, 1) == -1 && errno == EINTR ? 70 : 88);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/bdb_uio.c" libc/uio.c > "$TMP/bdb_uio.bin" || fail "BDB段1: readv/writev が訳せない"
check_tail "$TMP/bdb_uio.bin" ABACDCEDF "BDB段1: readv / writev"

# --- BDB 段2: typedef の再定義 ---
# Berkeley DB 1.85 の次の壁 (doc/bdb-probe.md)。
# libc の幅つき型 (int16 等) と db.h の古典スペル
# (short 等) の二重定義を、名目上の型が同じなら
# 受ける (C17 6.7.3)。先に登録された表現を残す。
# 旧ビルドでは int16 / short の食い違いで落ちる
cat > "$TMP/bdb_tdef.c" <<'EOF'
typedef int16 int16_t;
typedef short int16_t;
typedef uint16 u_int16_t;
typedef unsigned short u_int16_t;
typedef int32 int32_t;
typedef int int32_t;
typedef char int8_t;
typedef __signed char int8_t;
typedef long off_t;
typedef int64 off_t;
typedef int *intptr;
typedef int32 *intptr;
struct S { int a; };
typedef struct S S;
typedef struct S S;
enum E { EA, EB };
typedef enum E E;
typedef enum E E;
typedef int (*op)(int);
typedef int (*op)(int);
int inc(int x) { return x + 1; }
int main(void) {
    int16_t h;
    u_int16_t u;
    S s;
    E e;
    op f;
    h = 32767; h = h + 1;
    putc(h == -32767 - 1 ? 65 : 88);
    u = 65535; u = u + 1;
    putc(u == 0 ? 66 : 88);
    s.a = 67; putc(s.a);
    e = EB; putc(67 + e);
    f = inc; putc(f(68));
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_tdef.c" > "$TMP/bdb_tdef.bin" || fail "BDB段2: typedef 再定義が訳せない"
check_tail "$TMP/bdb_tdef.bin" ABCDE "BDB段2: 同じ型への typedef 再定義"
# 違う型への付け直しはエラー (名目幅・符号・種別・
# ポインタ段数・構造体タグ・修飾子の食い違い)
check_error 'typedef int x; typedef long x; int main(void) { return 0; }' "BDB段2: int と long の再定義"
check_error 'typedef short x; typedef int x; int main(void) { return 0; }' "BDB段2: short と int の再定義"
check_error 'typedef int x; typedef unsigned int x; int main(void) { return 0; }' "BDB段2: 符号の違う再定義"
check_error 'typedef void x; typedef long x; int main(void) { return 0; }' "BDB段2: void と long の再定義"
check_error 'typedef double x; typedef long x; int main(void) { return 0; }' "BDB段2: double と long の再定義"
check_error 'typedef int *x; typedef int x; int main(void) { return 0; }' "BDB段2: ポインタ段数の違う再定義"
check_error 'struct S { int a; }; struct T { int a; }; typedef struct S x; typedef struct T x; int main(void) { return 0; }' "BDB段2: 構造体タグの違う再定義"
check_error 'typedef struct { int a; } x; typedef struct { int a; } x; int main(void) { return 0; }' "BDB段2: 匿名 struct の再定義"
check_error 'enum E { A }; typedef enum E x; typedef int x; int main(void) { return 0; }' "BDB段2: enum と int の再定義"
check_error 'typedef const int x; typedef int x; int main(void) { return 0; }' "BDB段2: 修飾子の違う再定義"

# --- BDB 段3: 匿名 enum の typedef ---
# Berkeley DB 1.85 の次の壁 (doc/bdb-probe.md)。
# typedef enum { ... } 名前; と、タグ付きの
# typedef enum タグ { ... } 名前; を受ける。
# 中身は int と同じ扱い (大きさ 4、列挙子の値は
# 符号つき 32 ビットの範囲)。匿名 enum は定義の
# たびに別の型になる (匿名 struct と同じ)。
# 旧ビルドでは typedef の後には型が必要です、で落ちる
cat > "$TMP/bdb_aenum.c" <<'EOF'
typedef enum { DB_BTREE, DB_HASH, DB_RECNO } DBTYPE;
typedef enum Kind { K_A = 10, K_B = 67, K_C, } Kind;
typedef enum Kind Kind;
struct Holder { DBTYPE t; int n; };
DBTYPE pick(DBTYPE t) { return t; }
int main(void) {
    DBTYPE t;
    Kind k;
    struct Holder h;
    t = DB_HASH;
    putc(t == 1 ? 65 : 88);
    putc(DB_RECNO == 2 ? 66 : 88);
    k = K_B;
    putc(k);
    h.t = DB_RECNO; h.n = 68;
    putc(h.t == 2 ? h.n : 88);
    putc(pick(DB_BTREE) == 0 ? 69 : 88);
    putc(sizeof(DBTYPE) == 4 && K_C == 68 ? 70 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_aenum.c" > "$TMP/bdb_aenum.bin" || fail "BDB段3: 匿名 enum typedef が訳せない"
check_tail "$TMP/bdb_aenum.bin" ABCDEF "BDB段3: 匿名 enum の typedef"
check_error 'typedef enum { A } x; typedef enum { A } x; int main(void) { return 0; }' "BDB段3: 匿名 enum の再定義"
check_error 'typedef enum { A } x; typedef int x; int main(void) { return 0; }' "BDB段3: 匿名 enum と int の再定義"
check_error 'typedef enum { } x; int main(void) { return 0; }' "BDB段3: 列挙子の無い匿名 enum"
check_error 'typedef enum E { A } x; typedef enum F { B } x; int main(void) { return 0; }' "BDB段3: enum タグの違う再定義"

# --- BDB 段4: 関数ポインタの構造体メンバ ---
# Berkeley DB 1.85 の次の壁 (doc/bdb-probe.md)。
# DB 構造体の int (*close)(struct __db *); の形と
# BTREEINFO / HASHINFO / mpool の形を直接書ける
# ようにする。typedef 経由のメンバは v44 から
# 通っていて、宣言・代入・呼び出しの下流は共通。
# 旧ビルドでは メンバには名前が必要です、で落ちる
cat > "$TMP/bdb_fpmem.c" <<'EOF'
typedef unsigned int u_int;
typedef struct { void *data; int size; } DBT;
typedef struct __db {
    int type;
    int (*close)(struct __db *);
    int (*del)(const struct __db *, const DBT *, u_int);
    int (*get)(const struct __db *, const DBT *, DBT *, u_int);
    void *internal;
    int (*fd)(const struct __db *);
} DB;
typedef struct {
    u_int cachesize;
    int (*compare)(const DBT *, const DBT *);
    int (*ops[2])(int);
    void (*notify)(void *, int, void *);
    int lorder;
} INFO;
int my_close(struct __db *db) { return db->type + 1; }
int my_cmp(const DBT *a, const DBT *b) { return a->size - b->size; }
int inc(int v) { return v + 1; }
int dbl(int v) { return v * 2; }
int main(void) {
    DB db;
    DB *dbp;
    INFO info;
    DBT a;
    DBT b;
    db.type = 64;
    db.close = my_close;
    dbp = &db;
    putc(dbp->close(dbp));
    a.size = 70; b.size = 4;
    info.compare = my_cmp;
    putc(info.compare(&a, &b));
    info.ops[0] = inc;
    info.ops[1] = dbl;
    putc(info.ops[0](66));
    putc(info.ops[1](34));
    putc(sizeof(DB) == 48 ? 69 : 88);
    putc(db.close == my_close ? 70 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_fpmem.c" > "$TMP/bdb_fpmem.bin" || fail "BDB段4: 関数ポインタの構造体メンバが訳せない"
check_tail "$TMP/bdb_fpmem.bin" ABCDEF "BDB段4: 関数ポインタの構造体メンバ"
check_error 'struct S { int (*)(int); }; int main(void) { return 0; }' "BDB段4: 名前なし関数ポインタメンバ"
check_error 'struct S { int (*f)(int); }; int g(int a, int b) { return a; } int main(void) { struct S s; s.f = g; return 0; }' "BDB段4: 署名の違う代入"
check_error 'struct S { int (*f)(void) : 3; }; int main(void) { return 0; }' "BDB段4: 関数ポインタメンバのビットフィールド"
# 引数の型を書かない関数ポインタメンバ int (*f)(); は
# BDB段10 で受けるようになった (そちらで確認する)

# --- BDB 段5: 前方構造体 typedef (未完成型) ---
# Berkeley DB 1.85 の BUFHEAD と SQLite の最大の壁
# (doc/bdb-probe.md、doc/sqlite-probe.md)。
# typedef struct タグ 名前; で未完成のまま登録し、
# 後から struct タグ { ... }; で完成させる。完成前は
# ポインタ・引数・戻り値の型として使え、実体
# (変数・sizeof・メンバアクセス) は完成後。
# 旧ビルドでは typedef の後には型が必要です、で落ちる
cat > "$TMP/bdb_fwd.c" <<'EOF'
#include <limits.h>
#if UINT_MAX > 65535
typedef struct sqlite3 sqlite3;
int sqlite3_close(sqlite3 *db);
struct sqlite3 { int a; sqlite3 *next; };
typedef struct sqlite3 sqlite3;
typedef struct _bufhead BUFHEAD;
struct _bufhead { BUFHEAD *next; int flags; };
struct A { struct B *b; int x; };
struct B { struct A *a; int y; };
struct Foo;
struct Foo *foo_of(struct Foo *p);
struct Foo { int v; };
struct Foo *foo_of(struct Foo *p) { return p; }
typedef union U U;
union U { int i; char c; };
typedef struct Opaque Opaque;
typedef struct { struct Inner *p; int n; } Holder;
struct Inner { int v; };
struct V;
struct V make_v(void);
struct V { int x; };
struct V make_v(void) { struct V v; v.x = 72; return v; }
int main(void) {
    sqlite3 s;
    sqlite3 *sp;
    BUFHEAD bh;
    struct A a;
    struct B b;
    struct Foo f;
    U u;
    Opaque *op;
    Holder h;
    struct Inner in;
    struct V v;
    s.a = 65; s.next = 0; sp = &s;
    putc(sp->a);
    bh.flags = 66; bh.next = &bh;
    putc(bh.next->flags);
    a.b = &b; b.a = &a; b.y = 67;
    putc(a.b->y);
    f.v = 68;
    putc(foo_of(&f)->v);
    u.i = 69;
    putc(u.i);
    op = 0;
    putc(op == 0 ? 70 : 88);
    in.v = 71; h.p = &in; h.n = 1;
    putc(h.p->v);
    v = make_v();
    putc(v.x);
    putc(sizeof(sqlite3) == 16 && sizeof(BUFHEAD) == 16 ? 73 : 88);
    return 0;
}
#endif
EOF
"$IWAC" --bare -I libc "$TMP/bdb_fwd.c" > "$TMP/bdb_fwd.bin" || fail "BDB段5: 前方構造体 typedef が訳せない"
check_tail "$TMP/bdb_fwd.bin" ABCDEFGHI "BDB段5: 前方構造体 typedef (未完成型)"
# 未完成のままの実体化はエラー
check_error 'typedef struct S S; int main(void) { S s; return 0; }' "BDB段5: 未完成の変数"
check_error 'struct S; struct S a[3]; int main(void) { return 0; }' "BDB段5: 未完成の配列"
check_error 'struct S; int main(void) { return sizeof(struct S); }' "BDB段5: 未完成の sizeof (型)"
check_error 'typedef struct S S; int main(void) { S *p; return sizeof(*p); }' "BDB段5: 未完成の sizeof (式)"
check_error 'typedef struct S S; int main(void) { S *p; return p->x; }' "BDB段5: 未完成のメンバアクセス"
check_error 'struct S; struct T { struct S s; }; int main(void) { return 0; }' "BDB段5: 未完成の値メンバ"
check_error 'struct S; union S { int a; }; int main(void) { return 0; }' "BDB段5: struct と union の食い違い"
check_error 'typedef struct S x; typedef struct T x; int main(void) { return 0; }' "BDB段5: タグの違う typedef 再定義"
check_error 'struct S; int f(struct S s) { return 0; } int main(void) { return 0; }' "BDB段5: 未完成を値で受ける定義"
check_error 'struct S; struct S f(void) { struct S s; return s; } int main(void) { return 0; }' "BDB段5: 未完成を値で返す定義"

# --- BDB 段6: 匿名構造体メンバ ---
# Berkeley DB 1.85 の queue マクロ
# CIRCLEQ_ENTRY(_bkt) hq; が展開する
# struct { struct _bkt *cqe_next; ... } hq; の形
# (22ファイルの壁。doc/bdb-probe.md)。宣言自体は
# 前から読めていたが、内側のメンバがメンバ表の中で
# 外側の間に割り込み、連続配置の前提が崩れて
# bkt->hq.cqe_next が引けなかった。あわせて
# libc sys/queue.h に CIRCLEQ 一式と、タグつき
# 定義をメンバの型にする形 (CIRCLEQ_HEAD)、
# union / enum の定義つきメンバも受ける。
# C11 の名前自体が無い匿名メンバは対象外。
# 旧ビルドでは そのメンバはありません、で落ちる
cat > "$TMP/bdb_anonmem.c" <<'EOF'
#include <sys/queue.h>
#include <sys/types.h>
typedef struct _bkt {
    CIRCLEQ_ENTRY(_bkt) hq;
    CIRCLEQ_ENTRY(_bkt) q;
    int v;
} BKT;
typedef struct {
    CIRCLEQ_HEAD(_lqh, _bkt) lqh;
    CIRCLEQ_HEAD(_hqh, _bkt) hqh[4];
    caddr_t map;
    int n;
} MPOOL;
struct outer {
    struct { int x; int y; } in;
    union { int i; char c; } u;
    struct { int a; } arr[3];
    struct inner2 { int z; } tagged;
    enum { EA = 65, EB } e;
    enum Color { RED = 66 } color;
    int v;
};
typedef struct { struct { int x; } in; int v; } Outer;
struct nest { struct { struct { int deep; } mid; int x; } in; int v; };
struct same { struct { int x; } in; int x; };
struct same { struct { int x; } in; int x; };
int main(void) {
    BKT a; BKT b; BKT c; BKT d; MPOOL mp; BKT *p; int sum;
    struct outer o;
    Outer t;
    struct nest nn;
    struct same sm;
    struct outer o2 = { { 1, 2 }, { 3 }, { { 4 }, { 5 }, { 6 } }, { 7 }, EB, RED, 8 };
    a.v = 1; b.v = 2; c.v = 3; d.v = 4;
    CIRCLEQ_INIT(&mp.lqh);
    putc(CIRCLEQ_EMPTY(&mp.lqh) ? 65 : 88);
    CIRCLEQ_INSERT_TAIL(&mp.lqh, &a, hq);
    CIRCLEQ_INSERT_TAIL(&mp.lqh, &b, hq);
    CIRCLEQ_INSERT_HEAD(&mp.lqh, &c, hq);
    CIRCLEQ_INSERT_AFTER(&mp.lqh, &a, &d, hq);
    sum = 0;
    CIRCLEQ_FOREACH(p, &mp.lqh, hq) sum += p->v;
    putc(sum == 10 ? 66 : 88);
    putc(CIRCLEQ_FIRST(&mp.lqh)->v == 3 ? 67 : 88);
    putc(CIRCLEQ_LAST(&mp.lqh)->v == 2 ? 68 : 88);
    CIRCLEQ_REMOVE(&mp.lqh, &a, hq);
    putc(CIRCLEQ_NEXT(&c, hq)->v == 4 ? 69 : 88);
    putc(CIRCLEQ_PREV(&d, hq)->v == 3 ? 70 : 88);
    CIRCLEQ_INIT(&mp.hqh[2]);
    CIRCLEQ_INSERT_TAIL(&mp.hqh[2], &a, q);
    putc(mp.hqh[2].cqh_first->v == 1 ? 71 : 88);
    putc((&mp.lqh)->cqh_first->v == 3 ? 72 : 88);
    o.in.x = 1; o.in.y = 2; o.u.i = 3;
    o.arr[1].a = 4; o.tagged.z = 5; o.e = EB; o.color = RED; o.v = 6;
    putc(o.in.x + o.in.y == 3 ? 73 : 88);
    putc(o.u.i == 3 && o.arr[1].a == 4 ? 74 : 88);
    putc(o.tagged.z == 5 && o.e == 66 && o.color == 66 ? 75 : 88);
    t.in.x = 7; t.v = 8;
    putc(t.in.x + t.v == 15 ? 76 : 88);
    nn.in.mid.deep = 9; nn.in.x = 10;
    putc(nn.in.mid.deep + nn.in.x == 19 ? 77 : 88);
    sm.in.x = 11; sm.x = 12;
    putc(sm.in.x + sm.x == 23 ? 78 : 88);
    putc(o2.in.y == 2 && o2.arr[2].a == 6 && o2.v == 8 ? 79 : 88);
    putc(sizeof(BKT) == 40 ? 80 : 88);
    putc(sizeof(struct outer) == 40 ? 81 : 88);
    putc(sizeof(MPOOL) == 96 ? 82 : 88);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/bdb_anonmem.c" > "$TMP/bdb_anonmem.bin" || fail "BDB段6: 匿名構造体メンバが訳せない"
check_tail "$TMP/bdb_anonmem.bin" ABCDEFGHIJKLMNOPQR "BDB段6: 匿名構造体メンバ"
# 名前自体が無い C11 の匿名メンバは対象外
check_error 'struct S { struct { int x; }; }; int main(void) { return 0; }' "BDB段6: 名前なし匿名メンバ"
check_error 'struct S { union { int i; }; }; int main(void) { return 0; }' "BDB段6: 名前なし匿名 union メンバ"
check_error 'struct S { struct { int x; } in; int in; }; int main(void) { return 0; }' "BDB段6: メンバ名の重なり"
check_error 'struct S { struct { int x; } in; }; struct S { struct { int y; } in; }; int main(void) { return 0; }' "BDB段6: 違う構成の再定義"

# --- BDB 段6: 複数行コメント ---
# hash.h の #define NCACHED 32 の行内コメントが
# 次の行へ続き、2行目が本文に残っていた。
# コメントは空白1つと同じ扱い (C17 5.1.1.2
# 翻訳フェーズ3) で、複数行コメントの中の改行は
# 指令行の終わりにならず、閉じた行の残りも同じ
# 指令に属する。旧ビルドでは本文に残った
# 「* points */」で落ちる
cat > "$TMP/bdb_mlc_inc.h" <<'EOF'
#define INCVAL 73
EOF
{
cat <<'EOF'
typedef struct {
    int high_mask;  /* Mask to modulo into entire table */
    int low_mask;   /* Mask to modulo into lower half of
                     * table */
#define NCACHED 32          /* number of bit maps and spare
                     * points */
    int spares[NCACHED];    /* spare pages for overflow */
    int bitmaps[NCACHED];   /* address of overflow page
                             * bitmaps */
} HASHHDR;
#define V1 1 /* x
y */ + 2
/* x
y */ #define V2 68
# /* x
y */ define V3 0
#define /* x
y */ V4 69
#define ADD(a, /* x
y */ b) ((a) + (b))
#define OBJ /*x*/ (5)
#define STR "/* not comment */"
#define SLASH '/'
#define V5 1 // line comment
#include /* x
y */ "bdb_mlc_inc.h" /* x
y */
#ifdef V2 /* x
y */
int dummy1;
#else /* x
y */
int dummy2;
#endif /* x
y */
#undef V3 /* x
y */
int main(void) {
    HASHHDR h;
    char *s = STR;
    /* multi
       line */ h.spares[31] = 65;
    putc(h.spares[31]);
    putc(sizeof(h.spares) / sizeof(h.spares[0]) == 32 ? 66 : 88);
    putc(V1 == 3 ? 67 : 88);
    putc(V2);
    putc(V4);
    putc(ADD(30, 40) == 70 ? 70 : 88);
    putc(OBJ == 5 ? 71 : 88);
    putc(s[0] == SLASH && s[1] == '*' ? 72 : 88);
    putc(INCVAL);
    putc(V5 + 73 == 74 ? 74 : 88);
    putc(ADD(1 /* ),
        , */ , 74) == 75 ? 75 : 88);
    putc(LONGC == 1 ? 76 : 88);
    return 0;
}
EOF
} > "$TMP/bdb_mlc.c"
# 本体の上限 (511文字) を超える長さのコメントでも
# 本体に入らないので通る形を先頭に足す
{
printf '#define LONGC 1 /* '
printf 'x%.0s' $(seq 600)
printf ' */\n'
cat "$TMP/bdb_mlc.c"
} > "$TMP/bdb_mlc2.c"
"$IWAC" --bare -I "$TMP" "$TMP/bdb_mlc2.c" > "$TMP/bdb_mlc.bin" || fail "BDB段6: 複数行コメントが訳せない"
check_tail "$TMP/bdb_mlc.bin" ABCDEFGHIJKL "BDB段6: 複数行コメント"
# 閉じていないブロックコメントはエラー
check_error '#define A 1 /* x
int main(void) { return A; }' "BDB段6: #define 本体の未終了コメント"
check_error '#ifdef X /* x
int main(void) { return 0; }' "BDB段6: 指令行の未終了コメント"
check_error '#if 1 /* x
int main(void) { return 0; }' "BDB段6: #if の未終了コメント"
check_error 'int main(void) { return 1; } /* x' "BDB段6: 本文の未終了コメント"

# --- -std 段0: 入力の版の宣言 ---
# doc/std-option-design.md 段0。値の受け付けと
# 内部の版番号だけで、振る舞いは切り替えない。
# 旧ビルドでは -std=... が入力として読まれて落ちる
cat > "$TMP/std0.c" <<'EOF'
int main(void) { putc(65); return 0; }
EOF
"$IWAC" "$TMP/std0.c" > "$TMP/std0_def.elf" || fail "-std段0: 既定で訳せない"
for v in c89 c90 c99 c11 c17 c23; do
    "$IWAC" -std=$v "$TMP/std0.c" > "$TMP/std0_$v.elf" \
        || fail "-std段0: -std=$v が訳せない"
    cmp -s "$TMP/std0_def.elf" "$TMP/std0_$v.elf" \
        || fail "-std段0: -std=$v で出力が変わった (段0は不変のはず)"
done
echo "ok: -std段0: 各値で出力は既定と同じ"
# 繰り返しは最後を採る (-I との混在も)
"$IWAC" -std=c17 -I "$TMP" -std=c89 "$TMP/std0.c" > "$TMP/std0_rep.elf" \
    || fail "-std段0: 繰り返しが訳せない"
cmp -s "$TMP/std0_def.elf" "$TMP/std0_rep.elf" \
    || fail "-std段0: 繰り返しで出力が変わった"
echo "ok: -std段0: 繰り返しも出力は同じ"
# 知らない値はエラーで、出力は空
for v in gnu17 c2x iso9899:1990 ""; do
    if "$IWAC" -std=$v "$TMP/std0.c" > "$TMP/std0_err.elf" 2>/dev/null; then
        fail "-std段0: -std=$v はエラーになるはずが成功してしまった"
    fi
    [ ! -s "$TMP/std0_err.elf" ] \
        || fail "-std段0: -std=$v はエラーなのに出力された"
done
echo "ok: -std段0: 知らない値はエラーになり、出力は空だった"

# --- -std 段1: K&R 形式の関数定義 ---
# doc/std-option-design.md 段1。括弧の中は引数名の
# 並び、型は括弧の後ろに書く形 (BDB 1.85 の形)。
# C89〜C17 で受けて警告し、C23 でエラー。
# 暗黙 int (戻り値・引数の型・変数の型の省略) は
# どのモードでも受けない。旧ビルドでは引数の
# 名前の並びで落ちる
cat > "$TMP/std1.c" <<'EOF'
typedef struct DBT { char *data; int size; } DBT;
static int add(a, b)
    int a, b;
{
    return a + b;
}
static int get(p, key, val)
    char *p;
    const DBT *key, *val;
{
    return p[0] + key->size + val->size;
}
/* 引数昇格: K&R 形式では char / short は int に、
 * float は double に昇格して渡る約束だった
 * (C17 6.5.2.2)。iwac は plain な char / short /
 * int が全部8バイトで float 型が無く double
 * だけのため、昇格は現行表現では何もしない。
 * ここでは char / short / double の受け渡しが
 * プロトタイプ付きと同じ値になることを固定する */
static int prom(c, s, d)
    char c;
    short s;
    double d;
{
    return c + s + (int)d;
}
int main(void) {
    DBT k;
    DBT v;
    k.size = 1;
    v.size = 2;
    putc(add(40, 25));
    putc(get("A", &k, &v));
    putc(prom(65, 2, 3.0));
    return 0;
}
EOF
for v in c89 c90 c99 c11 c17; do
    "$IWAC" --bare -std=$v "$TMP/std1.c" \
        > "$TMP/std1_$v.bin" 2> "$TMP/std1_$v.log" \
        || fail "-std段1: -std=$v で K&R 定義が訳せない"
    grep -q 'iwac: warning: K&R形式の関数定義' \
        "$TMP/std1_$v.log" \
        || fail "-std段1: -std=$v で警告が出ていない"
    cmp -s "$TMP/std1_c89.bin" "$TMP/std1_$v.bin" \
        || fail "-std段1: -std=$v で出力が c89 と違う"
done
echo "ok: -std段1: K&R 定義は C89〜C17 で受けて警告し、出力は同じ"
# 既定 (C17 相当) でも受ける
"$IWAC" --bare "$TMP/std1.c" > "$TMP/std1_def.bin" \
    2> "$TMP/std1_def.log" \
    || fail "-std段1: 既定で K&R 定義が訳せない"
cmp -s "$TMP/std1_c89.bin" "$TMP/std1_def.bin" \
    || fail "-std段1: 既定の出力が c89 と違う"
check_tail "$TMP/std1_c89.bin" ADF "-std段1: K&R 定義の実行 (昇格含む)"
# C23 ではエラーで、出力は空。誘導も出る
if "$IWAC" --bare -std=c23 "$TMP/std1.c" \
        > "$TMP/std1_c23.bin" 2> "$TMP/std1_c23.log"; then
    fail "-std段1: C23 で K&R 定義が通ってしまった"
fi
[ ! -s "$TMP/std1_c23.bin" ] \
    || fail "-std段1: C23 はエラーなのに出力された"
grep -q 'C23 では使えません' "$TMP/std1_c23.log" \
    || fail "-std段1: C23 のエラー文が違う"
echo "ok: -std段1: K&R 定義は C23 でエラーになり、出力は空だった"
# 先行プロトタイプ・register・配列・関数ポインタ引数
cat > "$TMP/std1b.c" <<'EOF'
int apply(int (*)(int), int);
static int inc(x)
    register int x;
{
    return x + 1;
}
int apply(fp, v)
    int (*fp)(int);
    int v;
{
    return fp(v);
}
static int sum(a, n)
    int a[];
    int n;
{
    return a[0] + a[n - 1];
}
int main(void) {
    int a[2];
    a[0] = 60;
    a[1] = 5;
    putc(apply(inc, 64));
    putc(sum(a, 2));
    return 0;
}
EOF
"$IWAC" --bare -std=c89 "$TMP/std1b.c" \
    > "$TMP/std1b.bin" 2>/dev/null \
    || fail "-std段1: プロトタイプ・register・配列・関数ポインタの形が訳せない"
check_tail "$TMP/std1b.bin" AA "-std段1: 先行プロトタイプと宣言子の形"
# 暗黙 int と不正な形は、C89 でもエラーで出力は空
for prog in \
    'int f(a, b) int a; { return a + b; } int main(void) { return f(1, 2); }' \
    'int f(a) a; { return a; } int main(void) { return f(1); }' \
    'f(a) int a; { return a; } int main(void) { return f(1); }' \
    'int main(void) { register x; return 0; }' \
    'x; int main(void) { return 0; }' \
    'int f(a) int a; int a; { return a; } int main(void) { return f(1); }' \
    'int f(a) int b; { return a; } int main(void) { return f(1); }' \
    'int f(a, a) int a; { return a; } int main(void) { return f(1, 2); }'
do
    printf '%s\n' "$prog" > "$TMP/std1_err.c"
    if "$IWAC" --bare -std=c89 "$TMP/std1_err.c" \
            > "$TMP/std1_err.bin" 2>/dev/null; then
        fail "-std段1: 暗黙 int 等が C89 で通ってしまった: $prog"
    fi
    [ ! -s "$TMP/std1_err.bin" ] \
        || fail "-std段1: エラーなのに出力された: $prog"
done
echo "ok: -std段1: 暗黙 int と不正な形は C89 でもエラーになり、出力は空だった"


# --- BDB段7: -> メンバへの複合代入と左辺評価1回 ---
# (p)->flags &= ~(f) の形 (F_CLR / F_SET) と全演算子。
# 旧ビルドは括弧つきと <<= >>= で止まり、複合代入を
# 式に書くと二項演算子の段が頭を食って止まっていた
"$IWAC" --bare 'struct S{int f;}; int main(){struct S s; struct S*p; p=&s; s.f=18; (p)->f &= ~2; putc(49+s.f); (p)->f |= 1; putc(48+s.f); p->f <<= 1; putc(31+s.f); p->f >>= 1; putc(48+s.f); p->f *= 2; putc(31+s.f); p->f /= 2; putc(48+s.f); p->f %= 5; putc(63+s.f); p->f ^= 3; putc(64+s.f); p->f += 64; putc(s.f); p->f -= 0; putc(s.f); return 0;}' > "$TMP/bdb_cassign.bin"
check_tail "$TMP/bdb_cassign.bin" AAAAAAAAAA "BDB段7: -> メンバへの複合代入 (全演算子・括弧つき)"
# 左辺評価1回 (C17 6.5.16.2): 添字の i++、基底の
# 呼び出しは1回だけ。*p と要素の文の形も含む
"$IWAC" --bare 'struct S{int f;}; struct S arr[4]; struct S g; int calls; int idx(){calls=calls+1; return 1;} struct S* getp(){calls=calls+1; return &g;} int main(){int a[4]; int i; a[0]=10; a[1]=20; i=0; a[i++] += 5; if(i==1 && a[0]==15 && a[1]==20) putc(65); else putc(66); arr[0].f=10; arr[1].f=20; calls=0; arr[idx()].f += 5; if(calls==1 && arr[0].f==10 && arr[1].f==25) putc(65); else putc(66); g.f=10; calls=0; int x; x=(getp()->f += 5); if(calls==1 && g.f==15 && x==15) putc(65); else putc(66); int v; int *p; p=&v; v=16; *p >>= 2; if(v==4) putc(65); else putc(66); a[0]=8; a[0] <<= 2; if(a[0]==32) putc(65); else putc(66); return 0;}' > "$TMP/bdb_cassign2.bin"
check_tail "$TMP/bdb_cassign2.bin" AAAAA "BDB段7: 複合代入の左辺評価は1回だけ"
# double・ビットフィールド・char の折り返し・
# ポインタメンバの歩幅
"$IWAC" --bare 'struct S{double d; int f:5; char c; int *q;}; int main(){struct S s; struct S*p; p=&s; s.d=1.5; p->d += 2.5; if(s.d==4.0) putc(65); else putc(66); s.f=3; p->f += 4; putc(58+s.f); s.c=200; p->c += 100; putc(64+s.c/44); int a[4]; a[0]=65; a[2]=66; s.q=a; p->q += 2; putc(*p->q); p->q -= 2; putc(*p->q); return 0;}' > "$TMP/bdb_cassign3.bin"
check_tail "$TMP/bdb_cassign3.bin" AAABA "BDB段7: double・ビットフィールド・char・ポインタメンバの複合代入"

# --- BDB段8: libc の名前・キャスト越し書き込み・構造体の代入 ---
# libc に無い名前 (O_ACCMODE / O_EXCL / O_EXLOCK /
# O_SHLOCK / MAXPATHLEN / BYTE_ORDER / EFTYPE /
# abort / fcntl) の補充。旧ビルドは名前が無くて止まる
cat > "$TMP/bdb_names.c" <<'EOF'
#include <fcntl.h>
#include <errno.h>
#include <sys/param.h>
#include <endian.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    char path[MAXPATHLEN];
    path[0] = 65;
    putc(path[0]);
    putc((O_RDWR & O_ACCMODE) == O_RDWR ? 66 : 88);
    putc(O_EXCL != 0 && O_EXLOCK != 0 && O_SHLOCK != 0 &&
         O_EXLOCK != O_SHLOCK ? 67 : 88);
    putc(BYTE_ORDER == LITTLE_ENDIAN &&
         LITTLE_ENDIAN != BIG_ENDIAN ? 68 : 88);
    putc(MAXPATHLEN == 1024 ? 69 : 88);
    putc(EFTYPE != EINVAL &&
         strcmp(strerror(EFTYPE),
                "Inappropriate file type or format") == 0
         ? 70 : 88);
    putc(SIGABRT == 6 ? 71 : 88);
    putc(F_GETFD != F_SETFD && FD_CLOEXEC == 1 ? 72 : 88);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/bdb_names.c" libc/errno.c libc/string.c > "$TMP/bdb_names.bin" || fail "BDB段8: libc の名前が訳せない"
check_tail "$TMP/bdb_names.bin" ABCDEFGH "BDB段8: libc の名前の補充"
# open の O_EXCL / O_EXLOCK と fcntl の実体は
# kosaba_io.c (syscall3 を使うので ELF として訳せる
# ことだけ見る。振る舞いはゲスト確認)
cat > "$TMP/bdb_open.c" <<'EOF'
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
int main(void) {
    int fd = open("f", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0)
        return 1;
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
        return 2;
    if (fcntl(fd, F_GETFD) != FD_CLOEXEC)
        return 3;
    if (open("f", O_RDWR | O_EXLOCK) < 0)
        return 4;
    return 0;
}
EOF
"$IWAC" -I libc "$TMP/bdb_open.c" libc/kosaba_io.c libc/errno.c libc/string.c libc/malloc.c libc/stat.c libc/abort.c libc/signal.c > "$TMP/bdb_open.elf" || fail "BDB段8: open / fcntl / abort の ELF が出ない"
echo "ok: BDB段8: open / fcntl / abort の ELF が出た"

# キャスト越しの書き込み文 (*(int *)p = 42;)。
# 文の頭・while 本体1文・for 更新部・複合代入と、
# 書く幅がキャスト先の型で決まること
cat > "$TMP/bdb_cast.c" <<'EOF'
#include <sys/types.h>
#include <stdint.h>
int main(void) {
    int x;
    char *p;
    char buf[8];
    int i;
    p = (char *)&x;
    *(int *)p = 65;
    putc(x);
    i = 0;
    while (i < 1) {
        *(int *)p = 66;
        i = i + 1;
    }
    putc(x);
    if (1)
        *(int *)p = 67;
    putc(x);
    for (i = 0; i < 1; i = i + 1)
        *(int *)p = 68;
    putc(x);
    *(int *)p += 1;
    putc(x);
    for (i = 0; i < 8; i = i + 1)
        buf[i] = 0;
    buf[4] = 69;
    *(uint32_t *)buf = 65;
    putc(buf[0]);
    putc(buf[4]);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/bdb_cast.c" > "$TMP/bdb_cast.bin" || fail "BDB段8: キャスト越し書き込みが訳せない"
check_tail "$TMP/bdb_cast.bin" ABCDEAE "BDB段8: キャスト越しの書き込み文と幅"
# 構造体の代入: 変数・メンバ・連鎖・配列メンバの
# decay (BT_CLR の形)・値渡し・戻り値
cat > "$TMP/bdb_struct.c" <<'EOF'
typedef struct _epg { int pgno; int index; } EPG;
struct T { EPG cur; EPG stack[4]; EPG *sp; };
static int get_pgno(EPG e) { return e.pgno; }
static EPG make_epg(int pgno) {
    EPG e;
    e.pgno = pgno;
    e.index = 0;
    return e;
}
int main(void) {
    struct T t;
    struct T *p;
    EPG e;
    EPG f;
    p = &t;
    e.pgno = 65;
    e.index = 66;
    p->cur = e;
    putc(t.cur.pgno);
    putc(t.cur.index);
    f = p->cur = e;
    putc(f.pgno);
    p->sp = p->stack;
    p->sp->pgno = 67;
    putc(t.stack[0].pgno);
    putc(get_pgno(e));
    f = make_epg(68);
    putc(f.pgno);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_struct.c" > "$TMP/bdb_struct.bin" || fail "BDB段8: 構造体の代入が訳せない"
check_tail "$TMP/bdb_struct.bin" ABACAD "BDB段8: 構造体の代入・連鎖・decay・値渡し・戻り値"
# Duff's device: case ラベルが do ループの中に
# 入る形 (Berkeley DB hash3)。len 0〜20 で
# 数えた回数が len と一致すること
cat > "$TMP/bdb_duff.c" <<'EOF'
int count(int len) {
    int n;
    int loop;
    n = 0;
    if (len > 0) {
        loop = (len + 7) >> 3;
        switch (len & 7) {
        case 0: do { n = n + 1;
        case 7:      n = n + 1;
        case 6:      n = n + 1;
        case 5:      n = n + 1;
        case 4:      n = n + 1;
        case 3:      n = n + 1;
        case 2:      n = n + 1;
        case 1:      n = n + 1;
                } while (--loop);
        }
    }
    return n;
}
int main(void) {
    int len;
    for (len = 0; len <= 20; len = len + 1)
        putc(count(len) == len ? 65 : 88);
    switch (2) {
    case 1: putc(88); break;
    default: putc(66); break;
    }
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_duff.c" > "$TMP/bdb_duff.bin" || fail "BDB段8: Duff's device が訳せない"
check_tail "$TMP/bdb_duff.bin" AAAAAAAAAAAAAAAAAAAAAB "BDB段8: Duff's device (case がループの中)"
# &ポインタメンバ[i] と for 更新部の *p++ = ch
cat > "$TMP/bdb_addr.c" <<'EOF'
struct S { char *buf; };
int main(void) {
    struct S s;
    struct S *sp;
    char b[8];
    char *p;
    int i;
    sp = &s;
    sp->buf = b;
    p = &sp->buf[2];
    *p = 65;
    putc(b[2]);
    p = b;
    for (i = 0; i < 2; *p++ = 66 + i, i = i + 1)
        ;
    putc(b[0]);
    putc(b[1]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_addr.c" > "$TMP/bdb_addr.bin" || fail "BDB段8: &メンバ[i] / for 更新部の *p++ が訳せない"
check_tail "$TMP/bdb_addr.bin" ABC "BDB段8: &ポインタメンバ[i] と for 更新部の *p++ = ch"

# --- ファイルロック: open_ex / flock / fsync / ftruncate (86〜89) ---
# KosabaOS のファイルロック実装 (main 56f853c) に
# 合わせた受け口。名前と値、strerror は bare で
# 確かめ、実体は ELF が出ることだけ見る
# (振る舞いは KosabaOS 側のゲスト確認)
cat > "$TMP/filelock_names.c" <<'EOF'
#include <sys/file.h>
#include <errno.h>
#include <string.h>
int main(void) {
    putc(LOCK_SH == 1 && LOCK_EX == 2 &&
         LOCK_NB == 4 && LOCK_UN == 8 ? 65 : 88);
    putc(EAGAIN == 11 && EWOULDBLOCK == EAGAIN ? 66 : 88);
    putc(EROFS == 30 && EDEADLK == 35 ? 67 : 88);
    putc(strcmp(strerror(EWOULDBLOCK),
                "Resource temporarily unavailable") == 0
         ? 68 : 88);
    putc(strcmp(strerror(EROFS),
                "Read-only file system") == 0 ? 69 : 88);
    putc(strcmp(strerror(EDEADLK),
                "Resource deadlock avoided") == 0 ? 70 : 88);
    return 0;
}
EOF
"$IWAC" --bare -I libc "$TMP/filelock_names.c" libc/errno.c libc/string.c > "$TMP/filelock_names.bin" || fail "ファイルロック: LOCK_* / errno の名前が訳せない"
check_tail "$TMP/filelock_names.bin" ABCDEF "ファイルロック: LOCK_* と EAGAIN / EROFS / EDEADLK"
cat > "$TMP/filelock.c" <<'EOF'
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <errno.h>
int main(void) {
    int fd = open("f", O_CREAT | O_EXCL | O_RDWR |
                  O_EXLOCK, 0600);
    if (fd < 0)
        return 1;
    if (flock(fd, LOCK_EX | LOCK_NB) < 0)
        return 2;
    if (fsync(fd) < 0)
        return 3;
    if (ftruncate(fd, 16) < 0)
        return 4;
    if (ftruncate(fd, 4) < 0)
        return 5;
    if (flock(fd, LOCK_UN) < 0)
        return 6;
    if (open("f", O_CREAT | O_EXCL | O_RDWR, 0600) >= 0)
        return 7;
    if (errno != EEXIST)
        return 8;
    return 0;
}
EOF
"$IWAC" -I libc "$TMP/filelock.c" libc/kosaba_io.c libc/file.c libc/errno.c libc/string.c libc/malloc.c libc/stat.c libc/stdio.c libc/fmt_float.c libc/stdlib.c libc/ctype.c libc/abort.c libc/signal.c libc/env.c > "$TMP/filelock.elf" || fail "ファイルロック: open / flock / fsync / ftruncate の ELF が出ない"
echo "ok: ファイルロック: open_ex / flock / fsync / ftruncate の ELF が出た"

# --- プリプロセッサ段3: -D / -U オプション ---
# 設計は doc/preproc-design.md。コマンドラインで
# マクロを定義・取り消す。旧ビルドは -D を知らず
# ファイル名として読んで落ちる
# 基本形: 値なしは 1、値あり、関数マクロ形式、
# 空の値、別引数の形 (-D 名前=値)
cat > "$TMP/pp3a.c" <<'EOF'
int main(void) {
    putc(64 + FOO);
    putc(BAR);
    putc(FN(66));
    putc(EMPTY 68);
    putc(BAZ);
    return 0;
}
EOF
"$IWAC" --bare -DFOO -DBAR=66 -D'FN(x)=x+1' -DEMPTY= -D BAZ=69 "$TMP/pp3a.c" > "$TMP/pp3a.bin" || fail "pp段3: -D の基本形が訳せない"
check_tail "$TMP/pp3a.bin" ABCDE "pp段3: -D 値なし=1・値・関数マクロ・空・別引数"
# 順序どおりに効く: -D の後の -U で消え、
# -U の後の -D で付く。-U は定義済みマクロにも効く
cat > "$TMP/pp3b.c" <<'EOF'
int main(void) {
#ifdef A
    putc(88);
#else
    putc(65);
#endif
#ifdef B
    putc(66);
#else
    putc(88);
#endif
#ifdef __IWAC__
    putc(88);
#else
    putc(67);
#endif
    return 0;
}
EOF
"$IWAC" --bare -DA -UA -UB -DB -U__IWAC__ "$TMP/pp3b.c" > "$TMP/pp3b.bin" || fail "pp段3: -D / -U の順序が訳せない"
check_tail "$TMP/pp3b.bin" ABC "pp段3: -D / -U は書いた順に効く"
# 再定義: -D 同士と、ソースの #define が -D を
# 上書きする形は、警告して置き換える (gcc 互換)
cat > "$TMP/pp3c.c" <<'EOF'
#define S 67
int main(void) {
    putc(R);
    putc(S);
    return 0;
}
EOF
"$IWAC" --bare -DR=65 -DR=66 -DS=65 "$TMP/pp3c.c" > "$TMP/pp3c.bin" 2> "$TMP/pp3c.log" || fail "pp段3: 再定義が訳せない"
check_tail "$TMP/pp3c.bin" BC "pp段3: -D が絡む再定義は置き換える"
grep -q 'iwac: warning: マクロの再定義' "$TMP/pp3c.log" || fail "pp段3: 再定義の警告が出ていない"
echo "ok: pp段3: 再定義の警告"
# 名前が識別子でない -D / -U はエラーで出力が空
if "$IWAC" --bare -D1FOO "$TMP/pp3a.c" > "$TMP/pp3d.bin" 2>/dev/null; then
    fail "pp段3: -D1FOO が通ってしまった"
fi
if [ -s "$TMP/pp3d.bin" ]; then
    fail "pp段3: -D1FOO で出力が出ている"
fi
if "$IWAC" --bare -UFOO=1 "$TMP/pp3a.c" > "$TMP/pp3e.bin" 2>/dev/null; then
    fail "pp段3: -UFOO=1 が通ってしまった"
fi
echo "ok: pp段3: 不正な -D / -U はエラー"


# --- BDB段9: for の欄の式とカンマ演算子 ---
# hash.c の bucket++, hashp->cndx = 1 の形。更新部・
# 初期化部・条件部はどれも式で、カンマ演算子で繋げる。
# 旧ビルドは更新部のメンバ代入で止まる
cat > "$TMP/bdb_for.c" <<'EOF'
struct H { int cndx; int n; };
struct S { int x; };
int a[4];
int calls;
int f(void) { calls = calls + 1; return 0; }
int main(void) {
    struct H h;
    struct H *p;
    struct S s;
    struct S t;
    int bucket;
    int i;
    int j;
    int sum;
    int *q;
    p = &h;
    h.cndx = 0;
    h.n = 0;
    sum = 0;
    /* BDB の形そのもの: 更新部のメンバ代入 */
    for (bucket = 0; bucket < 3; bucket++, p->cndx = 1)
        sum = sum + bucket;
    putc(sum == 3 && h.cndx == 1 ? 65 : 88);
    /* 更新部: 要素・*p・複合代入・呼び出し・後置 */
    for (i = 0; i < 3; a[0] = i, i++)
        ;
    putc(a[0] == 2 ? 65 : 88);
    q = &sum;
    for (i = 0; i < 3; *q += 10, i++)
        ;
    putc(sum == 33 ? 65 : 88);
    for (i = 0; i < 3; p->n += 2, a[1] += 1, i++)
        ;
    putc(h.n == 6 && a[1] == 3 ? 65 : 88);
    calls = 0;
    for (i = 0; i < 3; f(), h.cndx++, i++)
        ;
    putc(calls == 3 && h.cndx == 4 ? 65 : 88);
    /* continue でも更新部は全部走る */
    sum = 0;
    for (i = 0; i < 5; i++, p->n += 1) {
        if (i == 2)
            continue;
        sum = sum + 1;
    }
    putc(sum == 4 && h.n == 11 ? 65 : 88);
    /* 初期化部: メンバ・要素・*p・呼び出し・後置を
     * カンマで繋ぐ。未宣言の名前への代入も従来どおり */
    calls = 0;
    for (h.cndx = 0, a[0] = 0, *q = 0, f(), i = 0;
         i < 2; i++)
        sum = sum + 1;
    putc(h.cndx == 0 && a[0] == 0 && sum == 2 &&
         calls == 1 ? 65 : 88);
    for (k = 0; k < 2; k++)
        ;
    putc(k == 2 ? 65 : 88);
    /* 構造体の丸ごと代入もカンマの左に書ける */
    t.x = 9;
    for (s = t, i = 0; i < 1; s.x = 10, i++)
        ;
    putc(s.x == 10 ? 65 : 88);
    /* 条件部: 左は毎回評価して捨て、右の値で判定。
     * 左が 0 でも止まらない */
    i = 0;
    j = 99;
    for (; j = 0, i < 3; i++)
        j = j + 1;
    putc(i == 3 && j == 0 ? 65 : 88);
    for (i = 0; p->cndx = i, i < 3; i++)
        ;
    putc(h.cndx == 3 ? 65 : 88);
    /* かっこの中のカンマ演算子は右の値になる */
    sum = (i = 1, i + 41);
    putc(sum == 42 && i == 1 ? 65 : 88);
    calls = 0;
    sum = (f(), 7);
    putc(sum == 7 && calls == 1 ? 65 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_for.c" > "$TMP/bdb_for.bin" || fail "BDB段9: for の欄の式が訳せない"
check_tail "$TMP/bdb_for.bin" AAAAAAAAAAAA "BDB段9: for の初期化・条件・更新の式とカンマ演算子"

# --- BDB段10: 関数ポインタの間接呼び出しとキャスト ---
# bt_utils.c の (*t->bt_cmp)(k1, &k2) と、db.c の
# (int (*)())__dberr。旧ビルドはどちらでも止まる
cat > "$TMP/bdb_fptr.c" <<'EOF'
struct T {
    int (*bt_cmp)(int, int);
    int (*del)(int, int, int);
    int (*any)();
};
int cmpf(int a, int b) { return a - b; }
int errf(void) { return 7; }
int (*tab[2])(int, int);
int main(void) {
    struct T t;
    struct T *p;
    int (*fp)();
    p = &t;
    t.bt_cmp = cmpf;
    putc((*p->bt_cmp)(10, 3) == 7 ? 65 : 88);
    tab[0] = cmpf;
    putc((*tab[0])(10, 3) == 7 ? 65 : 88);
    /* 引数の型を書かない形へのキャストを、引数3つの
     * メンバへ代入して呼ぶ (dbp->del の形) */
    p->del = (int (*)())errf;
    putc(p->del(1, 2, 3) == 7 ? 65 : 88);
    /* プロトタイプ付きのキャストと直接の呼び出し */
    putc(((int (*)(int, int))cmpf)(10, 3) == 7 ? 65 : 88);
    putc(((int (*)())cmpf)(10, 3) == 7 ? 65 : 88);
    /* 引数の型を書かない宣言でも引数を渡して呼べる */
    fp = cmpf;
    putc(fp(10, 3) == 7 ? 65 : 88);
    /* 引数の型を書かないメンバも同じ (BDB段4 の
     * エラー期待はここで受け付ける形に変わった) */
    t.any = cmpf;
    putc(t.any(10, 3) == 7 ? 65 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_fptr.c" > "$TMP/bdb_fptr.bin" || fail "BDB段10: 関数ポインタの間接呼び出し・キャストが訳せない"
check_tail "$TMP/bdb_fptr.bin" AAAAAAA "BDB段10: (*t->bt_cmp)(...) と (int (*)())f"
# 署名の食い違いと引数の数は従来どおりエラー
if "$IWAC" --bare 'int f(int a){return a;} int main(){int (*fp)(int,int); fp=f; return fp(1,2);}' > "$TMP/bdb_fptr_err.bin" 2>/dev/null; then
    fail "BDB段10: 署名の食い違いが通ってしまった"
fi
if "$IWAC" --bare 'int f(int a){return a;} int main(){int (*fp)(int); fp=f; return fp(1,2);}' > "$TMP/bdb_fptr_err2.bin" 2>/dev/null; then
    fail "BDB段10: 引数の数の食い違いが通ってしまった"
fi
echo "ok: BDB段10: 署名・引数の数の検査は残っている"

# --- BDB段11: メンバの先の要素への書き込み文 ---
# hash.c の hashp->dir[i] = &store[...]; 文として
# 書いた形だけが止まっていた (if の条件式の中は
# 通っていた)。複合代入・++/-- も合わせて見る。
# 旧ビルドは最初の書き込み文で止まる
cat > "$TMP/bdb_melem.c" <<'EOF'
typedef int *SEGMENT;
struct H {
    SEGMENT *dir;
    int *vals;
    char *buf;
    int **rows;
};
int store[8];
int vals[4];
char buf[4];
int *rows[2];
int main(void) {
    struct H h;
    struct H *p;
    int i;
    p = &h;
    p->dir = rows;
    /* BDB の形: ポインタメンバの要素へ住所を書く */
    for (i = 0; i < 2; i++)
        p->dir[i] = &store[i * 4];
    putc(p->dir[1] == &store[4] ? 65 : 88);
    p->vals = vals;
    p->vals[1] = 40;
    p->vals[1] += 2;
    putc(p->vals[1] == 42 ? 65 : 88);
    p->vals[1]++;
    ++p->vals[1];
    p->vals[1]--;
    --p->vals[1];
    putc(p->vals[1] == 42 ? 65 : 88);
    /* 左辺の添字は1回だけ評価される */
    i = 1;
    p->vals[i++] += 1;
    putc(i == 2 && p->vals[1] == 43 && p->vals[2] == 0
         ? 65 : 88);
    /* char の要素は1バイト幅で書く */
    p->buf = buf;
    p->buf[0] = 65;
    p->buf[0]++;
    putc(buf[0] == 66 && buf[1] == 0 ? 65 : 88);
    /* 二重添字の書き込み文と複合代入・後置 */
    p->rows = rows;
    rows[1] = vals;
    p->rows[1][2] = 10;
    p->rows[1][2] += 5;
    p->rows[1][2]++;
    putc(vals[2] == 16 ? 65 : 88);
    /* . の形と (*p)++ / ++*p も同じ道 */
    h.vals[3] = 7;
    (*p->vals)++;
    ++*p->vals;
    putc(h.vals[3] == 7 && vals[0] == 2 ? 65 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb_melem.c" > "$TMP/bdb_melem.bin" || fail "BDB段11: メンバの先の要素への書き込み文が訳せない"
check_tail "$TMP/bdb_melem.bin" AAAAAAA "BDB段11: p->dir[i] = 値; と複合代入・++/--"
# 要素が構造体のときの増減はエラー
if "$IWAC" --bare 'struct E{int x;int y;}; struct H{struct E *dir;}; int main(void){struct H h;struct H*p;p=&h;p->dir[1]++;return 0;}' > "$TMP/bdb_melem_err.bin" 2>/dev/null; then
    fail "BDB段11: 構造体の要素への ++ が通ってしまった"
fi
echo "ok: BDB段11: 構造体の要素への増減はエラー"

# --- int幅段1+2: LP64 化 (設計は doc/int-width-design.md) ---
# 段0の物差しの期待値を LP64 の形へ書き換え、昇格・
# 通常の算術変換・キャスト・引数と戻り値の正規化を足す。
# 各確認は A (期待どおり) / X (食い違い) を1文字出す
cat > "$TMP/intwidth0.c" <<'EOF'
enum E { E0, E1 };
struct A { char c; int i; char d; };
struct B { char c; short s; char d; };
struct C { char c; long l; };
union U { char c[9]; int i; };
struct BF { unsigned int a:3; unsigned int b:5; };
struct M { short s; int i; char c; };
int arr[3];
short sarr[3];
int gi = 2147483647;
short gs = 32767;
int f(int x) { return x + 1; }
short g(long x) { return x; }
int main(void) {
    struct A a;
    struct M m;
    int i;
    unsigned int u;
    short s;
    unsigned short us;
    char c;
    signed char sc;
    long l;
    /* sizeof: LP64 (char 1 / short 2 / int 4 /
       long・long long 8 / enum 4) */
    putc(sizeof(char) == 1 ? 65 : 88);
    putc(sizeof(short) == 2 ? 65 : 88);
    putc(sizeof(int) == 4 ? 65 : 88);
    putc(sizeof(long) == 8 ? 65 : 88);
    putc(sizeof(long long) == 8 ? 65 : 88);
    putc(sizeof(unsigned int) == 4 ? 65 : 88);
    putc(sizeof(unsigned short) == 2 ? 65 : 88);
    putc(sizeof(char *) == 8 ? 65 : 88);
    putc(sizeof(enum E) == 4 ? 65 : 88);
    putc(sizeof(double) == 8 ? 65 : 88);
    /* 配置: A 12 / B 6 / C 16 / U 12、配列と
       ビットフィールドのユニットも幅どおり */
    putc(sizeof(struct A) == 12 ? 65 : 88);
    putc(sizeof(struct B) == 6 ? 65 : 88);
    putc(sizeof(struct C) == 16 ? 65 : 88);
    putc(sizeof(union U) == 12 ? 65 : 88);
    putc(sizeof(arr) == 12 ? 65 : 88);
    putc(sizeof(sarr) == 6 ? 65 : 88);
    putc(sizeof(struct BF) == 4 ? 65 : 88);
    putc((char *)&a.i - (char *)&a == 4 ? 65 : 88);
    /* 溢れ: int は4バイトで溢れ、unsigned int は
       2^32 で回る。short は int へ昇格してから
       演算するので式の中では溢れない */
    i = 2147483647;
    putc(i + 1 < 0 ? 65 : 88);
    u = 0xffffffffU;
    putc(u + 1 == 0 ? 65 : 88);
    s = 32767;
    putc(s + 1 == 32768 ? 65 : 88);
    s = s + 1;
    putc(s < 0 ? 65 : 88);
    us = 65535;
    putc(us + 1 == 65536 ? 65 : 88);
    /* char は符号なし (RISC-V の ABI どおり)、
       signed char は符号つき */
    c = 255;
    putc(c == 255 ? 65 : 88);
    sc = 255;
    putc(sc == -1 ? 65 : 88);
    /* キャストは切り詰める */
    l = 0xffffffffL + 1;
    putc((int)l == 0 ? 65 : 88);
    putc((short)65535 == -1 ? 65 : 88);
    putc((unsigned char)511 == 255 ? 65 : 88);
    /* 引数と戻り値は渡す側で正規化する */
    putc(f(2147483647) < 0 ? 65 : 88);
    putc(g(65535L) == -1 ? 65 : 88);
    putc(f(0xffffffffL) == 0 ? 65 : 88);
    /* 通常の算術変換: int と unsigned int では
       unsigned int が勝ち、long と unsigned int
       では long が勝つ */
    i = -1;
    u = 1;
    putc(i < u ? 88 : 65);
    putc(i == 0xffffffffU ? 65 : 88);
    l = -1;
    putc(l < u ? 65 : 88);
    putc(sizeof(i + u) == 4 ? 65 : 88);
    putc(sizeof(l + u) == 8 ? 65 : 88);
    putc(sizeof(s + s) == 4 ? 65 : 88);
    /* リテラルの型 */
    putc(sizeof(1) == 4 ? 65 : 88);
    putc(sizeof(1U) == 4 ? 65 : 88);
    putc(sizeof(1L) == 8 ? 65 : 88);
    putc(sizeof(0xffffffff) == 4 ? 65 : 88);
    putc(0xffffffff > 2147483647 ? 65 : 88);
    putc(-1 < 0xffffffff ? 88 : 65);
    /* 配置の実体: メンバ同士が隣を壊さない */
    m.s = -2;
    m.i = 2147483647;
    m.c = 65;
    putc(m.s == -2 && m.i == 2147483647 && m.c == 65 ? 65 : 88);
    arr[0] = -1;
    arr[1] = 2147483647;
    arr[2] = 65;
    putc(arr[0] == -1 && arr[1] == 2147483647 && arr[2] == 65 ? 65 : 88);
    sarr[0] = -1;
    sarr[1] = 32767;
    putc(sarr[0] == -1 && sarr[1] == 32767 ? 65 : 88);
    /* グローバル初期値と複合代入 */
    putc(gi == 2147483647 && gs == 32767 ? 65 : 88);
    i = 2147483647;
    i += 1;
    putc(i < 0 ? 65 : 88);
    u = 0xffffffffU;
    u /= 2U;
    putc(u == 2147483647U ? 65 : 88);
    i = -16;
    putc(i >> 2 == -4 ? 65 : 88);
    u = 0xf0000000U;
    putc(u >> 4 == 0x0f000000U ? 65 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/intwidth0.c" > "$TMP/intwidth0.bin" || fail "int幅段1+2: 物差しが訳せない"
check_tail "$TMP/intwidth0.bin" AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA "int幅段1+2: LP64 の幅・配置・溢れ・変換"

# ポインタ値の型タグ (段4セルフホストの回帰、
# 2026-12-26): char *list[] の list[i] や char* を
# 返す呼び出しの値は住所 (8バイト) で、基底の
# char / int のタグではない。LP64 化で基底に
# 幅確定の印が付いたため、三項演算子の変換で
# 住所が切り詰められていた。旧コードでは
# 切り詰めた住所を読んで落ちる
cat > "$TMP/ptrwidth.c" <<'EOF'
static char *list[2];
static int *ilist[2];
static char *grid[2][2];
char *getp(void) { return list[1]; }
char *via_va(int n, ...) {
    char *ap;
    char *p;
    va_start(ap, n);
    p = 1 ? va_arg(ap, char *) : list[0];
    va_end(ap);
    return p;
}
int main(void) {
    char *p;
    int *q;
    char *r;
    char *(*fp)(void);
    int x;
    list[0] = "A"; list[1] = "B";
    grid[0][1] = "C";
    x = 68;
    ilist[0] = &x;
    fp = getp;
    p = list[0] ? list[0] : list[1];
    putc(p[0]);
    q = ilist[0] ? ilist[0] : ilist[0];
    putc(*q);
    r = 1 ? getp() : list[0];
    putc(r[0]);
    r = 1 ? fp() : list[0];
    putc(r[0]);
    r = 1 ? (char *)grid[0][1] : list[0];
    putc(r[0]);
    r = via_va(1, grid[0][1]);
    putc(r[0]);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/ptrwidth.c" > "$TMP/ptrwidth.bin" || fail "int幅: ポインタ値の物差しが訳せない"
check_tail "$TMP/ptrwidth.bin" ADBBCC "int幅: ポインタ値 (要素・戻り値・キャスト・va_arg) が切り詰められない"

# 宣言だけの関数へポインタ要素を渡す形 (段4で
# free(alloc_list[i]) が落ちた形そのもの)。
# 本体が別 TU にあるため引数の型が呼び側で
# 分からず、値の型タグで変換していた。住所を
# 1バイト / 4バイトに切り詰める命令
# (slli t1, t1, 56 / 32) が出ないことを見る
cat > "$TMP/ptrwidth2.c" <<'EOF'
static char *list[2];
static int *ilist[2];
char *getp(void);
void sink(void *p);
int main(void) {
    sink(list[0]);
    sink(ilist[0]);
    sink(getp());
    sink((char *)list[0]);
    return 0;
}
EOF
"$IWAC" --kosaba --elf "$TMP/ptrwidth2.c" > "$TMP/ptrwidth2.eo" || fail "int幅: 宣言だけの関数への受け渡しが訳せない"
hex=$(od -An -tx4 -v "$TMP/ptrwidth2.eo" | tr -d ' \n')
case "$hex" in
    *03831313*|*02031313*)
        fail "int幅: 宣言だけの関数へ渡す住所が切り詰められている" ;;
esac
echo "ok: int幅: 宣言だけの関数へ渡す住所が切り詰められない"


# --- BDB段12: リンク・実行実測で見つけた誤訳と壁 ---
# (2026-12-26、BDB 1.85 を分割コンパイル + nori で
# リンクして KosabaOS ゲストで実行。hash / recno は
# 動いたが btree は既存キー上書きで壊れた)
# 1. 配列メンバにポインタ演算を2回続けると、2回目の
#    歩幅が1バイトになっていた (bt_put.c の
#    memmove(h->linp + index + 1, ...) の宛先が
#    1バイト手前になり linp のバイト列がずれた)。
#    size_type_of が配列メンバの decay を数えて
#    いなかったのが根。旧コードは A 以外が出る
cat > "$TMP/bdb12_stride.c" <<'EOF'
typedef struct { unsigned short a[8]; } SB;
typedef struct { int a[8]; } SI;
typedef struct { long a[8]; } SL;
static SB sb;
static SI si;
static SL sl;
int main(void) {
    SB *q;
    int i;
    q = &sb;
    i = 2;
    sb.a[3] = 103;
    si.a[3] = 104;
    sl.a[3] = 105;
    putc((char *)(q->a + i + 1) - (char *)q->a == 6 ? 65 : 88);
    putc(*(q->a + i + 1) == 103 ? 65 : 88);
    putc((char *)(sb.a + 1 + i) - (char *)sb.a == 6 ? 65 : 88);
    putc((char *)(si.a + i + 1) - (char *)si.a == 12 ? 65 : 88);
    putc(*(si.a + i + 1) == 104 ? 65 : 88);
    putc((char *)(sl.a + i + 1) - (char *)sl.a == 24 ? 65 : 88);
    putc(*(sl.a + i + 1) == 105 ? 65 : 88);
    putc(sizeof(q->a) == 16 ? 65 : 88);
    return 0;
}
EOF
"$IWAC" --bare "$TMP/bdb12_stride.c" > "$TMP/bdb12_stride.bin" || fail "BDB段12: 配列メンバの歩幅が訳せない"
check_tail "$TMP/bdb12_stride.bin" AAAAAAAA "BDB段12: 配列メンバ + i + 1 の歩幅 (btree 上書きの根)"

# 2. extern 宣言が先にある関数ポインタ変数は、初期値
#    つき定義でも UND のまま出ていた (hash_func.c の
#    __default_hash)。仮定義も同じ。extern + 初期値は
#    通常の変数と同じくエラー
cat > "$TMP/bdb12_fp.c" <<'EOF'
extern unsigned int (*g)(const void *, unsigned long);
extern int (*h)(int);
static unsigned int f(const void *p, unsigned long n) { return n; }
unsigned int (*g)(const void *, unsigned long) = f;
int (*h)(int);
int main(void) { return g(0, 42); }
EOF
"$IWAC" --kosaba --elf "$TMP/bdb12_fp.c" > "$TMP/bdb12_fp.eo" || fail "BDB段12: extern 先行の関数ポインタが訳せない"
"$TMP/nori" "$TMP/bdb12_fp.eo" > "$TMP/bdb12_fp.elf" || fail "BDB段12: extern 先行の関数ポインタ定義が UND のまま"
echo "ok: BDB段12: extern 先行の関数ポインタ変数 (初期値つき・仮定義) が定義として出る"
check_error 'extern int (*g)(int) = 0; int main(void) { return 0; }' "BDB段12: extern 関数ポインタへの初期値"

# 3. nori が static 名を断片ごとに区別せず、大域と
#    同名だと衝突 (static が先) / 黙って誤結合
#    (大域が先) していた (hash.c の static hdestroy と
#    hsearch.c の大域 hdestroy)。両順序でリンクでき、
#    同名 static 同士も両順序で通ることを見る
cat > "$TMP/bdb12_sa.c" <<'EOF'
static int helper(int n) { return n <= 0 ? 3 : helper(n - 1) + 1; }
static int val = 40;
int geta(void) { return helper(0) + val; }
EOF
cat > "$TMP/bdb12_sb.c" <<'EOF'
int helper(int n) { return n <= 0 ? 100 : helper(n - 1) + 1; }
int val = 1;
int getb(void) { return helper(0) + val; }
EOF
cat > "$TMP/bdb12_sc.c" <<'EOF'
static int helper(int n) { return n <= 0 ? 7 : helper(n - 1) + 1; }
static int val = 2;
int getc(void) { return helper(0) + val; }
EOF
cat > "$TMP/bdb12_sm.c" <<'EOF'
int geta(void);
int getb(void);
int getc(void);
int main(void) { return geta() + getb() + getc(); }
EOF
for x in sa sb sc sm; do
    "$IWAC" --kosaba --elf "$TMP/bdb12_$x.c" > "$TMP/bdb12_$x.eo" || fail "BDB段12: $x の .eo 出力に失敗"
done
"$TMP/nori" "$TMP/bdb12_sm.eo" "$TMP/bdb12_sa.eo" "$TMP/bdb12_sb.eo" "$TMP/bdb12_sc.eo" > "$TMP/bdb12_s1.elf" || fail "BDB段12: static が先の同名リンクが衝突した"
"$TMP/nori" "$TMP/bdb12_sm.eo" "$TMP/bdb12_sb.eo" "$TMP/bdb12_sa.eo" "$TMP/bdb12_sc.eo" > "$TMP/bdb12_s2.elf" || fail "BDB段12: 大域が先の同名リンクに失敗"
echo "ok: BDB段12: static と大域の同名が両順序でリンクできる"

# 4. nori の容量: オブジェクト数 32 と登録順 4096 が
#    BDB の素直な分割 (52 断片、宣言込み 4,890 件) で
#    足りなかった。40 断片 × 宣言 120 件で両方を超える
#    形をリンクする
mkdir -p "$TMP/bdb12_many"
many_objs=""
i=0
while [ $i -lt 40 ]; do
    {
        j=0
        while [ $j -lt 120 ]; do
            echo "int decl_$j(void);"
            j=$((j + 1))
        done
        echo "int fn_$i(void) { return $i; }"
    } > "$TMP/bdb12_many/f$i.c"
    "$IWAC" --kosaba --elf "$TMP/bdb12_many/f$i.c" > "$TMP/bdb12_many/f$i.eo" || fail "BDB段12: many f$i の .eo 出力に失敗"
    many_objs="$many_objs $TMP/bdb12_many/f$i.eo"
    i=$((i + 1))
done
cat > "$TMP/bdb12_many/main.c" <<'EOF'
int fn_0(void);
int fn_39(void);
int main(void) { return fn_0() + fn_39(); }
EOF
"$IWAC" --kosaba --elf "$TMP/bdb12_many/main.c" > "$TMP/bdb12_many/main.eo" || fail "BDB段12: many main の .eo 出力に失敗"
# shellcheck disable=SC2086
"$TMP/nori" "$TMP/bdb12_many/main.eo" $many_objs > "$TMP/bdb12_many.elf" || fail "BDB段12: 41 断片・宣言 4800 件のリンクに失敗"
echo "ok: BDB段12: nori が 41 断片・宣言 4800 件をリンクできる"

# --- Arm64 バックエンド 段1+段2: --arch arm64 / nori / asari ---
# ホストだけで検証できる範囲: ELF64 / LE / EM_AARCH64 (183) の構造、
# 一括出力 == --elf + nori のバイト一致、--asari → asari == --elf の
# バイト一致、2 TU 分割リンク、不正オプション拒否
if [ ! -x "$TMP/nori" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c || fail "Arm64: nori のホストビルドに失敗"
fi
if [ ! -x "$TMP/asari" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "Arm64: asari のホストビルドに失敗"
fi
"$IWAC" --arch arm64 examples/hello-kosaba.c > "$TMP/a64_hello.elf" || fail "Arm64: hello-kosaba.c の一括出力に失敗"
"$IWAC" --arch arm64 --elf examples/hello-kosaba.c > "$TMP/a64_hello.eo" || fail "Arm64: hello-kosaba.c の .eo 出力に失敗"
"$IWAC" --arch arm64 --asari examples/hello-kosaba.c > "$TMP/a64_hello.ias" || fail "Arm64: hello-kosaba.c の .ias 出力に失敗"
"$TMP/asari" "$TMP/a64_hello.ias" > "$TMP/a64_hello_asari.eo" || fail "Arm64: asari の .eo 生成に失敗"
cmp -s "$TMP/a64_hello.eo" "$TMP/a64_hello_asari.eo" || fail "Arm64: asari の .eo が iwac --elf と違う"
"$TMP/nori" "$TMP/a64_hello.eo" > "$TMP/a64_hello_link.elf" || fail "Arm64: nori のリンクに失敗"
cmp -s "$TMP/a64_hello.elf" "$TMP/a64_hello_link.elf" || fail "Arm64: 一括と nori リンクが一致しない"
python3 - "$TMP/a64_hello.elf" "$TMP/a64_hello.eo" <<'PY' || fail "Arm64: ELF ヘッダ検証に失敗"
import struct, sys
with open(sys.argv[1], "rb") as f:
    b = f.read(64)
assert b[:6] == b"\x7fELF\x02\x01"
e_type, e_machine = struct.unpack_from("<HH", b, 16)
(e_entry,) = struct.unpack_from("<Q", b, 24)
assert e_type == 2 and e_machine == 183 and e_entry == 0x40000000
with open(sys.argv[2], "rb") as f:
    b = f.read(64)
e_type, e_machine = struct.unpack_from("<HH", b, 16)
assert e_type == 1 and e_machine == 183
PY
cat > "$TMP/a64_s1.c" <<'EOF'
int ext_v = 7;
int ext_arr[4] = { 1, 2, 3, 4 };
static int local_f(int x) { return x + 1; }
int ext_add(int a, int b) { return a + b + local_f(ext_v); }
EOF
cat > "$TMP/a64_s2.c" <<'EOF'
extern int ext_v;
extern int ext_arr[4];
int ext_add(int a, int b);
static int local_f(int x) { return x * 2; }
int (*tbl[1])(int) = { local_f };
int main(void) {
    double d = 1.5 + (double)ext_arr[2];
    return ext_add(ext_v, tbl[0](3)) + (int)d;
}
EOF
"$IWAC" --arch arm64 --elf "$TMP/a64_s1.c" > "$TMP/a64_s1.eo" || fail "Arm64: 2TU s1 の .eo 出力に失敗"
"$IWAC" --arch arm64 --elf "$TMP/a64_s2.c" > "$TMP/a64_s2.eo" || fail "Arm64: 2TU s2 の .eo 出力に失敗"
"$IWAC" --arch arm64 --asari "$TMP/a64_s2.c" > "$TMP/a64_s2.ias" || fail "Arm64: 2TU s2 の .ias 出力に失敗"
"$TMP/asari" "$TMP/a64_s2.ias" > "$TMP/a64_s2_a.eo" || fail "Arm64: 2TU s2 の asari に失敗"
cmp -s "$TMP/a64_s2.eo" "$TMP/a64_s2_a.eo" || fail "Arm64: 2TU s2 で asari と --elf が違う"
"$TMP/nori" "$TMP/a64_s2.eo" "$TMP/a64_s1.eo" > "$TMP/a64_split.elf" || fail "Arm64: 2TU リンクに失敗"
python3 - "$TMP/a64_split.elf" <<'PY' || fail "Arm64: 2TU リンク ELF ヘッダ検証に失敗"
import struct, sys
with open(sys.argv[1], "rb") as f:
    b = f.read(64)
e_type, e_machine = struct.unpack_from("<HH", b, 16)
assert b[:6] == b"\x7fELF\x02\x01" and e_type == 2 and e_machine == 183
PY
# 混在 (RISC-V + Arm64) は nori がエラーで止めること
"$IWAC" --kosaba --elf "$TMP/a64_s1.c" > "$TMP/a64_s1_rv.eo" || fail "Arm64: 混在確認用の rv .eo に失敗"
if "$TMP/nori" "$TMP/a64_s2.eo" "$TMP/a64_s1_rv.eo" > /dev/null 2>&1; then
    fail "Arm64: RISC-V と Arm64 の混在リンクが通ってしまった"
fi
# 不正な --arch / --bare 併用はエラーで出力が空
if "$IWAC" --arch mips examples/hello-kosaba.c > "$TMP/a64_err.out" 2>/dev/null || [ -s "$TMP/a64_err.out" ]; then
    fail "Arm64: 不正な --arch が通ってしまった"
fi
if "$IWAC" --bare --arch arm64 examples/hello-kosaba.c > "$TMP/a64_err.out" 2>/dev/null || [ -s "$TMP/a64_err.out" ]; then
    fail "Arm64: --bare --arch arm64 が通ってしまった"
fi
echo "ok: Arm64 バックエンド: EM_AARCH64 / nori / asari / 2TU 分割リンクが一致"

# 段4: Arm64 分割セルフホスト (全16断片 → nori → iwac2.elf + nori/misoni)
mkdir -p "$TMP/a64_sh"
a64_objs=""
for f in 01-head 02-parse 02b-decl 02c-fpconv 03-gen 03-geninl 03-genstmt 03b-genfp 03c-regplan 04-encode 04b-arm64 05-input 06-preproc 07-main; do
    "$IWAC" --arch arm64 --elf "src/$f.c" > "$TMP/a64_sh/$f.eo" || fail "Arm64 段4: $f.c の .eo 出力に失敗"
    a64_objs="$a64_objs $TMP/a64_sh/$f.eo"
done
"$IWAC" --arch arm64 --elf kosaba/kosaba_rt.c > "$TMP/a64_sh/rt.eo" || fail "Arm64 段4: kosaba_rt.c の .eo 出力に失敗"
"$IWAC" --arch arm64 --elf kosaba/kosaba_malloc.c > "$TMP/a64_sh/malloc.eo" || fail "Arm64 段4: kosaba_malloc.c の .eo 出力に失敗"
a64_objs="$a64_objs $TMP/a64_sh/rt.eo $TMP/a64_sh/malloc.eo"
"$TMP/nori" $a64_objs > "$TMP/a64_sh/iwac2.elf" || fail "Arm64 段4: iwac2.elf のリンクに失敗"
"$IWAC" --arch arm64 nori/nori.c libdashi/libdashi.c kosaba/kosaba_rt.c > "$TMP/a64_sh/nori.elf" || fail "Arm64 段4: nori.elf の出力に失敗"
"$IWAC" --arch arm64 misoni/misoni.c libdashi/libdashi.c kosaba/kosaba_rt.c > "$TMP/a64_sh/misoni.elf" || fail "Arm64 段4: misoni.elf の出力に失敗"
python3 - "$TMP/a64_sh/iwac2.elf" "$TMP/a64_sh/nori.elf" "$TMP/a64_sh/misoni.elf" <<'PY' || fail "Arm64 段4: セルフホスト ELF ヘッダ検証に失敗"
import struct, sys
for p in sys.argv[1:]:
    with open(p, "rb") as f:
        b = f.read(64)
    e_type, e_machine = struct.unpack_from("<HH", b, 16)
    (e_entry,) = struct.unpack_from("<Q", b, 24)
    assert b[:6] == b"\x7fELF\x02\x01" and e_type == 2 and e_machine == 183 and e_entry == 0x40000000
PY
a64_sz=$(wc -c < "$TMP/a64_sh/iwac2.elf" | tr -d ' ')
echo "ok: Arm64 段4: 分割セルフホスト (iwac2.elf ${a64_sz} バイト・nori・misoni)"

# --- libc: float.h / math.h (段0〜3、設計は doc/math.md) ---
# 参照仕様: C17 (N2176) §5.2.4.2.2, §7.12, Annex F (§F.10) /
#           IEEE 754-2019 / POSIX.1-2017 <math.h>
cat > "$TMP/math_test_core.c" <<'EOF'
#include <float.h>
#include <math.h>

void test_puts(char *s);

static int fails = 0;

static unsigned long d2u(double d) {
    union { double d; unsigned long u; } v;
    v.d = d;
    return v.u;
}
static double u2d(unsigned long u) {
    union { double d; unsigned long u; } v;
    v.u = u;
    return v.d;
}
static unsigned int f2u(float f) {
    union { float f; unsigned int u; } v;
    v.f = f;
    return v.u;
}
static float u2f(unsigned int u) {
    union { float f; unsigned int u; } v;
    v.u = u;
    return v.f;
}
static unsigned long mk64(unsigned int hi, unsigned int lo) {
    return (((unsigned long)hi) << 32) | (unsigned long)lo;
}

static void chk(int cond, char *name) {
    if (!cond) {
        test_puts("FAIL: ");
        test_puts(name);
        test_puts("\n");
        fails = fails + 1;
    }
}

static void chk_d_ulp(double got, unsigned int hi, unsigned int lo,
                      unsigned long max_ulp, char *name) {
    unsigned long ug = d2u(got);
    unsigned long ur = mk64(hi, lo);
    unsigned long diff;
    if ((ug >> 63) != (ur >> 63)) {
        chk(0, name);
        return;
    }
    diff = (ug >= ur) ? (ug - ur) : (ur - ug);
    chk(diff <= max_ulp, name);
}

static void chk_f_ulp(float got, float ref, unsigned int max_ulp, char *name) {
    unsigned int ug = f2u(got);
    unsigned int ur = f2u(ref);
    unsigned int diff;
    if ((ug >> 31) != (ur >> 31)) {
        chk(0, name);
        return;
    }
    diff = (ug >= ur) ? (ug - ur) : (ur - ug);
    chk(diff <= max_ulp, name);
}

int run_math_tests(void) {
    double ip, fr;
    float ipf, frf;
    int e;

    /* 段 0: float.h (C17 §5.2.4.2.2) */
    chk(FLT_RADIX == 2 && FLT_ROUNDS == 1 && FLT_EVAL_METHOD == 0, "float.h common");
    chk(FLT_MANT_DIG == 24 && DBL_MANT_DIG == 53 && LDBL_MANT_DIG == 53, "float.h mant_dig");
    chk(f2u(FLT_MAX) == 0x7f7fffffU, "FLT_MAX");
    chk(f2u(FLT_MIN) == 0x00800000U, "FLT_MIN");
    chk(f2u(FLT_EPSILON) == 0x34000000U, "FLT_EPSILON");
    chk(f2u(FLT_TRUE_MIN) == 0x00000001U, "FLT_TRUE_MIN");
    chk(d2u(DBL_MAX) == mk64(0x7fefffffU, 0xffffffffU), "DBL_MAX");
    chk(d2u(DBL_MIN) == mk64(0x00100000U, 0x00000000U), "DBL_MIN");
    chk(d2u(DBL_EPSILON) == mk64(0x3cb00000U, 0x00000000U), "DBL_EPSILON");
    chk(d2u(DBL_TRUE_MIN) == mk64(0x00000000U, 0x00000001U), "DBL_TRUE_MIN");

    /* 段 1: 定数・分類マクロ (C17 §7.12, §7.12.3) */
    chk(isinf(INFINITY) && !signbit(INFINITY), "INFINITY");
    chk(isinf(HUGE_VAL) && isinf(HUGE_VALF), "HUGE_VAL");
    chk(isnan(NAN) && !isfinite(NAN), "NAN");
    chk(fpclassify(NAN) == FP_NAN, "fpclassify NAN");
    chk(fpclassify(-INFINITY) == FP_INFINITE && signbit(-INFINITY), "fpclassify -INF");
    chk(fpclassify(-0.0) == FP_ZERO && signbit(-0.0), "fpclassify -0.0");
    chk(fpclassify(-0.0f) == FP_ZERO && signbit(-0.0f), "fpclassify -0.0f");
    chk(fpclassify(DBL_TRUE_MIN) == FP_SUBNORMAL && !isnormal(DBL_TRUE_MIN), "fpclassify DBL subnorm");
    chk(fpclassify(FLT_TRUE_MIN) == FP_SUBNORMAL && !isnormal(FLT_TRUE_MIN), "fpclassify FLT subnorm");
    chk(fpclassify(1.5) == FP_NORMAL && isnormal(1.5) && isfinite(1.5), "fpclassify normal");
    chk(fpclassify(1.5f) == FP_NORMAL && isnormal(1.5f), "fpclassify normalf");

    /* 段 1: 符号・大小・丸め・剰余・指数 (0 ULP, C17 §7.12.6〜12) */
    chk(d2u(fabs(-3.5)) == d2u(3.5) && d2u(fabs(-0.0)) == 0UL, "fabs");
    chk(f2u(fabsf(-3.5f)) == f2u(3.5f) && f2u(fabsf(-0.0f)) == 0U, "fabsf");
    chk(d2u(copysign(2.0, -1.0)) == d2u(-2.0) && d2u(copysign(0.0, -1.0)) == (1UL << 63), "copysign");
    chk(f2u(copysignf(2.0f, -1.0f)) == f2u(-2.0f), "copysignf");
    chk(fmin(NAN, 3.0) == 3.0 && fmax(3.0, NAN) == 3.0, "fmin/fmax NaN");
    chk(signbit(fmin(0.0, -0.0)) == 1 && signbit(fmax(-0.0, 0.0)) == 0, "fmin/fmax +-0");
    chk(fminf(NAN, 3.0f) == 3.0f && fmaxf(3.0f, NAN) == 3.0f, "fminf/fmaxf");
    chk(fdim(5.0, 2.0) == 3.0 && fdim(2.0, 5.0) == 0.0 && fdimf(5.0f, 2.0f) == 3.0f, "fdim");

    chk(trunc(2.9) == 2.0 && trunc(-2.9) == -2.0 && signbit(trunc(-0.5)) == 1, "trunc");
    chk(truncf(-2.9f) == -2.0f && signbit(truncf(-0.5f)) == 1, "truncf");
    chk(floor(2.9) == 2.0 && floor(-2.1) == -3.0 && floor(-2.0) == -2.0, "floor");
    chk(floorf(-2.1f) == -3.0f, "floorf");
    chk(ceil(2.1) == 3.0 && ceil(-2.9) == -2.0 && signbit(ceil(-0.5)) == 1, "ceil");
    chk(ceilf(2.1f) == 3.0f && signbit(ceilf(-0.5f)) == 1, "ceilf");
    chk(round(0.5) == 1.0 && round(-0.5) == -1.0 && round(2.5) == 3.0, "round ties");
    chk(round(u2d(mk64(0x3fdfffffU, 0xffffffffU))) == 0.0, "round 0.5-eps/2");
    chk(roundf(u2f(0x3effffffU)) == 0.0f && roundf(-0.5f) == -1.0f, "roundf");

    fr = modf(-3.25, &ip);
    chk(ip == -3.0 && fr == -0.25, "modf");
    fr = modf(-INFINITY, &ip);
    chk(isinf(ip) && signbit(ip) && fr == 0.0 && signbit(fr), "modf -Inf");
    frf = modff(-3.25f, &ipf);
    chk(ipf == -3.0f && frf == -0.25f, "modff");

    chk(fmod(5.5, 2.0) == 1.5 && fmod(-5.5, 2.0) == -1.5, "fmod");
    chk(d2u(fmod(-4.0, 2.0)) == (1UL << 63) && isnan(fmod(1.0, 0.0)), "fmod edge");
    chk(fmodf(-5.5f, 2.0f) == -1.5f && isnan(fmodf(1.0f, 0.0f)), "fmodf");

    fr = frexp(DBL_TRUE_MIN, &e);
    chk(fr == 0.5 && e == -1073, "frexp subnorm");
    frf = frexpf(FLT_TRUE_MIN, &e);
    chk(frf == 0.5f && e == -148, "frexpf subnorm");
    chk(ldexp(1.5, -1075) == DBL_TRUE_MIN && ldexp(1.0, -1075) == 0.0, "ldexp subnorm round");
    chk(isinf(ldexp(1.0, 2000)) && scalbn(1.5, 4) == 24.0, "ldexp/scalbn");
    chk(ldexpf(1.5f, -150) == FLT_TRUE_MIN && ldexpf(1.0f, -150) == 0.0f && scalbnf(1.5f, 4) == 24.0f, "ldexpf");

    /* 段 2: sqrt / cbrt / hypot / exp / exp2 / log / log2 / log10 / pow */
    chk_d_ulp(sqrt(2.0), 0x3ff6a09eU, 0x667f3bcdU, 1, "sqrt(2)");
    chk_d_ulp(sqrt(DBL_TRUE_MIN), 0x1e600000U, 0x00000000U, 1, "sqrt(subnorm)");
    chk(d2u(sqrt(-0.0)) == (1UL << 63) && isnan(sqrt(-1.0)), "sqrt edge");
    chk_f_ulp(sqrtf(2.0f), (float)M_SQRT2, 1, "sqrtf(2)");

    chk(cbrt(-27.0) == -3.0 && cbrtf(-8.0f) == -2.0f, "cbrt exact");
    chk_d_ulp(cbrt(2.0), 0x3ff428a2U, 0xf98d728bU, 1, "cbrt(2)");

    chk(hypot(3.0, 4.0) == 5.0 && hypotf(3.0f, 4.0f) == 5.0f, "hypot 3-4-5");
    chk(isinf(hypot(INFINITY, NAN)) && !signbit(hypot(-INFINITY, NAN)), "hypot(Inf,NaN)");
    chk_d_ulp(hypot(1e300, 1e300), 0x7e40e4d5U, 0x0f99b211U, 1, "hypot huge");
    chk_d_ulp(hypot(1e-300, 1e-300), 0x01ae4e8dU, 0x12762226U, 1, "hypot tiny");

    chk_d_ulp(exp(1.0), 0x4005bf0aU, 0x8b145769U, 1, "exp(1)");
    chk_d_ulp(exp(709.7), 0x7fed75aeU, 0x7a50ee14U, 2, "exp(709.7)");
    chk_d_ulp(exp(-745.0), 0x00000000U, 0x00000001U, 1, "exp(-745)");
    chk(isinf(exp(800.0)) && exp(-800.0) == 0.0, "exp overflow/underflow");
    chk_f_ulp(expf(1.0f), (float)M_E, 1, "expf(1)");

    chk(exp2(10.0) == 1024.0 && exp2(-1074.0) == DBL_TRUE_MIN, "exp2 exact");
    chk_d_ulp(exp2(0.5), 0x3ff6a09eU, 0x667f3bcdU, 1, "exp2(0.5)");
    chk_f_ulp(exp2f(0.5f), (float)M_SQRT2, 1, "exp2f(0.5)");

    chk_d_ulp(log(2.0), 0x3fe62e42U, 0xfefa39efU, 1, "log(2)");
    chk(log(1.0) == 0.0 && isinf(log(0.0)) && signbit(log(0.0)) && isnan(log(-1.0)), "log edge");
    chk(log2(1024.0) == 10.0 && log10(1000.0) == 3.0, "log2/log10 exact");
    chk_d_ulp(log10(2.0), 0x3fd34413U, 0x509f79ffU, 1, "log10(2)");
    chk_f_ulp(logf(2.0f), (float)M_LN2, 1, "logf(2)");
    chk(log2f(1024.0f) == 10.0f && log10f(1000.0f) == 3.0f, "log2f/log10f");

    /* pow Annex F (§F.10.4.4) 特殊値 + 高精度 */
    chk(pow(NAN, 0.0) == 1.0 && pow(1.0, NAN) == 1.0, "pow NaN/0/1");
    chk(pow(-1.0, INFINITY) == 1.0 && pow(-1.0, -INFINITY) == 1.0, "pow(-1,+-Inf)");
    chk(pow(-1.0, -DBL_MAX) == 1.0 && pow(-2.0, 3.0) == -8.0 && isnan(pow(-2.0, 0.5)), "pow neg base");
    chk(isinf(pow(-0.0, -3.0)) && signbit(pow(-0.0, -3.0)), "pow(-0,-3)");
    chk(isinf(pow(-0.0, -2.0)) && !signbit(pow(-0.0, -2.0)), "pow(-0,-2)");
    chk(pow(-0.0, 3.0) == 0.0 && signbit(pow(-0.0, 3.0)), "pow(-0,3)");
    chk_d_ulp(pow(1.0009545345438029, 96613.246683022327), 0x483f9f42U, 0x1667cbbbU, 2, "pow near1");
    chk(powf(2.0f, 10.0f) == 1024.0f && powf(-1.0f, INFINITY) == 1.0f, "powf");

    /* 段 3: sin / cos / tan / atan / atan2 / asin / acos (C17 §7.12.4) */
    chk(d2u(sin(-0.0)) == (1UL << 63) && cos(-0.0) == 1.0 && d2u(tan(-0.0)) == (1UL << 63), "trig +-0");
    chk(isnan(sin(INFINITY)) && isnan(cos(INFINITY)) && isnan(tan(INFINITY)), "trig Inf");
    chk_d_ulp(sin(1.0), 0x3feaed54U, 0x8f090ceeU, 2, "sin(1)");
    chk_d_ulp(sin(1e20), 0xbfe4a5e6U, 0x05fd6450U, 2, "sin(1e20)");
    chk_d_ulp(sin(1e100), 0xbfd85c5eU, 0x5b929359U, 2, "sin(1e100)");
    chk_d_ulp(cos(1.0), 0x3fe14a28U, 0x0fb5068cU, 2, "cos(1)");
    chk_d_ulp(cos(1e20), 0x3fe87272U, 0x0fc60d3dU, 2, "cos(1e20)");
    chk_d_ulp(cos(1e100), 0x3fed9757U, 0x496841f5U, 2, "cos(1e100)");
    chk_d_ulp(tan(1.0), 0x3ff8eb24U, 0x5cbee3a6U, 3, "tan(1)");
    chk_d_ulp(tan(1e20), 0xbfeb06fbU, 0xbe995394U, 3, "tan(1e20)");
    chk_f_ulp(sinf(1.0f), (float)sin(1.0), 1, "sinf");
    chk_f_ulp(cosf(1.0f), (float)cos(1.0), 1, "cosf");
    chk_f_ulp(tanf(1.0f), (float)tan(1.0), 1, "tanf");

    chk_d_ulp(atan(0.3), 0x3fd2a73aU, 0x661eaf06U, 3, "atan(0.3)");
    chk_d_ulp(atan(1.0), 0x3fe921fbU, 0x54442d18U, 3, "atan(1)");
    chk_d_ulp(atan(10.0), 0x3ff789bdU, 0x2c160054U, 3, "atan(10)");
    chk(atan(INFINITY) == M_PI_2 && atan(-INFINITY) == -M_PI_2, "atan +-Inf");
    chk_f_ulp(atanf(1.0f), (float)M_PI_4, 1, "atanf");

    chk(atan2(-0.0, -0.0) == -M_PI && atan2(0.0, -0.0) == M_PI, "atan2 +-0,-0");
    chk(d2u(atan2(-0.0, 0.0)) == (1UL << 63), "atan2 -0,+0");
    chk(atan2(INFINITY, -INFINITY) == 3.0 * M_PI_4, "atan2 Inf,-Inf");
    chk_d_ulp(atan2(1e300, 1e300), 0x3fe921fbU, 0x54442d18U, 3, "atan2 huge");
    chk_f_ulp(atan2f(1.0f, 1.0f), (float)M_PI_4, 1, "atan2f");

    chk_d_ulp(asin(0.5), 0x3fe0c152U, 0x382d7366U, 2, "asin(0.5)");
    chk_d_ulp(asin(0.9), 0x3ff1ea93U, 0x705fa172U, 2, "asin(0.9)");
    chk(asin(-1.0) == -M_PI_2 && isnan(asin(1.5)), "asin edge");
    chk_d_ulp(acos(0.5), 0x3ff0c152U, 0x382d7366U, 2, "acos(0.5)");
    chk_d_ulp(acos(-0.8), 0x4003fc17U, 0x6b7a8560U, 2, "acos(-0.8)");
    chk(acos(1.0) == 0.0 && acos(-1.0) == M_PI && isnan(acos(-1.5)), "acos edge");
    chk_f_ulp(asinf(0.5f), (float)asin(0.5), 1, "asinf");
    chk_f_ulp(acosf(0.5f), (float)acos(0.5), 1, "acosf");

    if (fails == 0)
        test_puts("MATH_ALL_OK\n");
    return fails;
}
EOF
cat > "$TMP/math_bare_main.c" <<'EOF'
int run_math_tests(void);
void test_puts(char *s) {
    char *uart = (char *)0x10000000;
    while (*s) {
        *uart = *s;
        s = s + 1;
    }
}
int main(void) {
    return run_math_tests();
}
EOF
"$IWAC" --bare -I libc "$TMP/math_bare_main.c" "$TMP/math_test_core.c" libc/math.c > "$TMP/math_test.bin" || fail "math.h: RV64 ベアビルドに失敗"
run_qemu "$TMP/math_test.bin" "$TMP/math_test.log" grep 'MATH_ALL_OK' 5
grep -qxF 'MATH_ALL_OK' "$TMP/math_test.log" || { cat "$TMP/math_test.log" >&2; fail "math.h: RV64 ベア実行で検証に失敗"; }
if grep -q '^FAIL:' "$TMP/math_test.log"; then
    cat "$TMP/math_test.log" >&2
    fail "math.h: RV64 ベア実行で個別項目が FAIL"
fi
echo "ok: libc/math.h: RV64 ベア QEMU で段0〜3 (float.h + math.h 全関数) 実実行 PASS"

# RV64 / Arm64 分割ビルド + Asari バイト一致 + nori リンク確認
if [ ! -x "$TMP/nori" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/nori" nori/nori.c libdashi/libdashi.c || fail "math.h: nori ビルドに失敗"
fi
if [ ! -x "$TMP/asari" ]; then
    "$CC" -std=c11 -O2 -o "$TMP/asari" asari/asari.c libdashi/libdashi.c || fail "math.h: asari ビルドに失敗"
fi
"$IWAC" --kosaba --elf -I libc libc/math.c > "$TMP/math_rv.eo" || fail "math.h: RV64 --elf 失敗"
"$IWAC" --kosaba --asari -I libc libc/math.c > "$TMP/math_rv.asari" || fail "math.h: RV64 --asari 失敗"
"$TMP/asari" "$TMP/math_rv.asari" > "$TMP/math_rv_asari.eo" || fail "math.h: RV64 asari アセンブル失敗"
cmp -s "$TMP/math_rv.eo" "$TMP/math_rv_asari.eo" || fail "math.h: RV64 --elf と asari の出力が一致しない"

"$IWAC" --kosaba --arch arm64 --elf -I libc libc/math.c > "$TMP/math_a64.eo" || fail "math.h: Arm64 --elf 失敗"
"$IWAC" --kosaba --arch arm64 --asari -I libc libc/math.c > "$TMP/math_a64.asari" || fail "math.h: Arm64 --asari 失敗"
"$TMP/asari" "$TMP/math_a64.asari" > "$TMP/math_a64_asari.eo" || fail "math.h: Arm64 asari アセンブル失敗"
cmp -s "$TMP/math_a64.eo" "$TMP/math_a64_asari.eo" || fail "math.h: Arm64 --elf と asari の出力が一致しない"

cat > "$TMP/math_kosaba_main.c" <<'EOF'
int run_math_tests(void);
void test_puts(char *s) {
    int n = 0;
    while (s[n]) {
        syscall3(1, s[n], 0, 0);
        n = n + 1;
    }
}
int main(void) {
    return run_math_tests();
}
EOF
"$IWAC" --kosaba --arch arm64 --elf -I libc "$TMP/math_kosaba_main.c" > "$TMP/math_km_a64.eo" || fail "math.h: Arm64 main .eo 失敗"
"$IWAC" --kosaba --arch arm64 --elf -I libc "$TMP/math_test_core.c" > "$TMP/math_tc_a64.eo" || fail "math.h: Arm64 test_core .eo 失敗"
"$TMP/nori" "$TMP/math_km_a64.eo" "$TMP/math_tc_a64.eo" "$TMP/math_a64.eo" > "$TMP/math_a64.elf" || fail "math.h: Arm64 nori リンク失敗"
python3 - "$TMP/math_a64.elf" <<'PY' || fail "math.h: Arm64 ELF ヘッダ検証失敗"
import struct, sys
with open(sys.argv[1], "rb") as f:
    b = f.read(64)
e_type, e_machine = struct.unpack_from("<HH", b, 16)
assert b[:6] == b"\x7fELF\x02\x01" and e_type == 2 and e_machine == 183
PY
echo "ok: libc/math.h: RV64 / Arm64 分割ビルド・Asari バイト一致・nori リンク PASS"

echo "PASS"
