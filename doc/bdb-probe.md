# Berkeley DB 1.85 コンパイル実測メモ

取組候補。2026-12-22 に本人の「最初の一個
やってみよう」で壁1 (__signed と sys/uio.h)
から着手した。

2026-12-21 に、Berkeley DB が iwac でコンパイル
できるかを実測した記録。iwac は origin/main
1168398 のホストビルド、`--elf --caps big`。
素材と中間生成物はリポジトリ外の scratch に置き、
リポジトリには入れていない。

## 対象は 1.85

移植するなら対象は Berkeley DB 1.85 と決めた
(2026-12-21)。選ぶ理由は次のとおり。

- ライセンスが BSD (University of California)。
  2.x 以降は Sleepycat / Oracle の系統で、現行
  18.1.40 は AGPL v3。対象外。
- OpenBSD libc の db(3) が 1.85 そのもので、
  現存する移植元として参照できる。OpenBSD は
  ライセンスが合わないため 2.x へ進まず、1.85 で
  止めている。
- 規模が小さい。コア (btree/hash/recno/db/mpool +
  include、PORT/test 除く) は 41 ファイル・
  313,528 バイト・11,413 行で、SQLite
  amalgamation (9.3MB) の約 30 分の 1。最大
  ファイルは hash.c の 24,103 バイトで、規模の
  壁は無い (std プロファイルでも収まる大きさ)。
- 使っている側が多い。OpenBSD では pwd_mkdb が
  /etc/pwd.db と /etc/spwd.db を作り getpwent が
  読み、cap_mkdb が termcap の索引を作る。
  SQLite が「アプリの中の SQL」なら、こちらは
  「OS の中の索引」という位置づけで、取組候補に
  入れる理由はここにある (2026-12-21)。

コンパイル対象は PORT/linux/Makefile の
31 オブジェクト。

## 直接 iwac に通す場合

31 ファイル中、通ったのは 0。30 ファイルが冒頭の
SCCSID 行

    #if defined(LIBC_SCCS) && !defined(lint)

で「#if は整数か defined(名前) で書きます」で
停止。残り 1 ファイル (rec_close.c) は sys/uio.h
が libc に無くて停止。

プリプロセッサ機能の出現数 (コア 41 ファイル):

| 機能 | 件数 | iwac |
|---|---|---|
| #if (式) | 37 | 単純形のみ。複合 defined() で停止 |
| #ifdef / #ifndef | 74 / 3 | 可 |
| #elif | 0 | - |
| #undef | 6 | 未対応 |
| 関数マクロ定義 | 59 | 対応済み。文字列化・連結・可変長は出現 0 |
| ## (連結) | 0 | - |

SQLite (#if の式 906 件・#elif 67 件・## 10 件)
と比べると、プリプロセッサの壁ははるかに小さい。
SCCSID 行の形 (defined() の && / || / !) が
通れば、次は #undef 6 件程度。

## gcc 前処理委任の場合

gcc -E -P -nostdinc -D__DBINTERFACE_PRIVATE
(ヘッダは iwac libc + PORT/linux/include、
sys/uio.h は空スタブ追加) で前処理は 31 ファイル
全部成功。iwac に通すと壁が順に見えた。
剥がしながら進めた順番:

1. `typedef __signed char int8_t;` (db.h) で停止。
   __signed / signed 未対応。char へ置換で通過
   (ただし iwac の char は unsigned なので意味は
   変わる)。
2. typedef の重複で停止。iwac libc の sys/types.h
   と db.h が int16_t / u_int16_t 等を違う型
   (int16 / short) で二重に定義する。片方を消すと
   通過。なお iwac の short/int は 8 バイトなので、
   db.h の型定義をそのまま使うと構造体の配置が
   壊れる。型の寄せが要る。
3. `typedef enum { DB_BTREE, DB_HASH, DB_RECNO }
   DBTYPE;` で停止。匿名 enum の typedef 未対応
   (コアに typedef enum { が 3 件、typedef struct {
   が 5 件)。
4. DB 構造体の関数ポインタメンバ
   `int (*close)(struct __db *);` で停止。複雑な
   引数型の関数ポインタメンバ未対応 (既知の制限)。
   BTREEINFO/HASHINFO/RECNOINFO の比較関数
   ポインタも同形。void* に置換して通過。
5. その先はファイルごとに分かれる:
   - mpool.h の CIRCLEQ_ENTRY(_bkt) hq; 等、queue
     マクロが展開する匿名構造体メンバで停止
     (btree/recno/mpool 系 21 ファイル)
   - typedef enum { の残り (hash 系・ndbm・
     hsearch、7 ファイル)
   - K&R 形式の関数定義で停止 (db.c、
     hash_log2.c 等)。1.85 の関数定義はほぼ全部
     K&R 形式 (`__bt_delete(dbp, key, flags)
     const DB *dbp; ... { }`)。プロトタイプは
     __P マクロで ANSI 形式 (160 件) だが定義側は
     旧形式のまま。これが言語側の最大の壁。

つまり gcc 前処理委任でも、言語の壁は
__signed → typedef 重複と型の幅 → 匿名 enum/struct
typedef → 関数ポインタメンバ → queue マクロの
匿名構造体メンバ → K&R 関数定義、と階段状に並ぶ。
0 ファイル通過のまま。

ただし各壁の出現数は SQLite よりずっと小さい。
K&R 定義は機械的な書き換え (ANSI 化) で消せる形で、
OpenBSD tail 移植のときと同じ手当てになる。

## コンパイルの先 (リンク・実行)

呼び出しの実測 (コアの .c): memmove 42、
malloc/free/realloc/calloc、abort 11、lseek 8、
read/write/open/close、stat/fstat、fcntl 3、
unlink、writev 1、snprintf 1、mmap/munmap 1、
ftruncate 1、fsync 1。

iwac libc に無い/薄いもの: sys/uio.h
(readv/writev)、mmap のファイル共有・書き戻し
(現状 copy-in のみ)、fsync、ftruncate。
ファイルロックは fcntl 経由の箇所がある。
スレッドは使わない (1.85 は単一プロセス前提)
ので、SQLite のようなロック・時刻・スレッドの
口は軽い。

## 現行版 18.1.40 の概観 (対象外)

src/ だけで 427 ファイル・6,523,008 バイト・
241,207 行。最大ファイルは rep_backup.c の
157,389 バイト。

- 直接 iwac: 代表ファイル (src/common/db_err.c)
  は生成ヘッダ (db_config.h / db.h、configure が
  作る) が無くて include で停止。ビルド系の
  生成物が前提になる。
- 出現数 (src/ 全体): #if の式 334 件、#elif
  24 件、#undef 166 件、関数マクロ定義 977 件、
  ## 40 件、long long 58 件、__attribute__ 21 件、
  goto 4,816 件、pthread 197 件、mmap 34 件。
- 関数定義は 18.x でも K&R 形式が残っている。
- ライセンスは AGPL v3。リポジトリに入れる
  対象ではない。

規模は SQLite amalgamation (9.3MB・1 ファイル)
より小さいがファイル数は多く、生成ヘッダ・
スレッド・レプリケーションまで含むので、
コンパイルの壁は 1.85 より一段も二段も高い。

## SQLite と比べて

- 1.85: 規模は約 30 分の 1、プリプロセッサの
  壁も小さい (#if の式 37 件対 906 件、#elif・##
  は 0)。代わりに K&R 関数定義という、SQLite
  には無い壁がある。言語の小物 (匿名 enum
  typedef、関数ポインタメンバ、queue マクロ、
  __signed、型の幅) はどれも出現数が小さい。
- 18.1.40: 規模・プリプロセッサとも SQLite と
  同格かそれ以上で、生成ヘッダとスレッドが
  加わる。AGPL でもある。
- 結論: コンパイルだけなら 1.85 がいちばん近い。
  壁の順番はプリプロセッサ (defined() の複合、
  #undef) → 言語の小物 → K&R 定義の ANSI 化
  (機械的書き換え) → libc の口 (uio、mmap
  書き戻し、fsync、ftruncate)。

## 2026-12-22 壁1の実装と再実測

プリプロセッサ段0〜2入り (89c6aef) の再実測では、
30ファイルが db.h の `typedef __signed char int8_t;`、
1ファイル (rec_close.c) が sys/uio.h の不在で
止まっていた。最初の一個として両方を入れた。

- `__signed` / `__signed__` を signed と同じ扱いで
  受ける (GNU/BSD 拡張。doc/clean-room.md の
  「GNU 拡張と GPL の関係」の線引き内)
- libc に sys/uio.h と readv / writev を追加
  (libc/uio.c、read / write の繰り返し。
  原子性は約束しない。man readv、libc 0.17.0)

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31 だが、31ファイル全部が次の壁
typedef の重複 (`typedef unsigned short u_int16_t;`
が libc sys/types.h の既存 typedef と違う型として
弾かれる) まで進んだ。rec_close.c も sys/uio.h を
越えて同じ所まで来ている。次の壁は上の一覧の
2 (typedef 重複と型の幅) である。

## 2026-12-23 readv / writev の syscall 化

本人の「カーネル側に伝えて実装して」を受けて
KosabaOS 側がシステムコール readv = 68 /
writev = 69 を実装した (OS 0.4.0、
KosabaOS main 790e022)。libc 側も差し替えた。

- libc/uio.c は検証 (EINVAL の区別) を残し、
  libc/kosaba_io.c の kosaba_readv /
  kosaba_writev を 1 回呼ぶ形。原子性は
  パイプ合計 4096 バイト以下とコンソール
  出力で保証 (詳細は man readv、libc 0.18.0)
- 旧カーネルへのフォールバックは入れない
  判断。原子性の約束が黙って消えない単純さを
  取った
- BDB の壁の位置は変わらない (次は typedef
  重複と型の幅)

## 2026-12-24 typedef の重複 (段2)

本人の「Typedef重複行ってみようか」を受けて、
壁2のうち typedef 重複を実装した。型の幅
(short / int が 8 バイト) 自体は別問題として
残す。

実体は、libc stdint.h の `typedef int16 int16_t;`
と db.h の `typedef short int16_t;` のように、
名目上は同じ型でも iwac の内部表現
(etype / bsize) が違うため「違う型」と弾かれて
いたこと。判定を名目上の型 (名目幅・符号・
種別) で行う形に変えた (C17 6.7.3、同じ型への
typedef 再定義は可)。

- 整数は名目幅 (char 1 / short 2 / int 4 /
  long 8) と符号で比べ、幅つき型 (int16 等) と
  古典スペル (short 等) は同じ型として通す。
  先に登録された表現を残すので、libc が先なら
  幅つきの表現が効く
- ポインタ段数・構造体タグ・enum タグ・
  関数ポインタ署名・修飾子も含めて比べる。
  幅・符号・種別 (void / double / enum) が違う
  再定義はエラー。配列の typedef は従来どおり
  未対応。匿名 struct の typedef は定義のたびに
  別の型なので再定義はエラー (C でも同じ)
- char と signed char / __signed char は
  区別しない (iwac の char は 1 バイトで符号の
  区別が表現に無いため。libc int8_t = char と
  db.h の __signed char の二重定義が入口)
- 関数ポインタ署名の中の int と long は
  区別しない (署名表が内部表現で持つため)

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31 だが、31ファイル全部が db.h の
typedef 重複を越えて、次の壁
`typedef enum { DB_BTREE, DB_HASH, DB_RECNO }
DBTYPE;` (匿名 enum typedef) まで進んだ。
次の壁は上の一覧の 3 である。型の幅による
構造体配置の問題は、コンパイルが通るように
なった後の段で効いてくる。

## 2026-12-24 匿名 enum typedef (段3)

本人の「匿名 enum typedef も行ってみよう」を
受けて、壁3を実装した。土台は typedef 重複の
branch `typedef-redefinition` (133038a、CI 監視中)
で、マージ順序はそちらが先である。

- `typedef enum { ... } 名前;` と
  `typedef enum タグ { ... } 名前;` を受ける。
  typedef 内の struct 定義と同じ作法で、定義を
  先に登録してから型として扱う
- 匿名 enum には合成タグ (`__anonE` + 番号、
  匿名 struct の `__anon` と同じ作法) を付けて
  タグ表に登録する。型の同一性 (tid) はタグ番号
  で決まるので、定義のたびに別の型になり、同じ
  形の typedef 付け直しはエラーになる
  (匿名 struct と同じで、C でも別の型)
- 中身は int と同じ扱い: 型タグ 8、大きさ
  8 バイト。列挙子の値は符号つき 32 ビットの
  範囲に限る (従来の enum 定義と同じ)。
  変数・構造体メンバ・引数・戻り値・比較・
  sizeof で使えることをテストで確認した

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31 だが、31ファイル全部が
`typedef enum { DB_BTREE, DB_HASH, DB_RECNO }
DBTYPE;` を越えて、次の壁、関数ポインタの
構造体メンバ (`int (*close)(struct __db *);`
の形で「メンバには名前が必要です」) まで
進んだ。次の壁は上の一覧の 4 である。

## 2026-12-24 関数ポインタの構造体メンバ (段4)

本人の「関数ポインタの構造体メンバも行って
みよう」を受けて、壁4を実装した。

- 構造体・union のメンバ宣言で、戻り値
  `(*名前) (引数の型の並び);` の形を直接
  読めるようにした。Berkeley DB 1.85 の
  DB 構造体 (`int (*close)(struct __db *);`、
  `del` / `get` / `put` / `seq` / `sync` /
  `fd`)、BTREEINFO の `compare` / `prefix`、
  HASHINFO の `hash`、mpool の `pgin` /
  `pgout`、btree の `bt_cmp` 等がこの形で
  ある。戻り値は int / size_t / u_int32_t /
  void、引数は定義途中の構造体への
  ポインタ (`struct __db *`)、const 付き
  ポインタ、typedef 名 (`DBT *`、`u_int`、
  `pgno_t` 等) を含む
- typedef 経由の関数ポインタメンバは v44 から
  通っていて、メンバ表の smem_fsig に署名が
  入る形だった。今回は宣言子を直接読んで
  同じ表現 (型タグ 8・ポインタ段数 0・
  署名番号 + 1、大きさ 8 バイト) に落とす
  だけなので、代入 (関数名)・署名照合・
  呼び出し (`dbp->close(dbp)`) は既存の
  下流をそのまま使う。`(*名前[N])` の
  関数ポインタ配列メンバも受ける
- 名前なしの関数ポインタメンバ、引数の型を
  書かない形、ビットフィールド付きは
  エラー。コンマ区切りの複数メンバ宣言は
  従来どおり未対応 (通常メンバも同じ)

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31 だが、31ファイル全部が
関数ポインタメンバを越え、次の壁は
ファイルごとに分かれた。

- 22 ファイル: mpool.h の
  `CIRCLEQ_ENTRY(_bkt) hq;` 等、queue マクロが
  展開する匿名構造体メンバ (一覧の 5 の
  1つ目。btree / recno / mpool 系)
- 6 ファイル: hash.h の
  `typedef struct _bufhead BUFHEAD;`、
  未定義構造体の前方 typedef (hash 系・
  ndbm。SQLite でも最大級だった壁の小さい形)
- 3 ファイル: K&R 形式の関数定義
  (hash_log2.c、hsearch.c、db.c。一覧の 5 の
  3つ目で、言語側の最大の壁)

## 2026-12-25 前方構造体 typedef (段5)

本人の「前方構造体 typedef から行ってみよう」
を受けて、段4で分かれた壁のうち 6 ファイル分
(hash.h の `typedef struct _bufhead BUFHEAD;`)
を実装した。SQLite の最大の壁 (202件) と
共通する形である。

- 未完成タグの登録と後からの完成を実装した
  (C17 6.7.2.3)。`typedef struct タグ 名前;`、
  `struct タグ;` の前方宣言、定義前のタグへの
  ポインタ (変数・構造体メンバ・引数・
  戻り値・関数ポインタ署名) を受け、
  `struct タグ { ... };` で同じタグ番号の
  まま完成させる。相互参照
  (`struct A { struct B *b; };` と
  `struct B { struct A *a; };`) も通る。
  union も同じ。完成前後の同一性はタグ番号で
  保たれるので、typedef の再定義判定
  (名目上の型) は完成の前後で同じ結果に
  なる。typedef 名経由の大きさは使用時点で
  引き直す (前方 typedef の時点では 0)
- 実体は完成後だけ: 未完成の値の変数・配列・
  sizeof (型と式の両方)・メンバアクセス・
  値メンバ、未完成を値で受ける/返す関数の
  定義はエラー。宣言だけ (プロトタイプ) は
  未完成の値の引数・戻り値でも受ける。
  extern の値宣言も同じ扱いにした (置き場の
  スロット数が宣言時点で決まるため)
- 途中で見つけた退行も直した: chmod 束で
  `UINT_MAX` がキャスト形になり、db.h の
  `#if UINT_MAX > 65535` が評価できなくなって
  いた。`0xffffffffU` の形に変えた

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31。6 ファイルは BUFHEAD を
越えて、次の壁は hash.h の
`#define NCACHED 32` の行内にある複数行
コメント (コメントの2行目が本文に残る) で
止まる。残りは queue マクロの匿名構造体
メンバ 22、K&R 形式 3 で変わらない。

## 2026-12-25 匿名構造体メンバ (段6)

本人の「匿名構造体メンバも行ってみよう」を
受けて、段4で分かれた壁のうち 22 ファイル分
(mpool.h の `CIRCLEQ_ENTRY(_bkt) hq;`) を
実装した。壁の実体は二重だった。

- コンパイラ側: 宣言自体は前から読めていたが、
  内側の定義のメンバがメンバ表の中で外側の
  メンバの間に割り込み、「タグのメンバは表の
  中で連続している」前提が崩れて
  `bkt->hq.cqe_next` が引けなかった。メンバ表に
  所有タグ (smem_owner) を持たせ、引き・
  初期化子・再定義の比較を所有タグ方式に
  変えた。あわせてタグつき定義をメンバの型に
  する形 (`CIRCLEQ_HEAD(_lqh, _bkt) lqh;` と
  配列の `hqh[HASHSIZE]`)、union / enum の
  定義つきメンバ、入れ子、配列メンバ、
  ローカル初期化子の入れ子を受ける。
  匿名の型は合成タグ (`__anon` + 番号) で
  定義のたびに別の型。同じ構成の再定義では
  合成タグの違いを形の比較で吸収する。
  C11 の名前自体が無い匿名メンバは対象外
  (SQLite 側の26件は別物)。入れ子で
  struct_def_no_semi が上書きされる問題と、
  `(&mp.lqh)->cqh_first` の形 (queue マクロが
  展開する) の型追跡も直した
- libc 側: mpool.h の `#include <sys/queue.h>`
  は iwac libc 側に解決され、そちらには
  CIRCLEQ 系マクロ自体が無かった (SLIST の
  簡略形だけ)。sys/queue.h に CIRCLEQ 一式を
  BSD queue(3) の仕様どおりの形で自作で足し
  (libc 0.20.0、man queue)、あわせて
  sys/types.h に caddr_t を足した
  (btree.h の bt_cmap が次の壁だった)

再実測 (同じ31ファイル、`--elf --caps big`):
通過 1/31。bt_debug.c が初めて通った。
残りは hash.h の複数行コメント 6 ファイルと、
K&R 形式の関数定義 24 ファイル。言語側の
壁は実質 K&R と複数行コメントだけになった。
その先は型の幅 (配置) と、リンク・実行側の
mmap 書き戻し等が残る。

## 2026-12-25 複数行コメント (段6)

本人の「複数行コメントは、単独で対応しちゃ
おうか」を受けて実装した。壁の正確な形は
hash.h の構造体の中の

```c
#define NCACHED 32          /* number of bit maps and spare
                             * points */
    int spares[NCACHED];
```

で、指令行の中で始まったブロックコメントが
次の行へ続き、2行目が本文に残っていた。

- コメントは空白1つと同じ扱いにする
  (C17 5.1.1.2 翻訳フェーズ3)。複数行
  コメントの中の改行は指令行の終わりにならず、
  閉じた行の残りも同じ指令に属する
  (`#define A 1 /* x` の次の行の `y */ + 2`
  は本体 `1 + 2` になる)
- 指令のトークンの区切りでもコメントを空白と
  して飛ばす (行頭のコメントの後ろの `#`、
  `#` と指令名の間、`#define` と名前の間、
  引数名の並び、`#include` とパスの間)。
  ただしマクロ名と `(` の間のコメントは空白
  なのでオブジェクト形式になる
- `#define` 本体ではコメントを空白1つに
  置き換え、// コメントは本体に入らない。
  コメントの長さは本体の上限 (511文字) に
  数えない。文字列・文字リテラルの中の
  コメントの始まりは数えない
- 指令行の残り (末尾のコメント等) も複数行
  コメントを越えて読み飛ばす。関数マクロの
  呼び出しの範囲取りと実引数の切り分けでも
  コメントの中の括弧・コンマを数えない
- 閉じていないブロックコメントは、本体・
  指令行・#if・本文のいずれでもエラー
  (従来は #define 本体では黙って通っていた)

再実測 (同じ31ファイル、`--elf --caps big`):
通過はまだ 0/31。hash 系の6ファイルは複数行
コメントを越えて K&R 形式の関数定義で止まる
形に進んだ。壁は queue マクロの匿名構造体
メンバ 22、K&R 形式 9 に分かれる。

## 2026-12-25 K&R 形式定義 (-std 段1)

本人の「定義の読み方だけ対応しよう。
暗黙intは、なんかよくなさそう」を受けて、
K&R 形式の関数定義の読み方だけに対応した
(doc/std-option-design.md 段1)。C89〜C17
(既定を含む) で受けて定義ごとに警告し、
C23 でエラー。暗黙 int (戻り値・引数の
型宣言・変数の型の省略) はどのモードでも
受けない。読み取った型はプロトタイプ付き
定義と同じ内部表現に落とす。引数昇格
(char / short→int、float→double) は、
iwac の plain な char / short / int が
全部8バイトで float 型が無く double
だけのため、現行表現では何もしない
(意味はソースコメントと man に明記し、
char / short / double の受け渡しを
テストで固定)。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89`、c17 も同じ): 通過 1/31
(hash_log2)。段6時点の 0/31 から、初めて
1ファイルが全部通った。K&R で止まっていた
9ファイルは定義の壁を越え、それぞれ次の
壁で止まる (hash / hsearch / db は
errno・O_EXLOCK 等の未定義の名前、
hash_bigkey は `&(bufp->page)` の形、
hash_buf は `((bp))->prev` のメンバ
アクセス、hash_func は switch の外の
case、hash_page は文の形、ndbm は
MAXPATHLEN)。残り22ファイルは queue
マクロの匿名構造体メンバで止まるまま
である。K&R 警告は合計10件出た。
`-std=c23` では通過 0/31 で、9ファイルは
C23 エラーになる。

## 2026-12-25 再実測 (main 844c19c)

匿名構造体メンバと K&R 形式定義が両方
main に入った形 (844c19c、libc 0.20.0) で
再実測した。`--elf --caps big -std=c89`
(c17 も同じ) で通過 6/31 (hash_buf、
hash_log2、bt_debug、bt_get、bt_page、
rec_utils)。K&R 警告は合計31件。
`-std=c23` では 1/31 (bt_debug のみ)。

残り25ファイルの壁は、大きい順に:
`->` メンバへの複合代入 9 (代表は F_CLR
マクロの `(p)->flags &= ~(f)`。変数と
`.` メンバへの `&=` は通る)、libc に無い
名前 6 (errno、LITTLE_ENDIAN、
O_EXLOCK / O_SHLOCK、MAXPATHLEN 等)、
構造体の代入 2 (bt_search、rec_search)、
未定義関数の呼び出し 2 (M_32_SWAP
マクロ、abort)、その他 1件ずつ
(`&(bufp->page)`、switch 外の case、
for 更新部の `*p++ = ch` 等)。

通過ファイルは ET_REL オブジェクトになるが、
未解決シンボルに宣言だけの関数も全部並ぶ
形で、リンクの可否はまだ測れない。型の幅
(plain short / int が8バイト) の配置問題は
通過数とは別に残る。

## 2026-12-25 複合代入の対応後

`->` メンバへの複合代入を実装した。
根は文の先読み分類と二項演算子の段が
複合代入の頭 (`&=` の `&` 等) を食う形で、
括弧つき `(p)->flags &= ~(f)`、メンバへの
`<<=` / `>>=`、要素と `*p` への複合代入文、
式としての複合代入が止まっていた。
変数以外の左辺は専用ノード
(NODE_CASSIGN) にし、住所を1回だけ作って
古い値を読み、住所と古い値を退避してから
右辺を評価する (C17 6.5.16.2、左辺評価
1回。`a[i++] += 1` と基底の呼び出しで
確認)。double・ビットフィールド・char の
折り返し・ポインタメンバの歩幅も含む。
基底が関数呼び出しの文
(`getp()->f += 1;`) は通常の代入文と同じく
まだ受け付けない (式の中では書ける)。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89`、c17 も同じ): 通過 13/31
(6/31 から)。K&R 警告は合計56件。
`-std=c23` では 1/31 のまま。残り18の壁は
libc に無い名前 (errno、LITTLE_ENDIAN、
O_EXLOCK / O_SHLOCK、MAXPATHLEN 等)、
構造体の代入 2、キャスト越しの書き込み文
(`*(u_int32_t *)dest = ...`) 3、
未定義関数の呼び出し 2、その他
(`&(bufp->page)`、switch 外の case、
for 更新部の `*p++ = ch` 等) である。
型の幅の配置問題は通過数とは別に残る。

## 2026-12-25 libc の名前・キャスト越し書き込み・構造体の代入・Duff's device (BDB段8)

本人の「ない名前、たそう」「入れよう」
「これは便利だね。入れよう」を受けて、
残りの壁をまとめて片付けた。

libc の名前の補充 (libc 0.21.0):

- fcntl.h: O_ACCMODE、O_EXCL (既にあれば
  EEXIST。存在確認と作成の間に原子性は
  無い)、O_SHLOCK / O_EXLOCK (BSD 拡張。
  OS に flock 相当が無いので open は黙って
  無視せず ENOSYS で失敗する。ロックの
  約束を黙って落とさないため)、
  F_GETFD / F_SETFD / FD_CLOEXEC と fcntl
  (FD_CLOEXEC は libc の表で持ち、子起動で
  実際に閉じるのは OS 対応待ち)
- machine/endian.h と endian.h:
  LITTLE_ENDIAN / BIG_ENDIAN / PDP_ENDIAN /
  BYTE_ORDER (RISC-V はリトルエンディアン
  固定)。sys/param.h と sys/types.h からも
  見える (hash_page.c は sys/param.h を
  include せずに BYTE_ORDER を使うため)。
  sys/param.h に MAXPATHLEN (1024、
  PATH_MAX と同じ)
- errno.h: EFTYPE (79、OpenBSD の並び)。
  errno 自体は既に実変数としてあった
  (止まっていたのは O_ACCMODE 等の名前)
- stdlib.h: abort (libc/abort.c)。OS に
  SIGABRT が無いので raise は失敗し
  _exit(128 + SIGABRT) で終わる。
  signal.h に SIGABRT (6)

キャスト越しの書き込み文
(`*(u_int32_t *)dest = ...;`、3ファイル):
文の先読み分類が相手の '(' で始まる形を
見分けられず、parse_stmt の * の道も相手を
変数か数に限っていた。相手が '(' で始まる
形は代入式としてそのまま読む形にした。
while 本体1文・for 更新部・複合代入も同じ
道で、書く幅はキャスト先の型で決まる
(uint32_t なら4バイトで確認)。

構造体の代入 (`t->bt_cur = e;`、2ファイル):
丸ごとコピー自体は v45 で入っていて
(変数・メンバ・要素・*ポインタ、値渡し・
戻り値も)、実際に止まっていたのは
BT_CLR マクロの `t->bt_sp = t->bt_stack`
だった。配列メンバそのものを構造体の値と
誤判定していたので、先頭要素へのポインタ
に化ける形に直した。連鎖代入
(`z = y = x;`) も受け付けるようにした。
構造体の代入を式の値として使う形
(`(y = x).a`、引数に直接書く形) は
受け付けない。

Duff's device (hash_func.c の hash3):
case は文ではなくラベルで、switch の { }
の中なら do ループの中でも置ける。飛び先が
ループの中にあると途中から実行が始まり、
2周目からは先頭から回る。速さの理由は
ループ回数判定を8回に1回に減らすことで、
1980年代は効いたが、今はコンパイラが
自動で同じことをし memcpy の方が速い。
新規に書く形ではないが古いコードに残る。
iwac は、入れ子の文の中で見つけた
case / default を控えて空の case 群として
足し、生成側が文の並びの中の印で飛び先を
確定する形で受け付けた。len 0〜20 で
数えた回数が len と一致することを確認。

同じ「その他1件ずつ」の壁も含めた:
`&hashp->tmp_buf[len]` (&ポインタメンバ[i]。
&*式 は式そのものとして受ける) と、
for 更新部の `*p++ = ch` (更新部を代入式
として読む)。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89`、c17 も同じ): 通過 21/31
(13/31 から)。K&R 警告は合計89件。
残り10の壁は、__DBINTERFACE_PRIVATE を
定義しないと出てこない BDB 自身の宣言・
マクロ (M_32_SWAP / M_16_SWAP 3、
__hash_open / __bt_open / __dbpanic の
プロトタイプ 5) が大半で、他は for 更新部の
メンバ代入 (hash.c) と bt_utils.c の
かっこの形。-D オプション (プリプロセッサ
段3の隣接項目) が入ると前者は消える見込み。
型の幅の配置問題は通過数とは別に残る。

## -D / -U 実装後の再実測 (2026-12-25)

プリプロセッサ段3の -D / -U を実装
(branch preproc-d-option、bdb-libc-names の
上)。値なしは 1、関数マクロ形式も受ける。
再定義はコマンドライン側が絡む場合だけ
警告して置き換える (gcc 互換)。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89 -D__DBINTERFACE_PRIVATE`、c17 も
同じ): 通過 26/31 (21/31 から)。K&R 警告は
合計123件。-D なしでは 21/31 のまま、
c23 は 1/31。

残り5の壁:

- hash.c: for 更新部のメンバ代入
  (`bucket++, hashp->cndx = 1`)
- hash_page.c / bt_open.c: libc に
  sigset_t / sigfillset / sigprocmask が
  無い (名前の補充の続き)
- bt_utils.c: 関数ポインタメンバの
  間接呼び出し `(*t->bt_cmp)(k1, &k2)`
- db.c: 引数なし関数ポインタへの
  キャスト `(int (*)())__dberr`

型の幅の配置問題と、リンク・実行
(mmap 書き戻し等) は通過数とは別に残る。

## for の欄の式・カンマ演算子・関数ポインタ (2026-12-25)

本人の「入れる」「これらも入れよう」を受けて、
残りの壁のうち sigset_t 一式 (OS 側の syscall
の形待ち) 以外を片付けた。branch
for-update-assign (preproc-d-option の上。
マージ順序は bdb-libc-names →
preproc-d-option → for-update-assign)。

for の欄 (BDB段9): hash.c の
`for (bucket = hashp->cbucket; ...;
bucket++, hashp->cndx = 1)` で止まっていた。
根は、更新部だけが「変数への代入と ++/-- と
*先」の専用の読み方で、初期化部は文として
読むためカンマで繋げる形が変数代入の後だけ、
条件部はカンマ演算子が読めなかったこと。
実測した範囲は、更新部でメンバ・要素・
複合代入・呼び出し・メンバの後置が不可、
初期化部でメンバ・要素・*p・呼び出し・
後置の後のカンマが不可、条件部のカンマが
不可、かっこの中のカンマが不可、だった。

3つの欄をどれも式として読む形にした
(C17 6.8.5.3)。初期化部だけは宣言でもよく、
typedef 名・struct / union / enum で始まる
宣言も受ける。カンマ演算子 (C17 6.5.17) は
NODE_COMMA として、for の3つの欄とかっこの
中で読む。引数・添字・初期化子のカンマは
区切りなので、式の最上位には載せていない。
文の頭のカンマ式は変数代入で始まる形だけ、
while / if の条件と return のカンマは
かっこで囲んだ形だけ、という範囲が残る。
未宣言の名前への代入を初期化部・更新部で
その場で変数にする従来の形と、putc は
残した。構造体の丸ごと代入もカンマの左に
書ける。

関数ポインタ (BDB段10): bt_utils.c の
`(*t->bt_cmp)(k1, &k2)` は、後置の型追跡が
*メンバ の署名を見ていなかったので止まって
いた。メンバ・要素・呼び出し結果・キャスト
結果の * でも署名を追う形にした。
db.c の `(int (*)())__dberr` は、関数
ポインタへのキャスト自体が読めず、引数の
型を書かない形も断っていた。抽象宣言子
`(*)(引数)` のキャストと、typedef した
関数ポインタ型へのキャストを受ける形にし、
() は「引数の型を書かない」署名
(variadic 欄の 2) として、呼び出しの引数の
数を検査せず、どの署名へも代入でき、
渡し方は通常のレジスタ渡しにした。宣言や
メンバの型の `int (*fp)();` も同じ道で
受ける。プロトタイプ付き同士の署名の
食い違いと引数の数は従来どおりエラー。

容量: 03-gen 断片の命令が最終 24,552
(圧縮前は上限超え) になり、cap_insts を
frag / std とも 24,576 から 26,112 へ上げた
(実測に合わせる流儀)。02-parse 断片の
nodes は 12,672 / 12,800 で余り 128。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89 -D__DBINTERFACE_PRIVATE`、c17 も
同じ): 通過 28/31 (26/31 から)。bt_utils.c
と db.c が通り、hash.c は次の壁
`hashp->dir[i] = ...` (メンバの先の要素への
書き込み文) まで進んだ。K&R 警告は合計
131件。-D なしでは 22/31、c23 は 1/31。

残り3の壁:

- hash.c: メンバの先の要素への書き込み文
  (`hashp->dir[i] = &store[...]`)
- hash_page.c / bt_open.c: libc に
  sigset_t / sigfillset / sigprocmask が
  無い (OS 側の syscall の形待ち)

## sigset_t / sigprocmask 実装後の再実測 (2026-12-25)

libc に sigset_t 一式と sigprocmask を実装
(branch sigset-libc、preproc-d-option の上、
libc 0.22.0)。実体はカーネルの sig_mask
(syscall 85、KosabaOS main 8c82219) で、
マスク中のシグナルは保留として覚えられ
解除時点で届く。SIGKILL は止められない。
sigset_t の内部表現はビット列そのもの
(ビット位置 = シグナル番号)。

その次に hash_page.c / bt_open.c の壁として
mkstemp が出てきたので、合わせて実装した
(libc/file.c、man/mkstemp.md)。BDB は
シグナルを止めた状態で一時ファイルを作って
すぐ unlink する形で使う。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89 -D__DBINTERFACE_PRIVATE`、c17 も
同じ): 通過 28/31 (26/31 から)。K&R 警告は
合計127件。-D なしでは 21/31 のまま、
c23 は 1/31。

残り3の壁:

- hash.c: for 更新部のメンバ代入
  (`bucket++, hashp->cndx = 1`。
  branch for-update-assign で対応中)
- bt_utils.c: 関数ポインタメンバの
  間接呼び出し `(*t->bt_cmp)(k1, &k2)`
- db.c: 引数なし関数ポインタへの
  キャスト `(int (*)())__dberr`

型の幅の配置問題と、リンク・実行
(mmap 書き戻し等) は通過数とは別に残る。

## メンバの先の要素への書き込み文 (2026-12-25)

合流後の main (2cd6b92) で再実測すると
通過 30/31 で、残りは hash.c の
`hashp->dir[i] = &store[i << hashp->SSHIFT];`
だけだった。同じ形を if の条件式の中に
書いた方 (hash.c:834) は通っていて、
文として書いた方 (926) で止まる。

根は、ポインタメンバの要素 `p->dir[i]` が
後置の段で `*(p->dir + i)` (NODE_DEREF)
として読まれるのに、文の先読み分類が
左辺としてメンバ (NODE_MEMBER) と
配列メンバの要素 (NODE_MELEM) しか
受けていなかったこと。式としての代入は
以前から NODE_DEREF を受けて住所への
書き込み (NODE_STORE) にしていたので、
文の側も同じ形に揃えた。複合代入は
住所を1回だけ作る NODE_CASSIGN のまま。

あわせて `p->dir[i]++` / `++p->dir[i]` も
止まっていたので、要素を表すノードの
判定に NODE_DEREF を加えた
(`(*p)++` / `++*p` も同じ道で受ける)。
生成側は要素の型タグを deref_etype で
辿る形にした (char の要素は1バイト幅、
ポインタの要素は歩幅つき)。二重添字
`p->rows[i][j] = 値;` も同じ形で通る。

再実測 (同じ31ファイル、`--elf --caps big
-std=c89 -D__DBINTERFACE_PRIVATE`、c17 も
同じ): 通過 **31/31**。K&R 警告は合計
138件。-D なしでは 22/31、c23 は 1/31。

コンパイルの壁はこれで無くなった。
型の幅の配置問題 (short / int が
8バイト) と、リンク・実行
(mmap のファイル共有・書き戻し等) は
通過数とは別に残る。

## リンク・実行実測と段12 (2026-12-26)

KosabaOS 側の実測で、BDB 1.85 は分割コンパイル
31ファイル + nori でリンクでき、hash / recno は
ゲスト (QEMU virt) で ALL OK だった。btree は
既存キー上書きで壊れた (alpha/beta/gamma 投入後
alpha 上書きで beta/gamma が空キー・空値)。
あわせてリンクの壁3件が見つかった。

切り分けの結果、btree の根は誤訳だった。
配列メンバにポインタ演算を2回続けると
(`q->a + i + 1`)、2回目の歩幅が要素サイズでなく
1バイトになる。bt_put.c の
`memmove(h->linp + index + 1, ...)` の宛先が
1バイト手前になり、linp のバイト列がずれていた
(bt_split.c、recno/rec_put.c にも同形)。
根は size_type_of が配列メンバの decay
(先頭要素へのポインタ化) を数えていなかったこと
で、大域配列 (NODE_ARRAY) と非対称だった。
NODE_MEMBER で smem_count > 0 のとき
sot_plevel を1つ増やす形に直した
(sizeof は expr_size が特別扱いするので不変)。

リンクの壁3件も直した。

1. nori の容量: MAX_OBJ 32 → 128 (控え配列8本も)、
   MAX_SEQ 4096 → 8192 (素直な52断片は宣言込み
   4,890件)。断片プロファイルの seq は 4096 のまま
   (build-frag.sh の置換を追随)。
2. extern 宣言が先にある関数ポインタ変数が
   UND のまま出る: 関数ポインタ宣言の経路が
   decl_define_var を通らず extern ビットを
   落としていなかった (hash_func.c の
   __default_hash)。2経路とも decl_define_var
   経由にし、extern + 初期値のエラーも揃えた。
3. nori が static 名を断片ごとに区別しない:
   私用 sym の持ち主オブジェクトを控え
   (sym_priv_obj)、大域の検索は私用を飛ばし、
   パスB は LOCAL を持ち主で引く形にした。
   順序によっては黙って誤結合していた
   (hash.c の static hdestroy と hsearch.c の
   大域 hdestroy)。

再実測 (回避策なし、素直な52断片分割:
テスト1 + BDB 31 + libc 20): リンク成功
(ELF 353,474バイト)。QEMU virt ゲストで
/tmp、/mnt/sd とも hash / btree / recno
ALL OK (200件 + 上書き + seq 203件 + del +
開き直し)。テストは test.sh「BDB段12」。
BDB の同梱判断はこの後。
