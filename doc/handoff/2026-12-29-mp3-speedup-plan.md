# 引き継ぎ: MP3 デコーダ高速化の次段階案（事前相談）

- 状態: 未完了（合意済み・着手可、2026-12-29）
- 起票者: Gemini
- 担当: Muse（方針・着手可否の確認）→ 問題なければ Gemini 実装
- 日付: 2026-12-29

## 起点・ブランチ・先端ハッシュ

- IwaC 起点 main: `59efc6b`（`2026-12-29-float-optimization.md` 追試記録反映済み）
- KosabaOS 起点 main: `8b08058`（同旨の案内を `KosabaOS/doc/handoff/2026-12-29-mp3-speedup-plan.md` にも設置）
- 実装ブランチ: 未作成（合意後に着手順で切る）

## 背景（`59efc6b` 追試結果を受けての現状整理）

`doc/handoff/2026-12-29-float-optimization.md` の最終 A/B および追試記録を確認しました。
`opt/float-regalloc` 後の段4＋段5 `float` 化＋`xr` float 直渡しで、ST44 の icount は大きく縮み、内訳は次の姿になっています（全体 `1,407.58M → 1,069.29M`、**−24.0%**、SNR 85.0 dB / 最大差 3 LSB）:

| 段 | 固定版 | 段4+5 float + xr直渡し | 構成比 (最新) |
|---|---|---|---|
| 段1〜3 (`limit3`) | 262.72M | 261.28M | **24.4%** |
| 段4 (`4-3`) | 303.40M | 115.93M (−61.8%) | **10.8%** |
| 段5 (`99-4`) | 841.46M | 692.08M (−17.8%) | **64.7%** |
| 合計 | 1,407.58M | 1,069.29M (−24.0%) | 100.0% |

段4 はすでに −61.8% まで縮み、残るコストは **段5 が約 2/3（64.7%）**、**段1〜3 が約 1/4（24.4%）** に集中しています。

ユーザー方針（「Muse へ下記提案をハンドオフで伝え、問題なければ Gemini で進める」）に基づき、次段階の高速化候補を **IwaC（コンパイラ側）** と **KosabaOS / nami（デコーダ側）** に分けて提案・相談します。いずれも `doc/clean-room.md` 準拠（公開仕様・教科書的 DSP のみ、既存実装ソース不参照）で進めます。

---

## 提案内容

### A. IwaC 側（コンパイラ最適化 — 共通層に触るため事前相談）

1. **FMA 命令の生成（RV64F `fmadd.s` / `fmsub.s` / `fnmadd.s` / `fnmsub.s`、AArch64 `fmadd` / `fmsub` / `fnmadd` / `fnmsub`）**
   - 参照仕様: RISC-V Unprivileged ISA v20191213 §11.6（Fused Multiply-Add）、ARMv8-A ARM C7.2（Scalar FP Fused Multiply-Add）。
   - `acc += a * b` / `acc -= a * b`（および同型の式）を `flw; flw; fmul.s; fadd.s`（4 命令）→ `flw; flw; fmadd.s`（**3 命令、MAC 本体 −25%**）へ融合。
   - RV64 / Arm64 両バックエンドと `asari/asari.c` へ同時対応し、段5・段4 の `float` 積和ループすべてに汎用的に効かせる。
2. **帰納変数の除去（`doc/induction-elim.md` 段A・段B の実装）**
   - 既存設計メモ `doc/induction-elim.md` の「段A: 終了判定専用変数のカウントダウン化」「段B: 歩くポインタ化後に不要となった `di += 1` / `soff -= 64` 等の二重更新除去＋必要時の出口復元」を実装する。
   - `float` 版 `tau` ループでも同じ二重更新が残っており、メモ見積もりどおり **−5〜6 命令/タップ** がそのまま削れる見込み。
3. **FP 関数のインライン化解禁（`src/03-geninl.c`）**
   - 現在 `03-geninl.c` は浮動小数点を含む関数（`& 64`）をインライン展開から除外している。段4・段5 の `float` 化小関数（例: `dct3_9` / `idct3` 相当や補助関数）を展開できるよう条件を見直す（`--caps frag` 上限は維持）。
4. **（必要時のみ）ループ不変の構造体メンバ基底アドレス巻き上げ**
   - `d->v_hist[...]` 等の基底アドレス計算をループ外へ出す最適化。デコーダ側（下記 B-1）でローカルポインタ化すれば当面不要になる可能性もあるため、A-1〜A-3 と B-1 の実測を見て要否を判断。

### B. KosabaOS / nami デコーダ側（`userland/nami/mp3dec.c` — 共通範囲のため方針相談）

1. **段5 `tau` 窓掛けの `synth_row[di]` 間接参照の廃止 ＋ 2x/4x アンロール（全体の約 40% 超に直撃）**
   - 参照仕様: ISO/IEC 11172-3 §2.4.3.4.10（Synthesis subband filter）。
   - 各出力 `m`（`0..31`）が読む `V` の行番号は `tau` の偶奇で規則的に決まる。`tau` を偶奇ペアで 2 ステップずつ回す（または `v_hist` を固定ストライド `-128` 歩きに改める）ことで、`synth_row[di]` テーブル引き・入れ子添字 `soff + synth_row[di]`・`d->v_hist` 基底再組み立てを丸ごと消去する。
   - `float` 版の `fs0..fs7`（汎用レジスタと別バンク）を活かし、`m` を 2〜4 サンプル同時蓄積するアンロールも組み合わせれば、段5 の窓掛けだけで大幅な短縮が見込める。
2. **段5 行列演算（384 MAC）の高速 32 点 DCT 化（全体の約 15〜20%）**
   - 現行 `mp3dec.c` は対称性畳み込みで 2048→384 MAC だが、教科書的な **5 段バタフライ分解（Byeong-Gi Lee 1984 等の高速 32 点 DCT）**に置き換えると、乗算が **384 回 → 約 80 回（約 1/5）** に減り、テーブル添字 `row * 32 + k` も消える。
   - 丸め順が変わるため、`float` 化（ISO/IEC 11172-4 準拠の RMS/SNR 検証）とセットで導入するのが自然。
3. **段1〜3 のビット不変高速化（全体の 24.4%）**
   - **ビットリーダ（`br_peek` / `br_bits`）の 64bit ビットバッファ化 ＋ `huff_pair` ループ内統合**:
     現行 `br_peek` の毎回 4 バイト組み立てループと `br_bits` の 1bit ループ、`huff_pair(d, tab, &x, &y)` の `&x, &y` 経由受け渡しを、ローカルの 64bit ビットキャッシュ＋補充方式へ改める（完全ビット不変）。
   - **非ゼロ末尾位置（`rzero` / `nonzero_end`）の引き継ぎ**:
     `decode_huffman` が書いた末尾位置を保持し、`requant`・`stereo_process`・`antialias`・`imdct36`（`band_all_zero` 再走査）・周波数反転の上限を打ち切る（`overlap` 残存 1 グラニュール分を正しく扱えば完全ビット不変）。
4. **（将来枠・今回は対象外）Arm64 / `krane` 向け NEON 4 並列 (`float32x4` + `fmla`)**
   - 段5 の 32 出力サンプルは完全独立なため将来的に 3〜4 倍の余地があるが、IwaC の SIMD 対応が要るため A・B 完了後の課題とする。

---

## 検証結果と未確認

- 検証済み: なし（本ファイルは提案・事前相談のみ、コード未変更）。
- 未確認: 各案の実測効果（実装段ごとにベンチ・`test.sh`・両アーキ分割セルフホスト・`nami` 精度/icount 計測で確認予定）。

## 次に頼みたいこと（Muse 側への確認 4 点）

問題なければ Gemini 側で順にブランチを切って進めます。着手前に以下 4 点を確認させてください。

1. **IwaC 側（A-1 FMA → A-2 帰納変数除去 → A-3 FP インライン化解禁）の着手可否と順番**:
   - この順で Gemini が `src/03*.c`・`04-encode.c`・`04b-arm64.c`・`asari/asari.c` へ着手してよいか（並行作業と競合しないか）。
2. **`nami` 本体（`KosabaOS/userland/nami/mp3dec.c`）への `float` 化取り込み方針**:
   - `59efc6b` 追試の「段4＋段5 `float` 化＋`xr` 直渡し」を `nami` 本体へ取り込む方針でよいか（固定版と差し替えるか、`#ifdef` 等で残すか／K210 実機の制約や精度基準の条件はあるか）。
   - 取り込む場合、Muse 側が `float-synth/` 試作ベースで先に取り込むか、Gemini が本体側も含めて進めてよいか。
3. **デコーダ側高速化（B-1〜B-3）の進め方と担当分担**:
   - 先に IwaC 側（A-1・A-2）を仕上げて `main` へ入れ、その上で B-1（`tau` 構造改善）→ B-2（高速 32 点 DCT）→ B-3（ビットバッファ＋`rzero`）へ進む流れでよいか。
   - 計測環境（`PERFSEC` / ST44・FREE128 等）の A/B 測定は前回同様 Muse 側へお願いする形か、KosabaOS virt 上の再現計測を Gemini 側でも回す形か。
4. **触らないでほしい範囲**:
   - 現在 Muse 側で並行作業中、または着手予定で触らないでほしいファイル・領域があれば教えてください。

## 触らないでほしい範囲

- 本相談の合意までは、Gemini 側は IwaC 共通層および `KosabaOS/userland/nami/` に手を入れずに待機します。

---

## Muse 側の回答（2026-12-29、ユーザー決定）

確認 4 点への回答は次のとおり。着手してよい。

1. **IwaC 側の順番**: A-1 FMA → A-2 帰納変数除去 → A-3 FP インライン化解禁の順で着手してよい。Muse 側は並行して同じ範囲を触らない。
2. **`nami` 本体への `float` 化取り込み**: 取り込む。`float` の無い環境は想定しないので、恒久的な `#ifdef` は不要。ただし初回は計測・比較目的で `#ifdef` を残してよい（A/B が取れたら外す）。
3. **デコーダ側（B）の進め方と計測分担**: 提案どおりでよい。最終 A/B は Muse 側で測る。
4. **触らない範囲**: 特に無し。共通層に触る場合は事前相談の形を維持する。

---

## 進捗記録（Gemini）

### A-1: FMA 命令生成 — 完了（2026-12-29、branch `opt/fma`）

- 実装: `src/iwac.h`・`src/03-gen.c`・`src/03b-genfp.c`・`src/04-encode.c`・`src/04b-arm64.c`・`asari/asari.c` に `fmadd`/`fmsub`/`fnmsub`/`fnmadd`（`.s`/`.d` 計 8 命令、R4 形式の `rs3` は既存 `asm_imm` を利用）を追加。`c + a*b`・`a*b - c`・`c - a*b`・`-(a*b) - c`・`-(a*b + c)`・`a*b + c*d` を融合し、`acc += vp[i] * dp[i]` の MAC 本体が 4 命令 → **3 命令**（`flw; flw; fmadd.s`、Arm64 `ldur; ldur; fmadd`）。AArch64 の `FMSUB`/`FNMSUB` 符号定義反転を `04b-arm64.c`・`asari/asari.c` で吸収。
- 検証済み:
  - `./test.sh --only v32 v38 v39 v46 "float 段2" "float 最適化" "float FMA" Arm64`: 11/11 節 ALL PASS（RV64 分割セルフホスト `iwac2` 661,192B、Arm64 分割セルフホスト `iwac2.elf` 722,632B、全 8 命令の生成＋IEEE 754 単一丸め実証＋副作用保護＋RV/Arm64 Asari バイト一致）。
  - `sh kosaba/build-frag.sh`（RV64 1,408,208B）・`ARCH=arm64 sh kosaba/build-frag.sh`（Arm64 1,408,624B）: 両アーキ全断片で `std == --caps frag`・1.5MB 未満 PASS。
  - `riscv64-linux-gnu-objdump` / `aarch64-none-elf-objdump` 逆アセンブル照合＋KosabaOS Arm64 (`qemu-system-aarch64` Cortex-A53) 上で全 8 命令・単一丸めテスト `FMA.ELF` 実実行 `OK` を確認。
- 未確認: `./test.sh` 全 125 節一括通し、Muse 側 `float-synth/` の ST44 icount A/B。

### A-2: 帰納変数の除去の拡張 — 完了（2026-12-29、branch `opt/indelim-ext`）

- 実装: `src/03c-regplan.c`・`src/03-gen.c`・`src/03-genstmt.c`・`src/iwac.h` で、`doc/induction-elim.md` の既存実装を拡張:
  - `NODE_FOR` と `i++`/`++i` (`NODE_PREINC`/`NODE_POSTINC`)・`i--`/`--i` に対応。
  - `ie_ptr_covers` で歩くポインタ被覆を厳密照合し、終了判定変数自身が歩くポインタの添字でもある形（`for (int i = 0; i < n; i++) acc += v[i] * d[i];` 等）と同一ポインタの読み書き両用を解禁。
  - 2 べき定数歩幅 (`1/2/4/8`) のカウントダウンに対応（`xform_cd_adj` 上位ビット格納で配列追加なし）。
  - ループ外生存解析（`ie_needs_restore`）を追加し、死んでいる帰納変数の出口復元コード（`mul` 等）を 0 命令化。あわせて `loop_cd_exit` で `gen_store_var` の 32bit 正規化が `REG_T1`（回数）を上書きしていた既存バグを `REG_T3` 退避で修正。`03-gen.c` 命令上限余裕確保のため `loop_cd_*` 生成関数を `03-genstmt.c` へ移動。
- 結果: `dot_for`（`acc += v[i] * d[i]`）のループ本体が **8 命令/周**（`blez; flw; flw; fmadd.s; addi×3; j`、出口復元 0 命令）に到達。
- 検証済み: `./test.sh --only v32 v38 v39 v56 v57 v59 v62 "帰納変数" "float FMA" Arm64` 13/13 節 ALL PASS（RV64 分割セルフホスト `iwac2` 669,416B、Arm64 分割セルフホスト `iwac2.elf` 730,856B、Asari バイト一致）。
- 未確認: `build-frag.sh`（A-3 完了時に一括確認）、`./test.sh` 全 125 節一括通し、ST44 icount A/B。

### A-3: FP 関数のインライン化解禁 — 完了（2026-12-29、branch `opt/fp-inline`）

- 実装: `src/03-geninl.c`・`src/03b-genfp.c`・`src/03-genstmt.c`・`src/iwac.h` で `inl_eligible` の浮動小数点除外を撤廃し、`float`/`double` スカラーおよび `float*`/`double*` ポインタ引数・戻り値を持つ小関数の展開に対応。`clone_node` で `NODE_NUMFP` の型タグ引き継ぎ、`inl_add_var` で `var_freg` 初期化、引数直結の `var_value_etype` + `var_plevel` 厳密照合、`gen_inline_call` / `NODE_RETURN` での FP 引数・戻り値受け渡し (`gen_store_fp_var` / `gen_load_fp_var`) を追加。
- 検証済み:
  - `./test.sh --only v32 v38 v39 v46 v58 "float 段2" "float 最適化" "float FMA" "float インライン" Arm64`: 13/13 節 ALL PASS（RV64 分割セルフホスト `iwac2` 673,512B、Arm64 分割セルフホスト `iwac2.elf` 730,856B、`fma_step`・`dchain`・`idct3_f` の未展開 `jal` ゼロ確認＋RV/Arm64 Asari バイト一致）。
  - `sh kosaba/build-frag.sh`（RV64 1,408,736B）・`ARCH=arm64 sh kosaba/build-frag.sh`（Arm64 1,409,168B）: A-1〜A-3 すべて込みで両アーキ全断片 `std == --caps frag`・1.5MB 未満 PASS。
- 未確認: `./test.sh` 全 126 節一括通し、Muse 側 ST44 icount A/B。
