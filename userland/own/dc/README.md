# dc -- 逆ポーランド式の多倍長電卓

主成果物は libc の核 (`libc/bignum.h` /
`libc/bignum.c` と `libc/decnum.h` /
`libc/decnum.c`、man bignum / decnum) で、
このコマンドは核の利用者であり副産物。
薄く保ち、厚い機能は自作で追いかけない。
bc は段1で、同じ10進小数層の利用者として
足す。

名前は素の `dc` を使う。名前の約束
(素の名前=本物の移植、k*=自作別実装、
ni*=Nish組み込み) の例外で、理由は言語互換で
相互運用できる自作であること。fgrep、gzip、
diff、patch、tar の前例に倣う。

## ビルド

KosabaOS 向け ELF:

```
./iwac --caps big -I libc \
  userland/own/dc/dc.c \
  libc/bignum.c libc/decnum.c \
  libc/stdio.c libc/fmt_float.c \
  libc/string.c libc/stdlib.c libc/ctype.c \
  libc/malloc.c libc/file.c libc/kosaba_io.c \
  > dc.elf
```

リンクする libc の並びは、構造体メンバの
合計上限 (iwac) に当たらないよう、必要な
ものだけに絞ってある。`ctype.c` は
`isdigit` 等のために要る。

## 使い方

```
dc -e '2 3+p'
dc -e '10k 1 3/p'
echo '16i FF p' | dc
dc program.dc
```

コマンドの範囲、scale 規則、上限、割り切りは
man dc を参照。設計経緯は
`doc/bignum-inventory.md`。
