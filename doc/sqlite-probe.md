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

## 再実測（2026-12-25）

本人の「意外と、SQLite コンパイルできたり
する？」を受けて再実測し、続けて前方構造体
typedef を実装した (BDB 段5、
doc/bdb-probe.md)。位置づけは「メモのみ・
再開は本人の合図から」のまま。

直接 iwac に通す場合 (amalgamation、
`--caps big`): プリプロセッサ段0〜2で
前回の壁 (#if 式・#elif・#undef・マクロ名の
長さ・文字列化/連結/可変長マクロ) は消えた。
残るのは上限系3種: #define の置き換え
511文字超 11件・7種類 (最初の壁は
OPFLG_INITIALIZER)、引数8個超 3件、
展開後の実引数511文字超 (長い assert)。
sqlite3.h 単体は `extern const char
sqlite3_version[];` (大きさ省略の extern
配列) で止まる。

gcc 前処理委譲の場合 (前回と同じ形、
2,421,218 バイト・87,005 行): 前方構造体
typedef (202件) の実装前は先頭9行目
`typedef struct sqlite3 sqlite3;` で停止。
実装後は sqlite3_file / sqlite3_io_methods
の定義を越え、43行目付近の
`int (*xShmMap)(..., void volatile**);`
(名前なし引数の `void volatile**`) で
止まる。通過はまだ 0。

その先の壁 (前処理済みテキスト中の件数):
__attribute__ 140 (noinline / fallthrough で
読み捨て可能)、__builtin 29 (bswap が
大半)、匿名 union メンバ 26、入れ子 struct
メンバ 27、複雑な関数ポインタ宣言子、
`char * const *` 形。long long typedef は
符号付きも通る。指示付き初期化子・_Bool・
restrict・typeof は 0 件。タグ表32・
typedef 64・メンバ合計224の上限も、
言語の壁の先で当たる見立て。

BDB と重なる壁は型の幅と実行側の口
(ロック・mmap・時刻)。queue と K&R は
SQLite には無い。
