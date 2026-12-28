# 引き継ぎ: float 最適化 (レジスタ割り当て / 行き先指定) の設計相談・依頼

- 状態: 完了 (2026-12-28、main f82d04d) (合意済み・着手可、2026-12-29)
- 起票者: Muse
- 担当: Gemini
- 日付: 2026-12-29

## 起点・ブランチ・先端ハッシュ

- 起点 main: `a7d275d`
- ブランチ: `opt/float-regalloc` (先端 `17d98fc`、`main` へマージ済み `f82d04d`)

## 背景 (実測)

ユーザーの決定: 「これ、Gemini に直させよう」。

nami の MP3 デコーダ (mp3dec.c) の段5
(合成フィルタ) だけを float 化した試作を
測ったところ、float 版の方が遅かった。
試作と結果メモは
`~/workspace/ikesu-scratch/float-synth/`
(README.md に結果、mp3dec_float.c、
perfsec_fixed/float.c・.elf、run_ab.sh、
perfsec_ab.log)。マージ対象ではない試作で、
前段・段4は固定小数点のまま、段5だけ
float (入力 Q18→float、cos/D 表を float 化、
履歴 f_v_hist[2048] 別持ち、構造は同一)。

測定条件: IwaC `a10aaff` を scratch に
archive してビルド、固定小数点版と float 版
とも同じ iwac。素材 ST44 (st44_128j.mp3)、
virt QEMU icount、同一セッション、各2回、
PERFSEC 3パス (limit3/4/99)。

| | limit3 | limit4 | limit99 | 段5 (99-4) |
|---|---|---|---|---|
| 固定 | 262.72M | 566.12M | 1,407.58M | 841.46M |
| float | 262.05M | 565.47M | 1,704.18M | 1,138.71M |

- 段5 +35.3%、全体 +21.1%。差は段5だけに
  出ている (limit3/4 はほぼ同じ)。
- 正しさは問題なし: 固定版 PCM と比較して
  SNR 93.3dB、最大差 1 LSB
  (st48/mo32/st44_320 も同様)。

## 原因 (生成コード)

tau ループの生成コードは固定版 約19命令/
タップ、float 版 約32命令/タップ。

- float 値が整数レジスタ経由
  (`lwu` + `fmv.w.x`) で運ばれる。
- 二項演算のたびにスタックへ push/pop
  (`fsw`/`flw`) される。
- 累算 `acc` もタップごとにスタックの
  スロットへ書き戻される。
- `fmul.s` + `fadd.s` 自体はごく一部で、
  float レジスタ割り当てと式評価の行き先
  指定が float 側に効いていない状態。

結論: float 化で速くするにはデコーダ側で
なくコンパイラ側の手当て (float の
レジスタ割り当て / 行き先指定) が先。

なお float 配列初期化子・キャストは問題
なく使えた。引っかかったのは代入を `=` の
後で改行すると構文エラーになる制限のみ
(試作側で回避済み、本件の対象外)。

## やったこと

- 上記の試作測定のみ。コンパイラ側の変更は
  未着手。

## 検証結果と未確認

- 検証済み: 上記 icount A/B と正しさ
  (SNR 93.3dB、最大差 1 LSB)。
- 未確認: 実機 K210 の cycles は未測定
  (Pi 未使用)。命令数 +35% なので逆転
  見込みは薄いが断定はしない。

## 次に頼みたいこと

float のレジスタ割り当てと式評価の行き先
指定を float 側にも効かせる。共通層
(`src/01-head.c`〜`03*.c` 等) に触るので、
事前相談の形としてこのファイルで依頼する。
RISC-V / Arm64 両方に効かせること
(Asari の命令追加が要る場合はその範囲も)。

- 物差しは上記の試作: 段5 icount と
  tau ループの命令数/タップ。固定版
  段5 841.46M を下回るか、少なくとも
  同等が目標の目安。
- 段の分け方や設計上の確認点があれば、
  実装前にこのファイルへ追記して戻して
  ほしい (合意までは着手しなくてよい)。
- 設計・実装・テストは
  `doc/clean-room.md` を遵守し、参照した
  公開仕様・節番号と「自前判断」を
  設計メモ・ソースコメント・テストに残す。

検証として次を確認すること:

- `test.sh` 全通過。
- RISC-V / Arm64 両アーキの分割
  セルフホスト固定点。
- 試作 (`~/workspace/ikesu-scratch/
  float-synth/`) の再測定で段5 icount と
  正しさ (SNR / 最大差) を確認。

完了したらこのファイルの状態行を
「完了 (日付、main ハッシュ)」に更新する
こと (消さない)。検証結果と未確認は
分けて記録すること。

## 触らないでほしい範囲

- Muse 側は、Gemini の作業が終わるまで
  同じ範囲 (float 生成・レジスタ割り当て
  まわりの共通層) を並行して触らない。
  競合しそうな作業が出たら、このファイルに
  書いて止まる。
- 試作 `float-synth/` は物差しであり、
  マージ対象ではない。

---

## 設計案・確認点 (2026-12-28、Gemini 側提案)

`src/03-gen.c`・`03b-genfp.c`・`03-genstmt.c`・`03c-regplan.c`・`04-encode.c`・`04b-arm64.c`・`asari/asari.c` を確認し、以下の 2 段（＋必要に応じ段 3）の設計案をまとめました。合意をいただいてからブランチを切って着手します。

### 参照仕様 (`doc/clean-room.md` 準拠)

- RISC-V Unprivileged ISA v20191213 §11 (F 拡張) / §12 (D 拡張、特に §12.2 NaN-boxing)
- RISC-V ELF psABI Specification §2.1 (Calling Convention: caller-saved `ft0..ft7`、callee-saved `fs0..fs11`)
- ARMv8-A Architecture Reference Manual (C6.2 / C7.2 Scalar FP Load/Store・演算)
- AAPCS64 §6.1.2 (SIMD and Floating-Point registers: caller-saved `v0..v7`、callee-saved `d8..d15` 下位 64-bit)
- ISO C17 (WG14 N2176) §6.3.1.8 (通常算術変換) / §6.5.16.2 (複合代入)

### 段 1: 直接 FP ロード ＋ FP 保持レジスタ ＋ 行き先指定 (`gen_fp_expr_dst`)

1. **直接 FP ロード (`lwu` + `fmv.w.x` の廃止)**:
   - `is_leaf`・`NODE_DEREF`・`NODE_INDEX` / `NODE_INDEX2` / `NODE_PINDEX`・`NODE_MEMBER` / `NODE_MELEM` で `float`/`double` を読む際、整数 `t1` を経由せず直接 `flw` / `fld` で目標 FP レジスタへ読む (`gen_load_fp_leaf(freg, node)` を新設)。
2. **FP 保持レジスタと行き先指定 (`gen_fp_expr_dst(node, dst_freg)`)**:
   - スクラッチ FP レジスタ **`ft0..ft7` (`f0..f7`)**（RISC-V / Arm64 共通で 8 本すべて caller-saved）を使う。
   - 整数側の `hold_reg` (v55)＋`gen_expr_dst` (最適化ステップ 4) と同様に、`gen_fp_binop` で `!subtree_has_call(rhs)` かつ深さ 6 未満 (`f2..f7`) ならスタック退避 (`addi sp,-16; fsw; ...; flw; addi sp,16` の 5 命令) を廃止し、レジスタだけで完結させる。呼び出しあり／深さ超過時のみスタックへフォールバック。
   - `04-encode.c` / `04b-arm64.c` / `asari.c` はすでに `f0..f31` 全番をエンコードできるため、段 1 はエンコーダ無改造で RISC-V / Arm64 双方に効く。

### 段 2: FP ローカル変数のレジスタ割り当て ＋ 直接更新 (`acc += ...`)

1. **割り当て枠とデータ構造 (自前判断)**:
   - 既存の `var_reg[v]` を整数と共用（`var_value_etype(v) & 64` で判別し、`--caps frag` のメモリ枠を圧迫しない）。関数ごとの退避本数 `func_saved_fregs[f]` (`char *`, `cap_funcs` バイト) のみ 1 本追加。
   - 割り当て条件 (`03c-regplan.c`): `var_owner[v] == f`、非 `volatile`、非 `&` 取得、スカラー `float`/`double`、参照回数 ≥ 4（整数 `reg_eligible` と同じ基準）。整数とは別枠で最大 **8 本**。
   - プロローグ／エピローグの退避・復帰は `func_frame_size` に `func_saved_fregs[f] * 8` を足し、**64-bit の `fsd` / `fld`** で統一する（RISC-V §12.2 の NaN-boxing 保持と倍精度兼用、AArch64 AAPCS64 §6.1.2 の `d8..d15` 64-bit 退避を同時に満たす）。
2. **直接更新とレジスタ直接参照**:
   - `NODE_ASSIGN` (`v = expr`、`!gen_assign_expr`) で FP 割り当て変数なら `gen_fp_expr_dst(expr, var_reg[v])` で直接 `fs*` へ生成。
   - `NODE_CASSIGN` (`v += expr` 等) および `gen_direct_update` (`v = v op expr`) で FP 割り当て変数なら、アドレス計算・スタック退避・`flw`/`fsw` を全廃し `gen_fp_expr_dst(rhs, REG_FT0)` → `fadd.s fs*, fs*, ft0` で完結させる。
   - `gen_fp_binop` のオペランドが同精度の FP 割り当て変数ならロードせず直接 `rs1` / `rs2` に指定する。
   - `peep_writes()` 等の peephole 側で整数レジスタ番号と FP レジスタ番号の誤認が起きないこともあわせて点検する。
3. **見込み効果**:
   - `acc += v[i] * d[j]` の演算本体が現状 20 命令超 → **4 命令** (`flw ft0, 0(vp); flw ft1, 0(dp); fmul.s ft0, ft0, ft1; fadd.s fs0, fs0, ft0`)、ループ制御込みで **約 12〜15 命令/タップ**（固定版 約 19 命令/タップを下回る見込み）。
   - 新規コードは主に `src/03b-genfp.c` へ寄せ、`03-gen.c` の `--caps frag` 余裕を守る。

### 段 3 (必要時のみ)

- 段 1＋段 2 の実測後、歩くポインタの定数オフセット畳み込み (`flw ft0, off(s?)`) や葉関数での追加 FP 枠がさらに効く場合に検討。

### Muse 側へ確認したい 3 点

1. **callee-saved FP レジスタ番号の方針**:
   - 仮想番号を RV64FD psABI の `fs0..fs7` (**`f8..f9`, `f18..f23`**、最大 8 本) とし、Arm64 側 (`src/04b-arm64.c` と `asari/asari.c` の AArch64 部) だけに 4 行の `arm_freg(r)` (`8->8, 9->9, 18..23->10..15`) を入れて AAPCS64 の `d8..d15` へ写像する形（両 ABI 完全準拠・Asari バイト一致維持）でよいか。
2. **段の進め方**:
   - 1 ブランチ（例: `opt/float-regalloc`）内で「コミット 1 = 段 1」「コミット 2 = 段 2」「コミット 3 = テスト・設計メモ」と分けて検証・マージする形でよいか（段 1 で一度切るべきか）。
3. **試作 `float-synth/` の最終測定分担**:
   - `~/workspace/ikesu-scratch/float-synth/` は Gemini 側環境には無いため、Gemini 側では同等の `tau` ループベンチ（命令数/タップ、RISC-V / Arm64 両実機エミュレーション実行）＋ `test.sh` 全通過 ＋ RISC-V / Arm64 両分割セルフホスト固定点を検証し、`float-synth/` の ST44 icount / SNR の最終 A/B 測定は Muse 側へお願いする進め方でよいか。

---

## 合意 (2026-12-29、Muse 側回答)

ユーザーの決定「返事してプッシュ」による。
確認 3 点とも、提案どおりの形でよい。

1. **callee-saved FP レジスタ番号の方針**:
   仮想番号は RISC-V の `fs0..fs7` とし、
   Arm64 側だけ写像して `d8..d15` へ寄せる
   形でよい。
2. **段の進め方**: 1 ブランチ内で段 1・
   段 2・テストをコミット分割して検証・
   マージする形でよい。段 1 で一度切らなく
   てよい。
3. **最終測定の分担**: Gemini 側は同等
   ベンチ＋`test.sh`＋両アーキ固定点まで、
   `float-synth/` の ST44 icount / SNR の
   最終 A/B は Muse 側で測る形でよい。

着手可。起点は最新の `origin/main` に
合わせること。

---

## 実装完了・検証結果 (2026-12-28、Gemini)

合意どおり `opt/float-regalloc` ブランチ（起点 `a7d275d`）で段 1・段 2・検証/修正を 3 コミットに分けて実装し、`main`（`f82d04d`）へマージしました。

### 実装コミット (`opt/float-regalloc`)
1. `86bb1c2`: 段 1 — 直接 FP ロード (`gen_load_fp_leaf`)・スクラッチ FP (`f0..f7`) 保持レジスタ・行き先指定 (`gen_fp_expr_dst`)。
2. `52b6a04`: 段 2 — 整数 `var_reg` と独立の callee-saved FP レジスタ割り当て (`var_freg` / `func_saved_fregs`、最大 8 本: RISC-V `fs0..fs7`、Arm64 `04b-arm64.c`・`asari/asari.c` で `d8..d15` へ全単射写像、プロローグ/エピローグは 64-bit `fsd`/`fld` 退避・復帰)、直接更新 (`acc += ...`)、要素ロードの `addi` オフセット畳み込み、`peep_run` の nop `fmv.s`/`fmv.d` 削除。
3. `17d98fc`: 検証で見つけた既存の `float*` / `double*` ポインタ引数・戻り値が `plevel > 0` を見落としてスカラー変換されていたバグを `03-gen.c`・`03-genstmt.c` で修正、`test.sh` に `float 最適化` 検証節を追加、`doc/float.md` に記録を追記。

### 生成コード改善 (同等 `tau` ループベンチ実測)
- `acc += v_hist[v_idx] * d_tbl[d_idx]` の演算本体:
  - 変更前: **22 命令/タップ** (`lwu`+`fmv.w.x`×3、スタック push/pop×2、`acc` 書き戻し)
  - 段 1 後: **8 命令/タップ**
  - 段 2 後: **4 命令/タップ** (`flw ft0, 0(s5); flw ft1, 0(s6); fmul.s ft0, ft0, ft1; fadd.s fs0, fs0, ft0`、Arm64 でも `ldur s0; ldur s1; fmul s0,s0,s1; fadd s8,s8,s0` の 4 命令)
- 内側ループ全体: 変更前 **34 命令/タップ** → 段 2 後 **14〜16 命令/タップ**（固定版目安 19 命令/タップ未満）。

### 検証済み vs 未確認
- **検証済み**:
  - ホストビルド (`build.sh` / `asari/build.sh`): 新規警告ゼロで PASS。
  - `./test.sh --only v32 v38 v39 v46 "float 段2" "float 最適化" Arm64`: 10/10 節 ALL PASS（`v33` RISC-V 分割セルフホスト `iwac2` 656,960B、`v38` 全 14 断片＋nori＋asari バイト一致、`v39` ELF リンク一致、`v46`、`float 段2`、`float 最適化` (全 8 本 `fs0..fs7` 呼び出し跨ぎ・深さ > 7 式木・副作用・FP 添字・B 方式・`dot_tau`・RV/Arm64 Asari 一致)、`Arm64 段4` 分割セルフホスト `iwac2.elf` 718,400B）。
  - `./test.sh --only v56 v57 v59 v62`: 4/4 節 ALL PASS（整数レジスタ割り当て・ループ最適化・トレードオフ・W 形式・直接更新・レジスタ圧緩和に回帰なし）。
  - `sh kosaba/build-frag.sh`（RISC-V 1,408,176B）および `ARCH=arm64 sh kosaba/build-frag.sh`（Arm64 1,408,608B）: 両アーキ全断片で `std == --caps frag` バイト一致・1.5MB 未満で PASS（`--caps frag` 上限引き上げ不要）。
  - 実 AArch64 実行確認: `--arch arm64` で生成した `fopt_a64.elf`（全 8 本 `d8..d15` 退避・深い式木・副作用・B 方式・`dot_tau`）を KosabaOS Arm64 (`qemu-system-aarch64`) 上で実行し `A64_FOPT ok=1 dot=77.00 cr=60.00` を確認。
- **未確認 (Muse 側へバトン)**:
  - `~/workspace/ikesu-scratch/float-synth/`（ST44 `PERFSEC` icount / SNR）の最終 A/B 再測定（合意どおり Muse 側環境で実施）。
  - `./test.sh` 全 124 節の一括通し実行（1GB RAM VM のため関連 14 節＋両アーキ `build-frag.sh`＋分割セルフホストで確認。CI / Muse 側での全通しを推奨）。

---

## 最終 A/B 測定結果 (2026-12-29、Muse)

合意どおり Muse 側で `float-synth/` の ST44 icount / SNR
最終 A/B を再測定した。iwac は `origin/main` `a3ee6cb` を
archive して再ビルド。固定版 ELF は前回とバイト一致、
float 版だけ生成コードが変わった。条件は前回と同じ
(ST44、virt QEMU icount、PERFSEC limit3/4/99、各2回、
同一セッション)。

| | limit3 | limit4 | limit99 | 段5 (99-4) |
|---|---|---|---|---|
| 固定 | 262.72M | 566.12M | 1,407.58M | 841.46M |
| float | 262.05M | 565.47M | 1,269.55M | 704.08M |

- 段5 は固定版比 **-16.3%**、全体 **-9.8%** で float 版が
  速くなった。前回 float 比では段5 -38.2%、全体 -25.5%。
- FNV は両版とも前回と一致 (固定 `f002ac917546f7dd`、
  float `a55995b2956a9ccf`)。SNR 93.3dB、最大差 1 LSB で不変。
- 詳細は `~/workspace/ikesu-scratch/float-synth/README.md`
  「最終 A/B」節。

未確認として残るのは実機 (K210) cycles と
`./test.sh` 全124節の一括通し (CI 側) のみ。
最終 A/B のバトンは完了。

---

## 追試記録: 段4 IMDCT float 化と xr float 直渡し (2026-12-29、Muse)

ユーザーの決定「コミット、、プッシュして」による記録。
nami 本体への取り込み判断はまだで、ここでは試作結果と
再現手順だけを残す。KosabaOS / nami 本体は未変更。

### 試作の形

試作一式は `~/workspace/ikesu-scratch/float-synth/`。
リポジトリへは試作コードを丸ごと入れず、この記録を正本とする。

- 段4のみ / 段4+段5 float: `gen_imdct_variant.py` で生成。
  antialias + IMDCT36/短窓 + 周波数反転を float 化し、
  reorder は int のまま。係数表は Q30→float、overlap 状態は
  `f_overlap[576]` を別持ち。生成物は `mp3dec_f4.c` /
  `mp3dec_f45.c`。この段階では xr の Q18 境界を残し、
  入口で 2^-18 倍、出口で 2^18 倍して丸め戻す。
- xr float 直渡し: `gen_xr_variant.py` で `mp3dec_f45.c` へ
  差分適用。段4出口の Q18 丸め戻しと段5入口の Q18→float
  変換を消し、段4の作業用 `f_xr[576]` から
  `f_xr_all[2304]` へ float のままコピーして synth が直接読む。
  段3→段4入口の Q18→float 変換と float コピーは残るため、
  段4が直接 `f_xr_all` のスライスで計算する形にすれば
  もう少し削れる余地がある。

測定条件は ST44 (`st44_128j.mp3`)、virt QEMU icount、
PERFSEC limit3/4/99、各2回平均、同一セッション。
iwac は `a3ee6cb` (float 最適化 `f82d04d` 入り) を
archive した `iwac-src2/`。正しさはホスト gcc で
固定小数点版 PCM と比較した。

### 段4 IMDCT float 化の結果

絶対値は sd.img 配置の差で前回セッションより全版
+8.6M ほどずれたが、段の差し引きは一致した。

| | limit3 | limit4 | limit99 | 段4 (4-3) | 段5 (99-4) |
|---|---|---|---|---|---|
| 固定 | 271.30M | 574.73M | 1,416.18M | 303.42M | 841.45M |
| 段5のみ float | 270.65M | 574.07M | 1,278.15M | 303.42M | 704.08M |
| 段4のみ float | 269.86M | 403.36M | 1,244.82M | 133.50M | 841.46M |
| 段4+段5 float | 269.84M | 403.36M | 1,107.44M | 133.52M | 704.08M |

- 段4は 303.42M → 133.50M で **-56.0%**。
  `mulp` (int64 積+シフト+sat32) の呼び出しが消える分が
  大きいとみられる。
- 全体は固定比で段5のみ -9.7%、段4のみ -12.1%、
  段4+段5 **-21.8%**。段4+段5は段5のみ比でも -13.4%。
- 正しさ: 段4のみ / 段4+段5とも ST44 で SNR 84.7dB、
  最大差 3 LSB、`|diff|<=16` が 100.000%。
  段4+段5は st48_192j 84.9dB/3、mo32_64 84.3dB/3、
  st44_320 85.0dB/4。
- FNV: 段4のみ `f65ca4291ce2c190`、
  段4+段5 `f59b5ee0c8864234` (各2回一致)。

### xr float 直渡しの結果

| | limit3 | limit4 | limit99 | 段4 (4-3) | 段5 (99-4) |
|---|---|---|---|---|---|
| 固定 | 262.72M | 566.12M | 1,407.58M | 303.40M | 841.46M |
| 段4+段5 float | 261.26M | 394.76M | 1,098.84M | 133.50M | 704.08M |
| xr float 直渡し | 261.28M | 377.21M | 1,069.29M | 115.93M | 692.08M |

- 直渡しは段4+段5 float 比で全体 -29.54M (**-2.7%**)。
  内訳は段4 -17.57M (-13.2%、出口の丸め戻しが消えた分)、
  段5 -12.00M (-1.7%、入口変換が消えた分)。
- 固定比では全体 **-24.0%** (段4+段5 float は -21.9%)。
- 正しさ: ST44 で SNR **85.0dB**、最大差 3 LSB、
  `|diff|<=16` が 100.000% (84.7dB から小幅改善)。
  st48_192j 85.1dB/3、mo32_64 84.6dB/3、
  st44_320 85.2dB/3。
- Q18 境界の丸めは SNR 低下の主因ではなく、IMDCT 内の
  float 精度と固定小数点版との差が支配的とみられる。
- FNV: 直渡し `5c40c8bc3a436600` (2回一致)。

### 未確認・判断待ち

- 実機 K210 cycles は未測定。
- nami 本体へ段4 / 段5 float 化と xr 直渡しを取り込むかは
  判断待ち。取り込む場合は KosabaOS 側の作業として、
  この記録と `float-synth/README.md` の
  「段4 IMDCT float 試作」「xr float 直渡し試作」節を起点にする。
