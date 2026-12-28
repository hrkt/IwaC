# libc の数学ライブラリ (`math.h` / `float.h`) 設計・実装計画

2026-12-28 作成。実需（音声デコーダ・波形合成・描画・既存 C コード移植など）が出たときに着手するための設計と段階計画。

前提となる言語側の機能はすでに揃っている:
- `double`（段1、v46、`doc/float.md`）
- `float` 完全単精度 `FLT_EVAL_METHOD = 0`・浮動小数点配列初期化子・可変長引数 `float → double` 昇格（段2、2026-12-27）
- `printf` の浮動小数点書式 `%f` / `%e` / `%g` / `%a`（`libc/fmt_float.c`、`doc/printf-float.md`）

---

## 1. クリーンルーム方針と参照仕様

`doc/clean-room.md` の方針に従い、既存実装（fdlibm / musl / glibc / OpenBSD libm 等）のソースは参照しない。公開仕様と数学的定義・標準的な数値計算手法から独自に実装する。

参照する仕様:
- **ISO/IEC 9899:2018 (C17)**:
  - §5.2.4.2.2（`<float.h>` の特性マクロ）
  - §7.12（`<math.h>` の関数・分類マクロ・定数）
  - Annex F（IEEE 754 演算と特殊値の規約、特に §F.10 の `±0` / `±Inf` / `NaN` の振る舞い）
- **IEEE 754-2019**: binary32 / binary64 のビット表現・丸め・特殊値
- **POSIX.1-2017**: `M_PI`・`M_E`・`M_LN2`・`M_SQRT2` 等の XSI 定数

---

## 2. IwaC 固有の制約と設計判断

1. **分類マクロ（`isnan` / `isinf` / `isfinite` / `signbit` / `fpclassify`）**:
   - IwaC は関数マクロはあるが C11 `_Generic` は無い。
   - IEEE 754 の `float → double` 変換は、符号ビット（`-0.0f` を含む）・`±Inf`・`NaN`・`0` をすべて厳密に保存する。
   - したがって `isnan(x)` / `isinf(x)` / `isfinite(x)` / `signbit(x)` は内部で `double` を受ける関数（`__iwac_isnan(double)` 等）へ渡す関数マクロにすれば、`float` と `double` の両方で正しく動く（ただし `fpclassify(x)` の subnormal 判定だけは `sizeof(x) == 4` で分岐する）。
2. **ビット列の読み替え**:
   - `union { double d; unsigned long u; }` および `union { float f; unsigned int u; }` を使用する（IwaC の `union` 実装で検証済み）。
3. **単精度版（`*f` 関数群）の実装方針**:
   - ビット操作だけで完結する関数（`fabsf`, `copysignf`, `floorf`, `ceilf`, `truncf`, `roundf`, `frexpf`, `ldexpf`, `fmodf`）は binary32 のビット操作で直接実装する。
   - 超越関数（`sinf`, `cosf`, `tanf`, `expf`, `logf`, `powf`, `atan2f` 等）は、まず `double` 版を呼んで `(float)` に丸める実装から始める。コード量を小さく保ちながら binary32 で実質 1 ULP 以内の高精度が得られる。プロファイル上ボトルネックになった関数だけ後から単精度専用の多項式版へ置き換える。
4. **`errno` と浮動小数点例外（`fenv.h`）**:
   - 初期実装では `errno` 設定と `FE_*` 例外フラグは対象外とし、IEEE 754 の値（`NaN` / `±Inf` / `±0.0`）を返すことを優先する（C17 の `math_errhandling == 0` 相当）。
5. **ハードウェア `fsqrt` 命令の扱い**:
   - 段 2 ではまず C 実装（Newton-Raphson）だけで完結させ、コンパイラ本体には手を入れない。
   - 将来、速度が欲しくなった場合は RISC-V（`fsqrt.d` / `fsqrt.s`）・Arm64（`fsqrt`）・Asari に命令を足して差し替えられる余地を残す。
6. **ファイル分割と `--caps frag`**:
   - `libc/float.h`: 定数ヘッダのみ（`.c` 不要）。
   - `libc/math.h`: 定数・分類マクロ・プロトタイプ宣言。
   - `libc/math.c`: 本体（大きくなり `--caps frag` に近づく場合は `math_basic.c` / `math_elem.c` の 2 本に分割する）。

---

## 3. 段階的実装プラン

### 段 0: `libc/float.h`（定数ヘッダ）
- `FLT_RADIX 2`、`FLT_EVAL_METHOD 0`、`FLT_ROUNDS 1`
- `FLT_MANT_DIG 24`、`FLT_DIG 6`、`FLT_MIN_EXP (-125)`、`FLT_MAX_EXP 128`、`FLT_EPSILON`、`FLT_MIN`、`FLT_MAX`
- `DBL_MANT_DIG 53`、`DBL_DIG 15`、`DBL_MIN_EXP (-1021)`、`DBL_MAX_EXP 1024`、`DBL_EPSILON`、`DBL_MIN`、`DBL_MAX`
- `LDBL_*` は IwaC で `long double` が `double` と同一幅のため `DBL_*` と同値にする。

### 段 1: 定数・分類・ビット操作・丸め・指数分解（0 ULP 厳密実装）
- **定数**:
  - `NAN`（`0.0f / 0.0f` または定数関数）、`INFINITY`（`1.0f / 0.0f` 相当）、`HUGE_VAL`、`HUGE_VALF`
  - `M_E`, `M_LOG2E`, `M_LOG10E`, `M_LN2`, `M_LN10`, `M_PI`, `M_PI_2`, `M_PI_4`, `M_1_PI`, `M_2_PI`, `M_2_SQRTPI`, `M_SQRT2`, `M_SQRT1_2`
- **分類**:
  - `FP_NAN`, `FP_INFINITE`, `FP_ZERO`, `FP_SUBNORMAL`, `FP_NORMAL`
  - `fpclassify`, `isfinite`, `isinf`, `isnan`, `isnormal`, `signbit`
- **符号・大小**:
  - `fabs` / `fabsf`, `copysign` / `copysignf`, `fmin` / `fminf`, `fmax` / `fmaxf`, `fdim` / `fdimf`
- **丸め・剰余**:
  - `trunc` / `truncf`, `floor` / `floorf`, `ceil` / `ceilf`, `round` / `roundf`
  - `modf` / `modff`, `fmod` / `fmodf`
- **指数操作**:
  - `frexp` / `frexpf`, `ldexp` / `ldexpf`, `scalbn` / `scalbnf`

### 段 2: 平方根・指数・対数・べき乗（音声・数値計算の核）
- **`sqrt` / `sqrtf`**:
  - 特殊値（`±0.0` はそのまま、`+Inf → +Inf`、負数 → `NaN`、`NaN → NaN`）。
  - subnormal は `2^54` 倍して正規化してから指数を半分にし、初期近似＋Newton-Raphson 反復（5 回前後）で 53 ビット精度へ収束させる。
- **`exp` / `expf`, `exp2` / `exp2f`**:
  - オーバーフロー（`> 709.78... → +Inf`）・アンダーフロー（`< -745.13... → +0.0`）を先に弾く。
  - `x = k * ln(2) + r`（`|r| <= ln(2)/2`）に Cody-Waite 方式（`LN2_HI + LN2_LO` の 2 段減算）でレンジリダクションし、多項式近似した値へ `ldexp(..., k)` を掛ける。
- **`log` / `logf`, `log2` / `log2f`, `log10` / `log10f`**:
  - 特殊値（`x < 0 → NaN`、`x == 0 → -Inf`、`+Inf → +Inf`）。
  - `frexp` で `m ∈ [√0.5, √2)` に正規化し、`t = (m - 1) / (m + 1)` に対する奇数次多項式 `2 * (t + t^3/3 + ...)` で `ln(m)` を求め、`k * ln(2)` を足す。
- **`pow` / `powf`**:
  - C17 Annex F (§F.10.4.4) の特殊値表（`pow(±1, NaN) == 1`, `pow(x, ±0) == 1`, 負の底＋整数指数／非整数指数、`±0`・`±Inf` の全組み合わせ）を明示分岐。
  - 小さい整数指数はバイナリ冪乗で正確に計算、一般の正の底は高精度 `log2`＋`exp2` で計算する。
- **`cbrt` / `cbrtf`, `hypot` / `hypotf`**:
  - `hypot` は大きい方の絶対値で割ってから `sqrt(1 + (b/a)^2)` を計算し、中間二乗でのオーバーフロー／アンダーフローを避ける。

### 段 3: 三角関数・逆三角関数（FFT / MDCT / シンセ / 描画）
- **`sin` / `sinf`, `cos` / `cosf`, `tan` / `tanf`**:
  - `|x|` が通常の範囲（例: `< 2^20`）では `π/2` の上位・下位分割による Cody-Waite レンジリダクションで `r ∈ [-π/4, π/4]` と象限 `q = k & 3` を求め、奇数次／偶数次のミニマックス多項式で評価。
  - 極端に大きい引数（`>= 2^20`）が必要な場合は Payne-Hanek 法（固定長多倍長整数で `2/π` を掛ける）へ分岐する。
- **`atan` / `atanf`, `atan2` / `atan2f`**:
  - `|x|` の区間を `[0, tan(π/8)]`, `(tan(π/8), tan(3π/8)]`, `(tan(3π/8), ∞)` に分け、それぞれ `0`・`1`・`∞` 中心の変換で引数を `|t| <= tan(π/8) ≈ 0.4142` に縮めてから多項式評価する。
  - `atan2` は C17 §F.10.3.4 の `±0`・`±Inf`・4 象限の符号規約をすべて満たす。
- **`asin` / `asinf`, `acos` / `acosf`**:
  - `|x| > 1 → NaN`。
  - `|x| <= 0.5` は `atan(x / sqrt(1 - x*x))`、`|x| > 0.5` は `1 - x*x = (1 - |x|)*(1 + |x|)` で桁落ちを防ぎつつ変換する。

### 段 4: 必要時のみ追加する拡張
- 双曲線関数: `sinh` / `cosh` / `tanh`（および `*f`）
- 精度補助: `expm1`, `log1p`, `fma`, `remainder`, `nextafter`
- 隣接する浮動小数点 libc 機能（`stdlib.h` 側）: `strtod` / `strtof` / `atof`（`src/02c-fpconv.c` の正確 10 進→2 進変換ロジックを流用）

---

## 4. 精度目標と検証方法

### 精度目標
- **段 1（分類・丸め・ビット操作・`fmod`・`frexp`・`ldexp`）**: **0 ULP**（ビット完全一致）。
- **段 2〜3（`double` 版）**:
  - `sqrt`: **≤ 1 ULP**
  - `exp` / `exp2` / `log` / `log2` / `log10` / `sin` / `cos` / `tan` / `atan` / `atan2` / `asin` / `acos` / `hypot` / `cbrt`: **≤ 2〜4 ULP**
  - `pow`: 通常領域で **≤ 4〜8 ULP**、特殊値表は 100% 準拠
- **段 2〜3（`float` 版）**: 内部 `double` 経由のため通常領域で **≤ 1 ULP**。

### 検証手順（実装時）
1. **ホスト照合ハーネス（ULP 計測）**:
   - 実装した `libc/math.c` をホスト `gcc` で別名（例: `iwac_sin` 等）としてビルドし、標準 `libm` と「全特殊値＋境界値＋各領域ランダム 10 万点」で最大 ULP 誤差と符号（`-0.0` 含む）を照合する。
2. **ターゲット実行テスト（RISC-V / Arm64）**:
   - `test.sh` に `math` の検証節を追加し、RISC-V（ベア QEMU）および Arm64（`--arch arm64` + KosabaOS Arm64 QEMU）でビルド・実行一致を確認する。
3. **容量・セルフホスト確認**:
   - `libc/math.c` が `--caps frag` で問題なくコンパイルでき、既存テストに影響がないことを確認する。
