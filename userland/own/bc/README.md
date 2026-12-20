# bc -- 多倍長電卓の言語

主成果物は libc の核 (`libc/bignum.h` /
`libc/bignum.c` と `libc/decnum.h` /
`libc/decnum.c`、man bignum / decnum) で、
このコマンドは核の利用者であり副産物。
薄く保ち、厚い機能は自作で追いかけない。
dc (段0) と同じ10進小数層の利用者である。

名前は素の `bc` を使う。名前の約束
(素の名前=本物の移植、k*=自作別実装、
ni*=Nish組み込み) の例外で、理由は言語互換で
相互運用できる自作であること。fgrep、gzip、
diff、patch、tar、dc の前例に倣う。

保持形式は AST (抽象構文木)。最上位の文は
1つずつ解析してすぐ実行し、関数定義だけ
AST を保持する。

`-l` 数学ライブラリ (s/c/a/l/e) は bc 言語で
書いた `bc.library` が正本で、コマンドは
同じ本文を埋め込んで読む。KosabaOS 同梱時は
`bc.library` を `/usr/share/bc.library` 等へ
置けるが、置かなくても `-l` は使える。
`j` (ベッセル関数) は段1では入れていない。

## ビルド

KosabaOS 向け ELF:

```
./iwac --caps big -I libc \
  userland/own/bc/bc.c \
  libc/bignum.c libc/decnum.c \
  libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/malloc.c libc/file.c libc/kosaba_io.c \
  > bc.elf
```

リンクする libc の並びは dc と同じで、
構造体メンバの合計上限 (iwac) に当たらない
よう必要なものだけに絞ってある。
大きなバッファはヒープに置き、局所変数に
大きな配列を持たない。

## 使い方

```
bc -e 'scale=2; 1/3'
bc -l -e 's(1); e(1)'
echo 'define f(n) { return (n*n) }; f(12)' | bc
bc program.bc
```

コマンドの範囲、scale 規則、上限、割り切りは
man bc を参照。設計経緯は
`doc/bignum-inventory.md`。テストは
`test/bc-host.py` (BC-01〜BC-11)。
