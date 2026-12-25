# リリースノート

iwac 本体のリリースノート。libc は別に
`libc/CHANGELOG.md` で進める。正本は
`VERSION`。番号を上げるときはここに節を
足し、`src/07-main.c` の表示も一緒に変える
(test.sh が一致を確認する)。

## 0.2.0 (2026-12-26)

LP64 化 (設計は doc/int-width-design.md)。
互換は取らず一気に変えた:

- 型の幅: char 1 / short 2 / int 4 /
  long・long long 8 バイト、enum 4 バイト。
  long と long long は型として区別する。
  plain char は現行ターゲット RISC-V の
  ABI どおり符号なし (signed char と区別)
- 整数昇格と通常の算術変換、リテラルの型、
  キャストの切り詰め、構造体の詰め、
  引数・戻り値の正規化 (渡す側で符号拡張 /
  ゼロ拡張) を LP64 の形にした
- signed char の読み (lb) を追加し、
  Asari の命令名表の上限も直した
- 容量: 断片 TU のノード数が 12,883 に
  なり cap_nodes を 13,312 へ。int と
  long の署名が区別されるようになり
  wc の TU の署名が 143 になったため
  std の cap_sigs を 256 へ。nori の
  断片プロファイルも edata 96 /
  名前プール 14,336 へ

## 0.1.0 (2026-12-18)

最初のバージョン番号。ここまでの到達点:

- C サブセットコンパイラ iwac
  (RISC-V 64、既定出力は KosabaOS 用 ELF、
  `--bare` で生バイナリ、`--asari` / `--elf`
  でオブジェクト出力)
- 最適化: LICM、強さの低減、レジスタ割り当て
  拡張、式評価の行き先指定
- 関数マクロと単純な #if
