# SQLite コンパイル実測メモ

メモのみ・未実装。再開と言うまで持ち出さない。

SQLite を iwac でコンパイルできるか、壁がどこに
あるかを実測した記録。対象は SQLite 3.50.4
（amalgamation / 分割版）。

## 前回（2026-11-30）の階段

最初の実測では、壁は階段状に並んでいた。

1. 規模: amalgamation sqlite3.c は 9,282,866
   バイトで、当時のソース上限 475,136 バイトの
   約20倍。分割版でも sqlite3.h（661,968
   バイト）が include の置き場 131,072 バイトに
   収まらなかった。
2. プリプロセッサ: 上限を上げると #undef、#elif、
   #if の式、関数マクロで止まった。
3. 言語: 可変長引数、goto、ビットフィールドが
   未実装だった。

setjmp と指示付き初期化子はコアに 0 件で不要、
とその時に確認している。

## その後実装済みになったもの

- v65（2026-11-30）: 上限の変数＋プリセット化。
  big プロファイル（cap_src 16,777,216 /
  cap_inc 4,194,304）で規模の壁は解消した
  （ホスト経路のみ。doc/malloc-caps.md）。
- v66: 可変長引数（doc/varargs.md）。
- v67: ビットフィールド（doc/bitfields.md）。
- v68: goto とラベル（doc/goto.md）。
- 関数マクロ（2026-12-16）: 文字列化・連結・
  可変長マクロは未対応のまま。

## 再実測（2026-12-21）

iwac は origin/main 1168398 のホストビルド、
`--elf --caps big`。

### 直接 iwac に通す場合

規模の壁は消えた。amalgamation（9.3MB）も
sqlite3.h（662KB）も big の上限に収まる。
最初に当たるのはプリプロセッサ。

- 分割版最小ファイル mem0.c（sqliteInt.h を
  include）: `#if defined(__GNUC__) &&
  !defined(...)` で停止。sqliteInt.h:111 が
  最初の壁。amalgamation 直接でも同じ。
- sqlite3.h を include するだけのファイル:
  「#define の名前が長すぎます」で停止
  （SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION 等、
  37文字のマクロ名）。

プリプロセッサ機能の出現数（分割版 src/
全125ファイル）:

| 機能 | 件数 | iwac |
|---|---|---|
| #if（式） | 906 | 単純形のみ |
| #ifdef / #ifndef | 1278 / 1102 | 可 |
| #elif | 67 | 未対応 |
| #undef | 14 | 未対応 |
| 関数マクロ定義 | 708 | 対応済み。文字列化・連結・可変長は未対応 |
| ##（連結） | 10 | 未対応 |
| 文字列化 | 2 | 未対応 |

### gcc 前処理委任の場合

`gcc -E -P -nostdinc -I stubinc -I iwac/libc
-DSQLITE_THREADSAFE=0
-DSQLITE_OMIT_LOAD_EXTENSION`
（math.h / inttypes.h は空スタブ）で前処理した
amalgamation は 2,420,781 バイト・86,994 行。
iwac --caps big に通すと:

1. `typedef long long int sqlite3_int64;` で
   停止。long long 未対応（出現4件）。iwac の
   long は8バイトなので long への置換で意味は
   保てる。
2. 置換後、`typedef struct sqlite3 sqlite3;`
   で停止。forward struct の typedef 未対応。
   出現164件。ここが言語側の最大の壁。

その先に見えているもの（前処理済みテキスト中の
出現数）:

- __attribute__ 140件、__builtin 29件、
  typeof 2件
- union 44件、enum 10件、volatile 38件、
  inline 104件（対応済みの範囲か要確認）
- goto 782件、va_list 35件、double 134件
  （対応済み）
- 指示付き初期化子は前回実測どおり 0 件

ホストヘッダをそのまま展開すると
__gnuc_va_list 等で止まる。前処理委任する
なら、ヘッダは iwac の libc 側を向ける形が
要る。

## 壁の順番（まとめ）

1. プリプロセッサ: #if の式（defined() の
   複合・比較）、#elif、#undef、文字列化・
   連結・可変長マクロ、マクロ名の長さ上限
2. 言語: forward struct typedef（164件）、
   long long
3. その先: __attribute__ / __builtin の扱い
4. 規模: big プロファイルで足りる
   （ホスト経路のみ）

## コンパイルの先

リンク・実行は別途、ファイルロック・mmap・
時刻等の libc / OS 側の口が要る。今回は
未実測。スレッドや動的ロードを切る形
（SQLITE_THREADSAFE=0、
SQLITE_OMIT_LOAD_EXTENSION）でも、OS の
ファイルまわり（ロック、fsync、mmap）と
時刻取得が要る見立て。
