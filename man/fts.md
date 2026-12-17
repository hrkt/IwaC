# fts - ディレクトリの木を辿る

## Synopsis

```c
#include <fts.h>

FTS *fts_open(char **path_argv, int options,
              int (*compar)(const FTSENT **, const FTSENT **));
FTSENT *fts_read(FTS *ftsp);
FTSENT *fts_children(FTS *ftsp, int options);
int fts_set(FTS *ftsp, FTSENT *p, int instr);
int fts_close(FTS *ftsp);
```

## Description

fts_open は、NULL で終わるパスの一覧を根として
木を開く。compar は子リストの並び順を決める
比較関数で、要素へのポインタのポインタを受け取る。
NULL なら並べ替えない。

fts_children は子リストを返す。fts_read を始める
前は根の一覧、ディレクトリを返した直後はその
子の一覧になる。リストは fts_link でつながる。

fts_read は要素を先行順に 1 件ずつ返す。
ディレクトリは降りる前に FTS_D、降りた後に
FTS_DP で返る。終わったら NULL で、errno は 0。

fts_set に FTS_SKIP を渡すと、そのディレクトリへ
降りない。fts_close は木全体を解放する。

FTSENT の主な中身:

- fts_name — 要素名 (根は引数のまま)
- fts_path — 根からのパス
- fts_info — FTS_D / FTS_F / FTS_NS など
- fts_level — 深さ (根は FTS_ROOTLEVEL = 0)
- fts_statp — stat の結果
- fts_errno — FTS_NS / FTS_DNR のときの理由
- fts_number / fts_pointer — 利用側が自由に使う

オプションは FTS_PHYSICAL、FTS_LOGICAL、
FTS_COMFOLLOW、FTS_SEEDOT ("." と ".." も返す)、
FTS_NOSTAT を受け付ける。

## 割り切り

- 子リストは降りる時に作る (遅延構築)。
  降りない枝は読まない。作った分は fts_close
  まで保持するので、辿った範囲のメモリは使う
- シンボリックリンクが無いため、FTS_LOGICAL と
  FTS_COMFOLLOW は受け付けるだけで、循環検出
  (FTS_DC) も起きない
- FTS_NOSTAT / FTS_NAMEONLY では子の stat を
  取らず、種類は readdir の情報で決める。
  fts_info はディレクトリが FTS_D、それ以外は
  FTS_NSOK で、fts_statp は 0 のまま
- fts_set は FTS_SKIP と FTS_NOINSTR のみ。
  FTS_AGAIN / FTS_FOLLOW は EINVAL
- 名前は 255 バイトまで。OS 側の制約で実際は
  31 バイトまでしか来ない

## Standards

POSIX には無く、BSD の fts(3) に寄せたもの。
ls が使う範囲を実装してある。
