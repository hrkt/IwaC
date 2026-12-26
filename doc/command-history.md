# コマンド来歴一覧

状態: 一覧として新設 (2026-12-27、ユーザーの決定)。
「どのコマンドがいつ入ったか」をリリースノート的に
辿れるようにする置き場。iwac 本体の版は
`CHANGELOG.md`、libc の版は `libc/CHANGELOG.md`、
移植の版選択の理由は `doc/ports.md`、日々の経緯は
`doc/progress.md` が正本で、ここはその索引である。

## 更新の仕方

- コマンドを追加したら、下の時系列の表に1行足す。
  日付は導入コミットの日付、コミットは短縮ハッシュ、
  libc 欄はその時点で上がった libc の版 (上がって
  いなければ「—」) を書く。
- 同じ ELF が argv[0] で名前を変えるもの
  (gzip / gunzip / zcat、env / printenv 等) は
  名前ごとに1行書く。
- 差し替え・改名・置き場の移動は、元の行を消さず
  「差し替え・改名・移動」の節へ追記する。
- libc の関数一族を足したら、末尾の libc の表にも
  版と一緒に1行足す (詳細は libc/CHANGELOG.md)。
- 名前で引く表は時系列の表から作る。行を足したら
  両方に足す。

## 読み方

- 種別は「自作」(userland/own/) と「移植」
  (userland/ports/、出所は主に OpenBSD) の区別。
  素の名前の自作例外 (gzip / diff / patch / tar /
  dc / bc / env / printenv 等) も自作と書く。
- バージョン番号は 2026-12-18 に付いた
  (iwac 0.1.0 / libc 0.1.0、その後 iwac と libc は
  別管理)。それ以前の導入は libc 欄を「—」とし、
  段の名前で示す。
- 日付は導入コミットの日付で、main への取り込みや
  CHANGELOG の節の日付と1日ずれることがある。
- 移植の対象バージョン (RCS リビジョン等) は
  `doc/ports.md` の表が正本で、ここでは出所だけ書く。

## 時系列: コマンド

| 日付 | コマンド | 種別 | 出所・核 | libc | コミット |
|---|---|---|---|---|---|
| 2026-12-13 | wc | 移植 | OpenBSD usr.bin/wc (当初 4.6 v1.12) | — (段2・段3) | 7566c04 |
| 2026-12-15 | cat | 移植 | OpenBSD bin/cat (当初 4.6 v1.19) | — | 8a94680 |
| 2026-12-15 | head | 移植 | OpenBSD usr.bin/head (当初 v1.10) | — | a219a50 |
| 2026-12-16 | tail | 移植 | OpenBSD usr.bin/tail (v1.16 ほか) | — | 4549d5a |
| 2026-12-17 | ls | 移植 | OpenBSD bin/ls 段0 | — | bb41c7d |
| 2026-12-17 | echo | 移植 | OpenBSD echo | — | de023f9 |
| 2026-12-17 | tee | 移植 | OpenBSD tee | — | de023f9 |
| 2026-12-17 | tr | 移植 | OpenBSD tr | — | de023f9 |
| 2026-12-17 | cut | 移植 | OpenBSD cut | — | de023f9 |
| 2026-12-17 | uniq | 移植 | OpenBSD uniq | — | de023f9 |
| 2026-12-17 | true | 移植 | OpenBSD true | — | de023f9 |
| 2026-12-17 | false | 移植 | OpenBSD false | — | de023f9 |
| 2026-12-18 | fgrep | 自作 | 固定文字列検索 (userland/own/fgrep) | — | 204da25 |
| 2026-12-18 | od | 移植 | OpenBSD usr.bin/hexdump (argv[0] で od) | 0.3.0 | afc50fd |
| 2026-12-18 | kod | 自作 | 自作 od を改名して残したもの | 0.3.0 | afc50fd |
| 2026-12-18 | kill | 移植 | OpenBSD bin/kill | 0.5.0 | d879b5f |
| 2026-12-18 | ktime | 自作 | 実時間計測 (time の別名配置は KosabaOS 側) | 0.6.0 | 787cd34 |
| 2026-12-18 | cp | 移植 | OpenBSD bin/cp | 0.7.0 | 6d5a1b9 |
| 2026-12-18 | mv | 移植 | OpenBSD bin/mv | 0.7.0 | 6d5a1b9 |
| 2026-12-18 | rm | 移植 | OpenBSD bin/rm | 0.7.0 | 6d5a1b9 |
| 2026-12-18 | mkdir | 移植 | OpenBSD bin/mkdir | 0.7.0 | 6d5a1b9 |
| 2026-12-18 | rmdir | 移植 | OpenBSD bin/rmdir | 0.7.0 | 6d5a1b9 |
| 2026-12-19 | gunzip | 自作 | 核 libc/deflate.c の薄い利用者 | 0.8.0 | f6ebb0a |
| 2026-12-19 | zcat | 自作 | gunzip と同じ ELF、argv[0] 切り替え | 0.8.0 | f6ebb0a |
| 2026-12-19 | gzip | 自作 | 固定 Huffman 圧縮、同じ ELF | 0.9.0 | 4771536 |
| 2026-12-20 | diff | 自作 | 核 libc/diffseq.c (Myers 線形空間版) | 0.10.0 | 3c20837 |
| 2026-12-20 | patch | 自作 | 核 libc/patchcore.c | 0.11.0 | 38a7e2e |
| 2026-12-20 | tar | 自作 | 核 libc/tarcore.c、tar.gz は核同士を直接接続 | 0.12.0 | b3ffbe9 |
| 2026-12-20 | dc | 自作 | 核 libc/bignum.c + decnum.c | 0.13.0 | 45f5ea0 |
| 2026-12-20 | bc | 自作 | decnum 核、-l は bc.library | — (0.13.0 の段1) | 6e2ad5d |
| 2026-12-20 | env | 自作 | environ 一族と対、素の名前の自作例外 | 0.16.0 | 8311c5c |
| 2026-12-20 | printenv | 自作 | env と同じ ELF、argv[0] 切り替え | 0.16.0 | 8311c5c |
| 2026-12-24 | chmod | 移植 | OpenBSD bin/chmod (chown / chgrp / chflags の名前では実体が無くエラー) | 0.19.0 | f8cc807 |
| 2026-12-24 | basename | 移植 | OpenBSD usr.bin/basename | 0.19.0 | f8cc807 |
| 2026-12-24 | dirname | 移植 | OpenBSD usr.bin/dirname | 0.19.0 | f8cc807 |
| 2026-12-24 | yes | 移植 | OpenBSD usr.bin/yes | 0.19.0 | f8cc807 |
| 2026-12-24 | pwd | 移植 | OpenBSD bin/pwd | 0.19.0 | f8cc807 |

コマンド名は 37 個 (自作 13、移植 24)。
置き場は自作が `userland/own/` の10ディレクトリ、
移植が `userland/ports/` の24ディレクトリで、
名前の数との差は argv[0] 切り替えの分である。

## 名前で引く

| コマンド | 導入 | 種別 | 置き場 |
|---|---|---|---|
| basename | 2026-12-24 | 移植 | `userland/ports/basename/` |
| bc | 2026-12-20 | 自作 | `userland/own/bc/` |
| cat | 2026-12-15 | 移植 | `userland/ports/cat/` |
| chmod | 2026-12-24 | 移植 | `userland/ports/chmod/` |
| cp | 2026-12-18 | 移植 | `userland/ports/cp/` |
| cut | 2026-12-17 | 移植 | `userland/ports/cut/` |
| dc | 2026-12-20 | 自作 | `userland/own/dc/` |
| diff | 2026-12-20 | 自作 | `userland/own/diff/` |
| dirname | 2026-12-24 | 移植 | `userland/ports/dirname/` |
| echo | 2026-12-17 | 移植 | `userland/ports/echo/` |
| env | 2026-12-20 | 自作 | `userland/own/env/` |
| false | 2026-12-17 | 移植 | `userland/ports/false/` |
| fgrep | 2026-12-18 | 自作 | `userland/own/fgrep/` |
| gunzip | 2026-12-19 | 自作 | `userland/own/gunzip/` |
| gzip | 2026-12-19 | 自作 | `userland/own/gunzip/` |
| head | 2026-12-15 | 移植 | `userland/ports/head/` |
| kill | 2026-12-18 | 移植 | `userland/ports/kill/` |
| kod | 2026-12-18 | 自作 | `userland/own/kod/` |
| ktime | 2026-12-18 | 自作 | `userland/own/ktime/` |
| ls | 2026-12-17 | 移植 | `userland/ports/ls/` |
| mkdir | 2026-12-18 | 移植 | `userland/ports/mkdir/` |
| mv | 2026-12-18 | 移植 | `userland/ports/mv/` |
| od | 2026-12-18 | 移植 | `userland/ports/od/` |
| patch | 2026-12-20 | 自作 | `userland/own/patch/` |
| printenv | 2026-12-20 | 自作 | `userland/own/env/` |
| pwd | 2026-12-24 | 移植 | `userland/ports/pwd/` |
| rm | 2026-12-18 | 移植 | `userland/ports/rm/` |
| rmdir | 2026-12-18 | 移植 | `userland/ports/rmdir/` |
| tail | 2026-12-16 | 移植 | `userland/ports/tail/` |
| tar | 2026-12-20 | 自作 | `userland/own/tar/` |
| tee | 2026-12-17 | 移植 | `userland/ports/tee/` |
| tr | 2026-12-17 | 移植 | `userland/ports/tr/` |
| true | 2026-12-17 | 移植 | `userland/ports/true/` |
| uniq | 2026-12-17 | 移植 | `userland/ports/uniq/` |
| wc | 2026-12-13 | 移植 | `userland/ports/wc/` |
| yes | 2026-12-24 | 移植 | `userland/ports/yes/` |
| zcat | 2026-12-19 | 自作 | `userland/own/gunzip/` |

## 差し替え・改名・移動

- 2026-12-18: 自作 od を OpenBSD hexdump 移植へ
  差し替え、自作版は kod として残した (afc50fd)。
  名前の約束「素の名前 = 本物の移植、k* = 自作の
  別実装」の実例。
- 2026-12-18: コマンド類を `examples/` から
  `userland/own/` (自作) と `userland/ports/`
  (移植) へ移し、`examples/` は hello 系だけに
  した (d74c13b)。時系列の表の日付は移動前の
  導入日である。
- 2026-12-20〜21: ロケール実体化 (libc 0.14.0) を
  受け、wc を OpenBSD 最新版 v1.32 へ差し替え
  (libc 0.15.0、0fe1281)、cat を v1.34、head を
  v1.25 へ差し替えた (d6e62a3)。いずれも本体は
  無改変。経緯は `doc/ports.md` の実例の節。

## 道具 (コンパイラ一式)

コマンドではないが、来歴として一緒に置く。

| 日付 | 名前 | 役割 | コミット |
|---|---|---|---|
| 2026-11-01 | iwac | C サブセットコンパイラ (v0) | 008fb4a |
| 2026-11-03 | shirasu | 小容量ビルドの命名 | 59abc06 |
| 2026-11-04 | nori | リンカ | 9761239 |
| 2026-11-04 | Misoni | マニフェスト形式とホストドライバ (本体は 2026-11-06) | 25f638f |
| 2026-11-07 | Asari | アセンブラの別出し | 8c32b6a |
| 2026-11-07 | libdashi | 共通関数の小さいライブラリ (ds_) | 5b06c89 |
| 2026-12-18 | iwac 0.1.0 | 最初のバージョン番号 | b207a14 |
| 2026-12-26 | iwac 0.2.0 | LP64 化 | 4530940 |
| 2026-12-27 | iwac 0.3.0 | Arm64 バックエンド段1〜段3 | 061b9ca |

## libc の関数一族

詳細は `libc/CHANGELOG.md` が正本。ここは
「いつ、どの一族が入ったか」の索引だけを置く。
libc は全部自作実装で、参照仕様は POSIX 優先、
無い機能は BSD ユーザーランドを参考にする。

| 日付 | libc | 入った一族 |
|---|---|---|
| 2026-12-12 | — (段1) | printf 一族、文字列、-I オプション (0c28306) |
| 2026-12-13 | — (段2・段3) | FILE 入出力、wc 移植の土台 (7566c04) |
| 2026-12-13 | — (段4) | malloc 一族 (匿名 mmap の上、8927821) |
| 2026-12-14 | — | getprogname / setprogname、sys/stat.h と fstat |
| 2026-12-15 | — | fmt_scaled、open の可変長引数、stat / lstat の syscall 写し |
| 2026-12-16 | — | opendir / readdir、fts (ls が使う範囲) |
| 2026-12-18 | 0.1.0 | 最初の番号。printf、FILE、malloc、dirent、fts 遅延構築 |
| 2026-12-18 | 0.2.0 | getline、assert / strings / wchar の受け口、strcasecmp / strsep / strstr 等 |
| 2026-12-18 | 0.3.0 | strrchr、strdup / strndup、asprintf、fgetln、setvbuf、fseeko / ftello |
| 2026-12-18 | 0.4.0 | printf 浮動小数点 %f / %e / %g / %a (核 fmt_float.c) |
| 2026-12-18 | 0.5.0 | signal / kill / raise、getpid / getppid |
| 2026-12-18 | 0.6.0 | clock_gettime (CLOCK_MONOTONIC) |
| 2026-12-18 | 0.7.0 | file.c: unlink / mkdir / rmdir / chmod / access / rename / setmode / getmode 等 |
| 2026-12-19 | 0.8.0 | DEFLATE 伸長の核 deflate.c (gunzip / zcat) |
| 2026-12-19 | 0.9.0 | 固定 Huffman 圧縮 (gzip) |
| 2026-12-20 | 0.10.0 | diff の核 diffseq.c |
| 2026-12-20 | 0.11.0 | patch の核 patchcore.c |
| 2026-12-20 | 0.12.0 | tar の核 tarcore.c |
| 2026-12-20 | 0.13.0 | 多倍長 bignum.c + decnum.c (dc / bc) |
| 2026-12-20 | 0.14.0 | ロケール C / C.UTF-8、mbrtowc 等、isw* 分類 |
| 2026-12-20 | 0.15.0 | fdopen (wc 最新版への差し替えと対) |
| 2026-12-20 | 0.16.0 | environ、getenv / setenv / unsetenv / putenv / clearenv |
| 2026-12-22 | 0.17.0 | sys/uio.h、readv / writev (当初は read / write の繰り返し) |
| 2026-12-23 | 0.18.0 | readv / writev を syscall 68 / 69 経由へ |
| 2026-12-24 | 0.19.0 | libgen.h の basename / dirname、strtoul / strtoull、getcwd(NULL, 0) |
| 2026-12-25 | 0.20.0 | sys/queue.h の CIRCLEQ 一式、caddr_t |
| 2026-12-25 | 0.21.0 | fcntl、endian.h、abort、O_EXCL / O_SHLOCK / O_EXLOCK の名前 |
| 2026-12-25 | 0.22.0 | sigset_t / sigprocmask、mkstemp |
| 2026-12-26 | 0.23.0 | LP64 化への追随 (limits.h、struct stat の配置) |
| 2026-12-26 | 0.24.0 | ファイルロック: open_ex / flock / fsync / ftruncate (syscall 86〜89) |
