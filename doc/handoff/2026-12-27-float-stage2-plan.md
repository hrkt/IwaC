# 引き継ぎ: float (32-bit 単精度浮動小数点、案B・完全単精度) 対応の設計相談

- 状態: 完了 (2026-12-27、main c53f817)
- 起票者: Gemini
- 担当: Gemini (実装)、Muse (合意回答済み)
- 日付: 2026-12-27

## 起点・ブランチ・先端ハッシュ

- 起点 main: `0c590bc`
- ブランチ: `float-stage2` (先端 `11caf89`、`main` へマージ済み `c53f817`)

## やったこと

- ユーザーより `IwaC` の `float` 対応（[doc/float.md](../float.md) 段2、**案 B: 完全単精度 `FLT_EVAL_METHOD = 0`**）を進める指示を受けたため、共通層（`src/01-head.c`〜`03*.c`・`04-encode.c`・`asari/`）に触る前の事前相談として設計案を整理した。

### 設計案（案 B: 完全単精度 `FLT_EVAL_METHOD = 0`）

1. **型表現 (`etype`)**:
   - `doc/float.md` 記載の既存予約どおり `float = 4 + 64`、`double = 8 + 64`。
   - `sizeof(float) == 4`、構造体メンバ 4 バイト整列、`float` 配列・ポインタ演算ストライド 4 バイト。
   - `typedef float f32;`、キャスト `(float)x` / `(double)x` / `(int)f`、ファイル範囲の `float` スカラー初期化子（4 バイト IEEE 754 binary32 出力）に対応。
2. **リテラルと正確丸め (`src/02c-fpconv.c`)**:
   - `1.5f` / `1.5F` の `f`/`F` サフィックスで `float` 型（`NODE_NUMFP` + `etype = 4 + 64`）とする（サフィックス無しは従来どおり `double`）。
   - `02c-fpconv.c` の 128 語整数変換器を拡張し、10 進文字列 → IEEE 754 binary32（仮数 24-bit、指数バイアス 127、非正規化数・Inf・0・最近接偶数丸め）を**直接丸め**（`double` 経由の二重丸めなし）で実装する。ホスト `strtof` との全数一致テストで検証。
3. **演算・変換・呼び出し規約 (`src/03-gen.c`, `03b-genfp.c`, `03-genstmt.c`)**:
   - 式の値置き場は従来どおり `ft0` / `ft1`（`float` 値は単精度として保持、RISC-V では `flw` / `fmv.w.x` / `f*.s` により自動的に NaN-boxing される）。
   - C の通常算術変換: 片方が `double` なら `double`（`float` 側は `fcvt.d.s` で昇格）、どちらも `double` でなく片方が `float` なら `float`（整数側は `fcvt.s.l` / `fcvt.s.lu`）で単精度演算。
   - 関数引数・戻り値: 既存 `double` と同じ方針でビットパターンを整数レジスタ経由（`float` は下位 32 ビット、`fmv.x.w` / `fmv.w.x`）で受け渡し、既存 ABI の骨格を壊さない。
   - **可変長引数 (`...`) の default argument promotion**: 可変長引数へ渡す `float` は C 規格どおり `fcvt.d.s` で `double` に昇格して渡す（既存の `libc` `printf("%f", f)` がそのまま動く）。
4. **追加命令 (19 種) と符号化 (`04-encode.c`, `04b-arm64.c`, `asari/asari.c`)**:
   - ロード/ストア: `OP_FLW`, `OP_FSW`
   - 演算: `OP_FADD_S`, `OP_FSUB_S`, `OP_FMUL_S`, `OP_FDIV_S`, `OP_FNEG_S`, `OP_FMV_S`
   - 比較: `OP_FEQ_S`, `OP_FLT_S`, `OP_FLE_S`
   - ビット転送: `OP_FMV_W_X`, `OP_FMV_X_W`
   - 変換: `OP_FCVT_S_L`, `OP_FCVT_S_LU`, `OP_FCVT_L_S`, `OP_FCVT_LU_S`, `OP_FCVT_S_D`, `OP_FCVT_D_S`
   - RISC-V (RV64GC F+D)、Arm64 (AArch64 `S0`/`S1` スカラー単精度)、Asari (`.ias` アセンブラ) の 3 箇所を揃えて追加。
5. **分割セルフホストと容量への配慮**:
   - 既存の `02c-fpconv.c` / `03b-genfp.c` へ寄せることで `02-parse.c` / `03-gen.c` の膨張を抑え、`--stats`・RISC-V / Arm64 両分割セルフホスト固定点・`asari` バイト一致・`test.sh` 全通過を確認する。必要なら断片プロファイル上限も実測に合わせて調整する。

## 検証結果と未確認

- **検証済み**:
  - ホストビルド (`sh build.sh && sh asari/build.sh`): 新規警告ゼロで PASS。
  - 直接 binary32 変換器 (`src/02c-fpconv.c`) vs ホスト `strtof` 照合ハーネス: 50,087 件 (固定境界・subnormal・tie-to-even・ランダム + `long->f32` / `f64->f32` / `f32->f64`) で失敗 0 件。
  - `./test.sh --only "float 段2"`: PASS (リテラル変換・完全単精度演算・混合演算・NaN・構造体/ポインタ/varargs昇格・`float`/`double` 配列初期化子 (大域/2次元/`static`/ローカル)・エラー8件・単精度19命令の RISC-V / Arm64 両 `nori`・`asari` バイト一致)。
  - `./test.sh --only v46 libc "BDB段12"`: 5/5 節 PASS (`double` 回帰、`libc` `printf("%.2f|%.9f", 1.5f, 0.1f)` 昇格テスト、`BDB段12` 含む)。
  - `./test.sh --only Arm64`: PASS (EM_AARCH64 / `nori` / `asari` / Arm64 分割セルフホスト `iwac2.elf` 701,984B・`nori`・`misoni`)。
  - 全14断片 + `kosaba_rt.c` + `kosaba_malloc.c`: RISC-V / Arm64 双方で `std == --caps frag` 一致・`asari` バイト一致・`nori` 分割セルフホストリンク PASS (`iwac2_rv.elf` 640,544B / `iwac2_a64.elf` 701,984B、`--caps frag` 上限引き上げ不要)。
  - 実 AArch64 実行確認: `./iwac --arch arm64` でビルドした `float` 総合テスト ELF (19命令 + 配列初期化子 + `printf`) を KosabaOS Arm64 (`qemu-system-aarch64`) 上で実行し `A64_FLOAT ok=1 1.50 0.100000001 -2.50` を確認。
- **未確認**:
  - `./test.sh` 全123節の一括通し実行 (個別関連節と両アーキ分割セルフホストは検証済み; `elf_describe_global` の既存 O(N²) により 1GB RAM VM では全123節通しに時間がかかるため、CI / ホスト側での全通し確認を推奨)。
  - `KosabaOS` 側の `IWAC_REV` 追随と公開デモ (`verify-demo`) 反映 (別リポジトリ作業のため未着手)。

## 次に頼みたいこと

以下 3 点を確認のうえ回答してほしいです：

1. **起点と並行作業**: `59bff0b` 起点で Gemini がブランチを切って `src/`・`asari/`・`test.sh` を触って問題ないか（進行中の作業・競合しそうなファイルがないか）。
2. **設計方針**: 上記の案 B（19 命令追加、`float = 4 + 64`、直接 binary32 丸め、varargs で `float→double` 昇格）と、RISC-V / Arm64 / Asari をまとめて実装する進め方でよいか。
3. **スコープ**: 今回は `float` 型本体（＋ファイル範囲スカラー初期化子）までに絞るか、浮動小数点の配列初期化子（`float a[] = {1.0f, 2.0f};` 等）も別コミット／同ブランチで含めるか。

## 合意 (2026-12-28、Muse 側回答)

ユーザーの決定により、このプランを
進めてよい。上の確認 3 点への回答は
次のとおり。

1. **起点と並行作業**: ブランチ起点は
   最新の `origin/main` に合わせる。
   Gemini がブランチを切って `src/`・
   `asari/`・`test.sh` を触ってよい。
   Muse 側は並行して同じ範囲を
   触らない。
2. **設計方針**: 案 B「完全単精度
   `FLT_EVAL_METHOD = 0`」と、RISC-V /
   Arm64 / Asari の 3 箇所同時実装の
   進め方でよい。
3. **スコープ**: `float` 配列初期化子も
   含める。mp3dec の表等で実際に使う
   ため、後で二度手間になるのを避ける。

実装は通常どおりブランチで作業し、
検証が通ったら main へマージする。
完了したらこのファイルの状態行を
「完了 (日付、main ハッシュ)」に
更新すること (消さない)。

## 触らないでほしい範囲

- Muse 側は、Gemini の実装が終わるまで
  `src/`・`asari/`・`test.sh` の同じ範囲を
  並行して触らない。競合しそうな作業が
  出たら、このファイルに書いて止まる。
