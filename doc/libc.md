# libc — 標準名の小さい C ライブラリ (設計)

## なぜ作るか

libdashi は「Libc とまでは言わない」共通関数の
束として、名前を ds_ で揃えてきた
(doc/libdashi.md)。その線引きの外側に、
標準名 (printf / strlen / fopen …) の層を
作る。動機は2つ:

- **移植を安くする**: wc (OpenBSD wc.c) の
  ような既存コードは printf と書いてある。
  標準名と標準ヘッダがあれば、読み替えなしに
  通る見込みが立つ。printf すら無いのは
  残念、というのが出発点 (2026-12-12)
- **手組みをやめる**: nami / karei / 道具
  プログラムが文字列組み立てと数値整形を
  毎回手で書いている。浮動小数点段2の
  表示変換 (%f) も将来ここに乗る

要は、gcc でも Turbo C でも printf は
printf で、同じ気分でソースが書ける、という
当たり前を IwaC の上にも持ってくること
(2026-12-12、ユーザー)。違い (int がワード、
関数マクロが無い等) は下に隠して、表面の
書き味を揃えるのがこの層の仕事になる。

部品は揃っている: 可変長引数 (v66) で
printf が IwaC 自身で書け、数値整形の
下地 (ds_dec / ds_hex) もある。

## 参照する仕様の方針 (2026-12-15)

- POSIX で定義があるものは、まず POSIX を
  参考にする。その時点の言語仕様で合わせ
  られる範囲は合わせる (例: open の可変長
  引数)
- POSIX にない機能は、BSD 系のユーザーランド
  を参考にする (例: util.h の fmt_scaled、
  err.h の warn / err)

この「参考」はクリーンルーム方針
(`doc/clean-room.md`) の範囲で、仕様・振る舞いの
確認まで。libc は全部独自実装で、実装ソースの
写しはしない。参照した仕様と節は、設計メモと
ソースコメントに残す。

## 線引き

- **libdashi はそのまま**: ds_ の純粋関数と
  フォント。ホストでもコンパイルできる
  性質 (nori / Misoni / Asari のホスト
  ビルド) は libdashi 側の価値として残す
- **libc は KosabaOS 向け専用**: 標準名は
  ホストの glibc と衝突するので、libc の
  ソースは iwac --kosaba でだけ訳す。
  移植プログラムは元々 OS の上でしか
  動かないので、これで困らない
- **下地は kosaba_lib / rt のまま**: fd の
  世界 (open / read / write / close) は
  既存の受け口に乗る。libc はその上に
  標準の顔を付ける層
- **iwac 本体は対象外** (libdashi と同じ):
  本体は decls.c の自前宣言のまま

## 形

- 置き場は iwac リポジトリの `libc/`。
  ヘッダ (`stdio.h` / `string.h` /
  `stdlib.h` / `ctype.h` / `stddef.h` /
  `stdint.h`) とソース (`stdio.c` /
  `string.c` / …) を置く
- 消費の形は libdashi と同じ: 一括コンパイル
  では入力に libc のソースを足し、分割では
  オブジェクト化して nori でつなぐ。
  #include は v51 で入っているので、
  プログラム側は `#include <stdio.h>` と
  書ける (探索経路の約束は実装時に決める)
- libc のソース自体は IwaC のサブセットで
  書く (関数マクロと #if は使えない前提。
  ヘッダも同じ制約で書く: NULL は
  `#define NULL 0`、EOF は `#define EOF -1`
  で足りる)

## 型の約束 (LP64)

IwaC は LP64 (char 1 / short 2 / int 4 /
long・long long 8 バイト、設計は
doc/int-width-design.md) である。
printf の整数変換は引数の置き場
(8 バイトのスロット) をそのまま読む。
int は符号拡張、unsigned int は
ゼロ拡張した正規形で渡るので、%d / %u
でも %ld / %lu / %zu でも同じ形で読める。
長さ修飾子 (h / hh / l / ll / z / j / t) は
受け付けて、%hd / %hhd の切り詰めはしない。
移植コードの %ju や %zu がそのまま通る形に
する。size_t / ssize_t / off_t は long 幅の
typedef とする。

## 段取り

### 段1: printf 一族と文字列

- ヘッダの宣言一式 (上の6つ)
- printf / fprintf (fd 直結の最小形) /
  snprintf / sprintf / vsnprintf。
  変換は %d %i %u %x %X %o %c %s %p %%、
  フラグは - 0 + 空白 #、幅と精度
  (数値と * の両方)。%f は浮動小数点段2の
  ときに足す
- puts / putchar
- string 基本: strlen / strcpy / strncpy /
  strcat / strcmp / strncmp / strchr /
  memcpy / memmove / memset / memcmp
- stdlib 最小: atoi / exit / abs
- ctype 最小: isdigit / isalpha / isspace /
  tolower / toupper

### 段2: FILE (実装済み、2026-12-13)

目安は「wc を移植するのに足りる最低限」
(2026-12-13、ユーザー)。malloc は段2から
外して後の段にした (wc は使わない)。

- FILE は fd と小さいバッファを持つ構造体。
  stdin / stdout / stderr、fopen / fclose /
  fread / fwrite / fgetc / getchar / fgets /
  fputc / fputs / fflush / ferror / feof /
  fseek / ftell。fprintf / printf / puts /
  putchar は FILE 経由
- warn / warnx / err / errx (err.h) と
  errno / strerror (errno.h)、getopt
  (unistd.h)、setlocale の受け口 (locale.h)
  もこの段で足した (wc が使う)
- 前提として KosabaOS 側の stderr/fd 設計
  段1 (fd 0/1/2 予約、write(1/2) は
  コンソール経路、dup2=18、fd_kind=19) が
  先に入った。Nish のリダイレクトは OS 側
  段2で未実装

### 段3: wc で受け入れ確認 (実装済み、2026-12-13)

OpenBSD wc.c の移植が userland/ports/wc/wc.c
(当初 v1.12、2026-12-21 に最新版 v1.32 へ差し替え)。
適応点はファイル冒頭に書いた。

### 段4: malloc 一族 (実装済み、2026-12-13)

ヒープの供給は libc 内の静的アリーナではなく、
OS 側にまず手を入れることにした
(2026-12-13、ユーザー)。KosabaOS 段1で
匿名 mmap (syscall 24/25) が入り
(main 23da153)、libc はその上に載せた。

- sys/mman.h: POSIX の形の mmap / munmap。
  使えるのは addr = NULL、
  MAP_PRIVATE | MAP_ANONYMOUS、fd = -1 の
  組み合わせだけ。受け口は kosaba_io.c
- malloc.c: 256KB 単位のチャンクを mmap で
  取り、boundary tag 式の free list で配る。
  16 バイト整列、解放時は前後と合体。
  128KB 以上は mmap 直取りで free が munmap。
  チャンクは OS へ返さない (終了時に OS が
  回収する)。malloc(0) は最小ブロック、
  realloc(p, 0) は free して NULL
- sbrk は OS に無い。移植コードが要求したら
  libc 内で mmap アリーナの上に模倣するかを
  その時に決める
- #define の上限が libc のヘッダ群で 64 に
  当たったため、v72 で 256 へ緩和した
  (doc/define-limit.md)。定数は定数の名前で
  書く (2026-12-13、ユーザー)

## テスト

test.sh に節を足し、`./test.sh --only` で
部分実行できる形にする。snprintf の書式
マトリクスはバッファを期待文字列と比べ、
printf は標準出力への印字を check_tail で
見る。書式の期待値はホストの glibc と
食い違わない範囲で選ぶ (引数の置き場の約束が
効く所は除く)。

## 決める点

- ヘッダの探索経路: `-I` で解決済み
  (段1の実装記録)。Misoni のマニフェストにも
  `-I` 行を足した (2026-12-13、先頭マッチ・
  複数指定・書いた順に探す) ので、置き場は
  マニフェストに書けばよい。自動リンクと
  既定経路は配布と合わせて後の段
- FILE のバッファ方針: 解決済み (段2の
  実装記録)
- malloc の置き場: 解決済み (段4。libc の
  malloc.c、土台は OS の匿名 mmap)
- KosabaOS 側への配布 (ヘッダとオブジェクトを
  /sd に置く等) は KosabaOS チャットの領分。
  ここでは iwac リポジトリ側の形までを決める

## 段1の実装記録 (2026-12-12、branch `libc`)

段1を実装した。入門 C 言語の hello world
(`#include <stdio.h>` + printf) がそのまま
書ける (examples/hello-libc.c)。

- ヘッダ: stdio / string / stdlib / ctype /
  stddef / stdint / stdarg の 7 つ。
  stdarg.h は va_list の typedef だけ
  (va_start 等は組み込み)
- ソース: stdio.c (書式エンジン fmt_core。
  出力先は struct fmt_out で切り替え、
  snprintf の切り詰めと戻り値は標準の約束)、
  string.c、stdlib.c (atoi / abs)、ctype.c
- OS への受け口は libc/kosaba_io.c に分けた
  (write / read / open / close / exit)。
  fd 1/2 はコンソール、が普通のプログラムの
  約束。kosaba_rt.c (fd 1 がファイルになる
  iwac 本体専用) とはリンクしない
- 探索経路の決める点は `-I <dir>` の追加で
  解決した (iwac 本体の変更。探す順は
  取り込む側のディレクトリ、カレント、-I)。
  自動リンクと既定の探索経路は、KosabaOS 側
  への配布と合わせて後の段で決める
- 検証: test.sh の libc 節 (hello world、
  -I 無しの失敗、KosabaOS 向け ELF、
  snprintf マトリクスと文字列系 73 件)。
  旧ビルドでは節が失敗することも確認した

実装中に見つけたコンパイラ側の件:

- `o->buf[o->len] = c` の形 (ポインタメンバの
  添字) が構文エラーになる。局所変数へ
  受けてから添字する形で回避した
- チェック 73 件を 1 つの main に並べると
  誤コンパイルする (72 件でも 74 件でも
  正常。途中の snprintf が壊れた結果を返し
  最後はハング)。インライン化 (v58) か
  レジスタ割り当て (v56 系) の相互作用を
  疑う。再現一式は保存済みで、修正は
  別トラック。テストは関数に分けてある

## 段2・段3の実装記録 (2026-12-13、branch `libc-file`)

FILE と wc 移植を実装した。

- FILE の実体は静的な表 (最大 8 本、
  バッファ 512 バイト)。malloc がまだ無い
  ため。stdin は読みバッファ、stdout は
  行バッファ、stderr はバッファなし、
  fopen したものはフルバッファ。exit と
  main からの戻り (kosaba_flush フック) で
  全部フラッシュする
- stdin / stdout / stderr は BSD と同じく
  マクロで表の要素を指す (ファイル範囲の
  初期化子がアドレス定数を受けないため)。
  変数の宣言は extern ではなく仮定義で
  書く (extern 宣言と定義が同じ TU にあると
  iwac が未代入扱いにする。errno / optind /
  __progname も同じ)
- kosaba_io.c は fd 1/2 の特別扱いを外し、
  write は全部システムコール 10 へ
  (OS がコンソールへ振り分ける)。open は
  O_CREAT で create (9) へ振り分ける。
  O_APPEND は既存の中身を消してしまう
  (OS に追記専用の口が無いための割り切り)。
  errno は呼び出しの種類から大まかに
  割り当てる (open 失敗は ENOENT 等)
- getopt は POSIX の素直な形 (短い
  オプションだけ、並び替えなし、"--" で
  終わり)。setlocale は当時受け口だけだったが、
  その後 C と C.UTF-8 の2ロケールを実体化した
  (設計は doc/locale-design.md、libc 0.14.0)。
  既定は C.UTF-8 で、wc の -m が文字数を数える
- wc は userland/ports/wc/wc.c。fstat の近道と -h
  (fmt_scaled) を外し、連鎖代入・(void)
  キャスト・コンマ区切りの宣言・条件の中の
  代入を分けて書いた。__progname は main の
  頭で argv[0] を入れる
- 検証: test.sh の libc 節に FILE / getopt /
  warn の検証と wc の実行 (2 ファイル +
  total、-l と無いファイルの warn、終了
  ステータス) を足した。fd の相手はメモリ
  FS のスタブで、write(1/2) は UART へ出る

実装中に見つけたコンパイラ側の件:

- 構造体ポインタを返す関数 (FILE *fopen) が
  v45 の構造体の値返し (sret) と取り違え
  られてエラーになっていた。v71 として
  直した (署名のポインタ段数を見て値返しと
  分ける)。test.sh に v71 節を足した
- #undef が無い。wc を main 改名で取り込む
  テストは、取り込みをファイルの最後に
  置いて回避した
