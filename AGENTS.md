---
description: IwaC リポジトリのクリーンルーム開発・引き継ぎルール (全エージェント常時適用)
---

# IwaC エージェント作業ルール

本リポジトリで設計・実装・テストを行うすべてのエージェント（Gemini / Muse）は、[`doc/clean-room.md`](doc/clean-room.md) と [`doc/handoff/README.md`](doc/handoff/README.md) を必ず遵守すること。

## 1. クリーンルーム開発（必守: `doc/clean-room.md`）

1. **既存実装のソースコードを参照・模写しない**
   - GCC / LLVM / glibc / musl / fdlibm / OpenBSD libc / その他既存コンパイラ・ライブラリのソースコードを、ローカル・Web 検索を問わず参照しない。
   - 基準にするのは **公開仕様** のみ: ISO C17 最終ドラフト（WG14 N2176）、IEEE 754-2019、POSIX.1-2017、RISC-V ISA、ARMv8-A ARM、ELF / AAELF64、各種 RFC。
   - 例外は `userland/ports/` の意図的な移植のみ（`doc/ports.md` に記録）。コンパイラ本体（`src/`・`nori/`・`asari/`・`misoni/`）および `libc/` は常に独自実装とする。
2. **仕様名・節番号と「自前判断」を都度残す**
   - 設計メモおよび実装ファイルの冒頭に、参照した公開仕様（C17 N2176 / IEEE 754 / ARMv8-A / RISC-V / POSIX / RFC 等）を明記する。
   - 処理単位（型変換、通常算術変換、命令符号化、丸め、数学関数アルゴリズム等）にも該当する節番号をコメントで残す。
   - テストケースは仕様から導き、根拠の節番号を添える。
   - 仕様が定めない割り切り・容量上限・エラー表現には必ず `自前判断` と明記する。
3. **ブラックボックス相互運用テスト**
   - ホスト `gcc` / `objdump` / `qemu` / ホスト `strtod`・`strtof`・`libm` 等は、入出力を照合するブラックボックス相手としてのみ使う。

## 2. 引き継ぎ・並行作業（`doc/handoff/README.md`）

- 作業開始前に `doc/handoff/` の未完了ファイルを確認し、担当範囲と触らない範囲を守る。
- 共通層（`src/01-head.c`〜`03*.c` 等）へ踏み込む場合は事前に引き継ぎで相談する。
