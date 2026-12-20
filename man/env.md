# env(1)

## 名前

env, printenv - 環境の表示と、環境を変えた
コマンド起動

## 書式

```
env [-i] [-u name]... [name=value]... [command [args ...]]
printenv [name]
```

## 説明

env は、command が無ければ現在の環境を
`NAME=value` の形で1行ずつ表示する。
command があれば、指定の変更を加えた環境で
command を起動し、終了を待つ。

- `-i` (または `-`): 空の環境から始める
- `-u name`: name を環境から消す。繰り返せる。
  `-uname` の形も可
- `name=value`: その変数を入れる。複数可
- `--`: 以降は command として扱う

printenv は、引数が無ければ環境を全部表示し、
name があればその値だけを表示する。無ければ
何も表示せず終了ステータス 1。

env と printenv は同じ ELF で、argv[0] の
末尾が printenv なら printenv として動く。

コマンド解決は Nish と同じ固定順序: 名前に
`/` があればそのまま、無ければ cwd、`/bin`、
`/usr/bin`、`/mnt/sd` の順に、名前そのまま
と名前 `.elf` 付きを試す。引数は argv 配列
形式 (job_run_argv) で渡すので、空白を含む
引数も1要素のまま届く。

## 終了ステータス

command の終了ステータスをそのまま返す。
起動できなければ 127。子が保護違反 (-2) や
シグナル (-(100 + 番号)) で終わった場合は
ステータスを表示して 1。使い方の誤りは 1。
printenv で name が無い場合は 1。

## 準拠

自作実装。名前は素の env / printenv で、
「素の名前 = 本物の移植」の約束の例外である
(dc / bc / gzip / diff / patch / tar と同じく、
インターフェース互換の薄い自作。主成果物は
libc の environ 一族で、これは副産物)。

POSIX の env (`-i`、`name=value`、command
起動) と BSD の `-u`、printenv の基本形に
寄せた。割り切りは次のとおり。

- `-0` / `--null`、`-C`、`-S`、`-v` 等の
  拡張オプションは無い
- オプションと `name=value` の順序は
  オプションが先。代入の後ろの `-i` 等は
  command 名として扱う
- PATH によるコマンド検索はまだしない
  (固定順序。PATH 環境化は段2)
- 値に改行を含む変数は表示が崩れる
- 起動できなかった理由 (無い、実行ビットが
  無い、不正な環境など) は分かれず、全部 127
