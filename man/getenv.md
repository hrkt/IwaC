# getenv(3)

## 名前

getenv, setenv, unsetenv, putenv, clearenv,
environ - 環境変数

## 書式

```c
#include <stdlib.h>

extern char **environ;
char *getenv(char *name);
int setenv(char *name, char *value, int overwrite);
int unsetenv(char *name);
int putenv(char *string);
int clearenv(void);
```

## 説明

環境は実行単位ごとに起動時に渡される
`NAME=value` 文字列の並びである。入口 ABI は
a0 = argc、a1 = argv、a2 = envp で、libc の
スタートアップ (`kosaba_init`、libc/env.c) が
envp を libc 所有の表へ写して `environ` に
する。envp = NULL (古いカーネル、ベアメタル
出力) は空の環境として扱う。子の変更は親へ
戻らない。

`environ` は NULL 終端の `NAME=value` 文字列
配列を指す。スタートアップ前は NULL で、
getenv 等は空の環境として扱う。

`getenv` は name の値を返す。無ければ NULL。
name が NULL、空文字列、`=` を含む場合も
NULL。返したポインタは、次の setenv /
unsetenv / putenv / clearenv で無効になり
得る。

`setenv` は name に value を入れる。文字列の
写しを取る。既にあって overwrite が 0 なら
何もせず 0 を返す。name が空または `=` を
含む場合、value が NULL の場合は errno に
EINVAL を入れて -1。

`unsetenv` は name を消す。無くても 0。
name が空または `=` を含む場合は EINVAL で
-1。

`putenv` は `NAME=value` 形式の string を
入れる。`=` の無い string はその名前を消す。
string が NULL、空、`=` で始まる場合は
EINVAL で -1。

`clearenv` は環境を空にする。

子起動の口 (`libc/kosaba.h` の kosaba_exec /
kosaba_exec_argv / kosaba_job_run /
kosaba_job_run_argv) は、現在の `environ` を
明示的に子へ渡す。setenv で変えた分も子に
見える。

environ を使うプログラムはレシピに
`libc/env.c` を足すこと。足さないプログラムは
従来どおりで、environ は NULL のままになる
(その場合の子起動は、カーネルが起動時環境を
引き継ぐ)。全プログラムへ強制しないのは、
environ を使わないプログラムまで太らせない
ためである (mv の翻訳単位がノード数上限に
当たった実測による)。

## 戻り値

setenv / unsetenv / putenv / clearenv は
成功で 0、失敗で -1 (errno は EINVAL か
ENOMEM)。

## 準拠

getenv / setenv / unsetenv は POSIX に準拠
する。putenv / clearenv は POSIX 2024 / BSD
の形に寄せた。割り切りは次のとおり。

- **putenv は写しを取る**。POSIX では渡した
  文字列自体が環境の一部になり、呼び出し側は
  書き換えてはならない。ここでは写しを取る
  ので、呼び出し側は文字列を自由に書き換え・
  解放できる代わり、文字列を書き換えても
  環境は変わらない。所有権の追跡を持たない
  ための割り切りである
- 名前の規則は「空でない、`=` を含まない」
  だけを見る。`[A-Za-z_][A-Za-z0-9_]*` の
  形でない名前も libc では受け付けるが、
  カーネルは子起動時にその形でない環境を
  弾くので、子へは渡らない
- 利用者が `environ` へ自分の表を代入した
  場合、次に setenv 等を呼んだ時点で文字列
  ごと所有表へ写してから操作する。元の表は
  触らない。`environ = NULL` の代入後の
  振る舞いは未定義
- 値に改行を含む環境も保持できるが、env
  コマンドの表示は崩れる
- `setlocale("")` はまだ環境を読まない
  (locale 接続は段2。man setlocale)
