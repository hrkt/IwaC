# リリースノート

iwac と libc は同じバージョン番号で進める。
正本は `VERSION`。番号を上げるときはここに
節を足し、`src/07-main.c` の表示と
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

## 0.1.0 (2026-12-18)

最初のバージョン番号。ここまでの到達点:

- C サブセットコンパイラ iwac
  (RISC-V 64、既定出力は KosabaOS 用 ELF、
  `--bare` で生バイナリ、`--asari` / `--elf`
  でオブジェクト出力)
- 最適化: LICM、強さの低減、レジスタ割り当て
  拡張、式評価の行き先指定
- 標準名 libc: printf 一族、FILE 入出力、
  malloc 一族、dirent、fts (遅延構築)
- OpenBSD ユーティリティの移植:
  wc、cat、head、tail、ls (本体は元の形)
- 関数マクロと単純な #if
