# リリースノート

iwac 本体のリリースノート。libc は別に
`libc/CHANGELOG.md` で進める。正本は
`VERSION`。番号を上げるときはここに節を
足し、`src/07-main.c` の表示も一緒に変える
(test.sh が一致を確認する)。
どのコマンドがいつ入ったかは
[`doc/command-history.md`](doc/command-history.md)
に一覧がある。

## 0.3.0 (2026-12-27)

Arm64 バックエンド段1〜段4
(branch `arch/arm64` /
`arch/arm64-stage3` /
`arch/arm64-stage4`):

- `--arch arm64` (既定 `riscv64`) で
  KosabaOS Arm64 用 ELF を出す。
  AArch64 エンコーダは別断片
  `src/04b-arm64.c` (断片は14個)。
  仕様の根拠は ARMv8-A Architecture
  Reference Manual / AAELF64
- nori が EM_AARCH64 と R_AARCH64_*
  再配置を受け、asari が `arch arm64`
  を受ける。一括出力と `--elf` + nori、
  `--asari` → asari と `--elf` は
  バイト一致する
- kosaba ランタイム (crt / syscall3) の
  Arm64 ABI (x8 / x0..x2 / `svc #0`) 対応
- 段3: kosaba/build-kosaba.sh の
  ARCH=arm64 対応。Arm64 版 iwac.elf
  だけ既定出力が arm64 になる
  (default_target_arch。ホスト版と
  RISC-V 版は既定 riscv64 のまま)。
  libc・素材の Arm64 ビルドと
  KosabaOS Arm64 上の動作を確認した
- 段4: Arm64 KosabaOS 上の
  セルフホスト固定点を確認した
  (iwac2.elf == iwac3.elf、
  685,192 バイト)。04b-arm64.c の
  .symtab 出力の計算量を解消
  (出力バイト不変)。misoni の
  上限 16 → 32 と --arch / --caps、
  build-frag 系の ARCH=arm64 対応
- iwac 0.3.0 (libc は据え置き
  0.24.0)。段4は同日完了のため
  番号は据え置き

float 段2: 単精度浮動小数点 (案B・完全単精度) と
浮動小数点配列初期化子 (branch `float-stage2`):

- `float` 型 (`etype = 4 + 64`、`sizeof(float) == 4`、
  4バイト整列) と `FLT_EVAL_METHOD = 0` の単精度演算・
  混合演算・比較・キャスト・ファイル範囲スカラー初期化子
- `f` / `F` 接尾辞付きリテラルの直接 IEEE 754 binary32
  丸め (`src/02c-fpconv.c`、二重丸めなし・整数演算のみ)
- 単精度 19 命令 (`flw` / `fsw` / `fadd.s`〜`fcvt.d.s`) を
  RISC-V (`src/04-encode.c`)・Arm64 (`src/04b-arm64.c`)・
  Asari (`asari/asari.c`) に追加
- 可変長引数 (`...`) での `float` → `double` 自動昇格
  (`libc` の `printf("%.2f", f)` に対応)
- `float` / `double` 配列初期化子 (大域・2次元・`static`
  ローカル・非 `static` ローカル) に対応
- `04-encode.c` / `asari/asari.c` の `.symtab` 出力の
  計算量を解消 (出力バイト不変) し、`03-geninl.c` の
  ノード予算を `9216 → 10240` へ調整 (branch
  `perf/riscv-symtab`)
- float 最適化 (branch `opt/float-regalloc`):
  - 直接 FP ロード (`gen_load_fp_leaf`)・スクラッチ FP
    `f0..f7` による保持レジスタと行き先指定 (`gen_fp_expr_dst`)
  - 整数とは別枠の callee-saved FP レジスタ割り当て
    (`var_freg` / `func_saved_fregs`、最大 8 本: RISC-V
    `fs0..fs7`、Arm64 は `arm_freg` / `a_freg` で `d8..d15`
    へ写像、64-bit `fsd`/`fld` 退避・復帰) と直接更新・
    要素ロードオフセット畳み込み
  - あわせて `float*` / `double*` ポインタ引数・戻り値の
    スカラー誤変換バグを修正
- float FMA 積和融合 (branch `opt/fma`):
  - RV64FD (`fmadd`/`fmsub`/`fnmsub`/`fnmadd` の `.s`/`.d` 計 8 命令、
    RISC-V Unprivileged ISA v20191213 §11.6/§12.5) および AArch64
    (`FMADD`/`FMSUB`/`FNMSUB`/`FNMADD`、ARMv8-A ARM C7.2、符号定義差を吸収)
    を `04-encode.c`・`04b-arm64.c`・`asari/asari.c` に追加
  - `03b-genfp.c` で `c + a*b` / `a*b - c` / `c - a*b` / `-(a*b) - c` 等を
    FMA へ融合 (`acc += vp[i] * dp[i]` を `flw; flw; fmadd.s` の 3 命令化)
- 帰納変数除去の拡張 (branch `opt/indelim-ext`、`doc/induction-elim.md`):
  - `for` ループ・`i++`/`++i` (`NODE_PREINC`/`NODE_POSTINC`)・歩くポインタで
    完全被覆された終了判定変数・2 べき定数歩幅 (`1/2/4/8`) に対応
  - ループ外で死んでいる帰納変数の出口復元を省き (`dot_for` を 8 命令/周、
    出口復元 0 命令へ圧縮)、`loop_cd_exit` で `gen_store_var` が `REG_T1`
    (回数) を上書きしていた既存バグを `REG_T3` 退避で修正
  - `03-gen.c` の命令上限余裕のため `loop_cd_*` 生成側を `03-genstmt.c` へ移動
- FP 関数のインライン化解禁 (branch `opt/fp-inline`):
  - `03-geninl.c` の浮動小数点除外を撤廃し、`float`/`double` スカラーおよび
    `float*`/`double*` ポインタ引数・戻り値を持つ小関数のインライン展開と
    入れ子展開・`NODE_NUMFP` 型タグ複製に対応 (`03b-genfp.c` / `03-genstmt.c`)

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
