# 引き継ぎ: MP3 デコーダ高速化の次段階案（事前相談）

- 状態: 完了（2026-12-29、KosabaOS main fb3c172 へマージ済み。
  IWAC_REV d7c90f2 追随、シナリオ AC 期待 FNV 更新、
  全89シナリオ 83 PASS / 既知 FAIL H・AO・AP。
  K210 実機サイクルは未確認）
- 起票者: Gemini
- 担当: Gemini（A-1〜A-4・B-0〜B-3 実装完了）→ Muse（ST44/FREE128 `PERFSEC` A/B 計測・`KosabaOS` マージ/`IWAC_REV`・シナリオ AC 期待 FNV 更新）
- 日付: 2026-12-29

## 起点・ブランチ・先端ハッシュ

- IwaC 起点 main: `59efc6b` → 実装済み `main`: `14cea44`（A-1 `1335950` / A-2 `5a949ef` / A-3 `50ed620` / A-4 `14cea44`）
- KosabaOS 起点 main: `3d360ef` → 実装ブランチ `opt/nami-mp3-speedup`:
  - Commit 1 `b292c4d`: B-3 のみ（ビット不変高速化）
  - Commit 2 `8420413`: B-0＋B-1＋B-2（段3〜5 `float` 化＋Lee 高速 32 点 DCT＋ミラーリング 16 タップ FMA 窓掛け＋`check-align.py`）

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

### A-4（追加）: 定数添字のポインタ/ローカル配列アドレス畳み込み — 完了（2026-12-29、`14cea44`）

- 実装: `nami` の `synth_win32` 逆アセンブル確認で `vp0[96] * dp[1]` が 11 命令（`li; slli; mv; add; flw` × 2 + `fmadd.s`）になっていたため、`src/03-genstmt.c` の `gen_elem_addr` で `NODE_PINDEX` (`p[定数]`) とローカル配列 `NODE_INDEX` (`a[定数]`) のバイトオフセットが `[-2048, 2047]` のとき `addi t2, base, off` 1 命令へ畳む最適化を追加（既存の `emit_fload_from_elem` により `flw`/`ldr` 即値オフセットへ吸収され、RV64 / AArch64 ともに **11 命令/タップ → 3 命令/タップ** を達成）。
- 検証済み:
  - `./test.sh --only v32 v38 v39 v46 v57 "float 最適化" "float FMA" Arm64`: 11/11 節 ALL PASS（RV64 分割セルフホスト `iwac2` 669,416B、Arm64 分割セルフホスト `iwac2.elf` 730,856B、RV/Arm64 Asari バイト一致）。
  - `sh kosaba/build-frag.sh`（RV64 1,408,736B）・`ARCH=arm64 sh kosaba/build-frag.sh`（Arm64 1,409,168B）: 両アーキ全断片 `std == --caps frag`・1.5MB 未満 PASS。
- 未確認: `./test.sh` 全 126 節一括通し。

### B-0〜B-3: KosabaOS `userland/nami/` MP3 デコーダ高速化 — 実装完了（2026-12-29、`KosabaOS` branch `opt/nami-mp3-speedup`）

Muse 側での 3 段階 A/B（`3d360ef` 基準 vs `b292c4d` B-3 のみ vs `8420413` 全適用）が取りやすいよう、2 コミットに分けて `origin/opt/nami-mp3-speedup` へ push しました。

- **Commit 1 `b292c4d`（B-3: 段1〜3 ビット不変高速化）**:
  - `decode_huffman` の 64bit MSB ビットバッファ化・O(1) `br_bits`/`br_bit`・`huff_pair` 展開、および `rzero[4]` / `ovl_nz[2]` 追跡（エイリアス低減の隣バンド波及 `aa_n + 1` も考慮）。
- **Commit 2 `8420413`（B-0＋B-1＋B-2: 段3〜5 `float` 化＋高速 32 点 DCT＋16 タップ FMA 窓掛け）**:
  - `imdcttab.c` / `dcttab.c` を ISO/IEC 11172-3・Lee (1984) 由来の単精度 `float` 配列へ移行（`synth_cos_q30[2048]`・`synth_row[512]` 廃止、`check-align.py` を `synth_d_f`・`aa_cs_f`・`cbrt_q24`・`g_mp3 base` 検査へ更新）。
  - `dct32_to_v`: Byeong-Gi Lee (1984) 5 段バタフライ 32 点 DCT-II（乗算 384 → 80 回）。
  - `synth_win32`: 2ch ミラーリング `v_hist[4096]` による折り返しなし 16 タップアンロール窓掛け（`synth_granule` から分離して全ポインタと `0.5f`/`0.0f` をレジスタ保持）。IwaC `14cea44` により RV64 (`flw; flw; fmadd.s`)・AArch64 (`ldr; ldur; fmadd`) ともに **3 命令/タップ × 16 = 48 命令** で生成。
- **検証済み（Gemini 側、クリーンルーム合成 MP3 使用）**:
  - ホスト `gcc -O2` 差分検証（6 系統: 24f ステレオ、40f モノラル、40f フルバンド LR / MS / IS / MS+IS、全ブロック種・非ゼロ SF・`linbits`・リングバッファ 45 周折り返し）:
    - B-3 (`b292c4d`): 全 6 系統で基準固定版と **100% ビット完全一致**。
    - 全適用 (`8420413`): 全 6 系統で **SNR 89.62〜95.06 dB**（128kbps ステレオ 92.11 dB / 最大差 2 LSB、フルバンド 320kbps MS 90.32 dB / 最大差 7 LSB、`|diff|<=16` 100.000%）。
  - `IWAC_DIR=/home/opc/dev/IwaC sh userland/nami/build-nami.sh`: `nami.elf`（105,117B）ビルド・`check-align.py` 全項目 `alignment ok` PASS。
  - AArch64 実実行（`iwac --arch arm64` + `nori` → KosabaOS Arm64 `qemu-system-aarch64 -cpu cortex-a53` 上で `run /mnt/sd/NAMI.ELF /mnt/sd/TEST.MP3`）: 正常完走 (`nami: 44100 Hz stereo (mp3)` → `nami: done`)、出力 FNV `49b17a2fac132853`（55,296 サンプル）が RV64FD 実測と **全ビット完全一致**。
  - RV64 QEMU (`-icount shift=0,align=off`) 速度比較（基準 `3d360ef` vs `b292c4d` vs `8420413`、IwaC `14cea44` ビルド）:
    - 128kbps 合成ステレオ（240f = 6.27 秒相当）: `11.101s` → B-3 `3.726s` (**−66.4%**) → 全適用 `1.131s` (**−89.8% / 9.82×**)
    - 320kbps フルバンド MS（全 32 サブバンド・560/576 ビン稼働、120f）: `4.008s` → B-3 `2.700s` (**−32.6%**) → 全適用 `1.504s` (**−62.5% / 2.66×**)
- **未確認（Muse 側へ引き継ぎ）**:
  - 実素材（ST44 / FREE128 等）の `PERFSEC` 精密 icount A/B（`3d360ef` vs `b292c4d` vs `8420413`）と SNR 確認。
  - K210 実機サイクル計測（実時間再生の余裕度確認）。
  - `KosabaOS` 側の `IWAC_REV` 追随、`tests/host/test.sh` シナリオ AC の `st44.mp3` 期待 FNV 更新、`opt/nami-mp3-speedup` の `main` マージおよび `verify-demo`・全シナリオ確認。
  - `IwaC` `./test.sh` 全 126 節一括通し。

### 最終 A/B 実素材計測（Muse、2026-12-29）

実素材 ST44（`st44_128j.mp3`、186 フレーム）と FREE128（`free128.mp3`、10,135 フレーム）で、
基準 `3d360ef` vs B-3 のみ `b292c4d` vs 全適用 `8420413` の 3 段階を測った。
条件: IwaC `a35e1bd`（A-1〜A-4 入り）で 3 版とも同じ iwac / nori でビルドした
`PERFSEC`（`stage_limit` 3 / 4 / 99 の 3 パス、`g_tpad[8]`、`check-align.py` 全版 PASS）、
virt QEMU `-icount shift=1`、ST44 各 2 回平均・FREE128 各 1 回（同一セッション）。
試作とログは `~/workspace/ikesu-scratch/mp3-speedup-ab/`（`run_ab.py`、`perfsec_ab.log`）。

ST44（instret、M 単位）:

| 版 | 段1〜3 | 段4 | 段5 | 合計 | 合計比 |
|---|---|---|---|---|---|
| 基準 | 271.21 | 314.49 | 841.47 | 1,427.17 | — |
| B-3 のみ | 145.73 (−46.3%) | 264.39 (−15.9%) | 841.47 (−0.0%) | 1,251.58 | **−12.3%** |
| 全適用 | 133.63 (−50.7%) | 57.39 (−81.8%) | 277.03 (−67.1%) | 468.05 | **−67.2%（3.05×）** |

FREE128（instret、M 単位）:

| 版 | 段1〜3 | 段4 | 段5 | 合計 | 合計比 |
|---|---|---|---|---|---|
| 基準 | 30,471.91 | 25,870.83 | 45,853.24 | 102,195.98 | — |
| B-3 のみ | 22,532.34 (−26.1%) | 23,509.19 (−9.1%) | 45,853.21 (−0.0%) | 91,894.75 | **−10.1%** |
| 全適用 | 21,786.65 (−28.5%) | 4,004.48 (−84.5%) | 15,103.54 (−67.1%) | 40,894.67 | **−60.0%（2.50×）** |

正しさ（ホスト gcc -O2 で全フレーム PCM を基準版と比較）:

- B-3 のみ: ST44 / FREE128 とも **ビット完全一致**（guest FNV も基準と一致:
  ST44 `51ab40e14209143c`、FREE128 `d30ca40585efe205`）。
- 全適用: ST44 SNR **85.04 dB**・最大差 3 LSB、FREE128 SNR **75.24 dB**・最大差 4 LSB。
  どちらも `|diff|<=16` が 100.000%。FREE128 の SNR が ST44 より低いのは
  信号レベル（静かな区間の割合）の差とみられ、最大差は同水準。
  guest FNV: ST44 `b1e339e7a1726ec4`、FREE128 `7356ac3e02240175`。

残る未確認: K210 実機サイクル、`KosabaOS` 側の `IWAC_REV` 追随・シナリオ AC の
期待 FNV 更新・`opt/nami-mp3-speedup` の main マージと verify-demo・全シナリオ確認、
IwaC `./test.sh` 全 126 節一括通し。マージ可否は測定結果を見て別途判断する。
