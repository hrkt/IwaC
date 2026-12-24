# man ページ

iwac 本体と libc の関数の仕様を、使う側から
見た形で書く場所。
ソースのコメントは「なぜこう書いたか」、こちらは
「どう使うか・何が返るか」を書く。

書式は roff ではなく Markdown にする。GitHub で
そのまま読めて、KosabaOS の man が素のまま表示
しても読める形を保つ (見出しとコードブロック程度)。

運用の約束:

- 関数やコマンドを作ったら、その都度ページを書く
- 仕様を変えたら、ページも同じ変更で更新する
- POSIX に準拠しているものは、ページにその旨を
  書く。準拠していない部分や割り切りも書く

- [iwac.md](iwac.md) — iwac コマンドと
  プリプロセッサのガイド
- [printf.md](printf.md) — printf 一族
- [fopen.md](fopen.md) — FILE 入出力
- [tail.md](tail.md) — tail コマンド
- [strlcpy.md](strlcpy.md) — strlcpy / strlcat
- [sleep.md](sleep.md) — sleep
- [mmap.md](mmap.md) — mmap / munmap
- [dirent.md](dirent.md) — opendir / readdir / closedir
- [fts.md](fts.md) — ディレクトリの木を辿る
- [ls.md](ls.md) — ls コマンド
- [echo.md](echo.md) — echo コマンド
- [tee.md](tee.md) — tee コマンド
- [tr.md](tr.md) — tr コマンド
- [cut.md](cut.md) — cut コマンド
- [uniq.md](uniq.md) — uniq コマンド
- [fgrep.md](fgrep.md) — fgrep コマンド
- [od.md](od.md) — od コマンド
- [kod.md](kod.md) — kod コマンド (自前実装)
- [strdup.md](strdup.md) — strdup / strndup / asprintf
- [true.md](true.md) — true コマンド
- [false.md](false.md) — false コマンド
- [getline.md](getline.md) — getline
- [signal.md](signal.md) — signal / kill 関数
- [kill.md](kill.md) — kill コマンド
- [getpid.md](getpid.md) — getpid / getppid
- [ktime.md](ktime.md) — ktime コマンド
- [clock_gettime.md](clock_gettime.md) — clock_gettime 関数
- [cp.md](cp.md) — cp コマンド
- [mv.md](mv.md) — mv コマンド
- [rm.md](rm.md) — rm コマンド
- [mkdir.md](mkdir.md) — mkdir コマンド
- [rmdir.md](rmdir.md) — rmdir コマンド
- [fileops.md](fileops.md) — ファイル操作 (unlink / mkdir / rename 等)
- [deflate.md](deflate.md) — DEFLATE / gzip 伸長・圧縮の核
- [gzip.md](gzip.md) — gzip コマンド (自前実装)
- [gunzip.md](gunzip.md) — gunzip コマンド (自前実装)
- [zcat.md](zcat.md) — zcat コマンド (自前実装)
- [diffseq.md](diffseq.md) — 差分 (Myers) の核
- [diff.md](diff.md) — diff コマンド (自前実装)
- [patchcore.md](patchcore.md) — パッチ解析と適用の核
- [patch.md](patch.md) — patch コマンド (自前実装)
- [tarcore.md](tarcore.md) — tar 形式の読み書きの核
- [tar.md](tar.md) — tar コマンド (自前実装)
- [bignum.md](bignum.md) — 多倍長整数の核
- [decnum.md](decnum.md) — 10進小数の層
- [dc.md](dc.md) — dc コマンド (自前実装)
- [bc.md](bc.md) — bc コマンド (自前実装)

残り: malloc 一族、stat、getopt、err/warn、
fmt_scaled、string、ctype、open/read/write。
- [setlocale.md](setlocale.md) — setlocale / localeconv / nl_langinfo
- [mbrtowc.md](mbrtowc.md) — マルチバイト文字とワイド文字の変換
- [iswspace.md](iswspace.md) — ワイド文字の分類と大小変換
- [wc.md](wc.md) — wc コマンド
- [cat.md](cat.md) — cat コマンド
- [head.md](head.md) — head コマンド
- [getenv.md](getenv.md) — getenv 一族と environ
- [env.md](env.md) — env / printenv コマンド (自前実装)
- [readv.md](readv.md) — readv / writev
- [chmod.md](chmod.md) — chmod コマンド
- [basename.md](basename.md) — basename コマンドと関数
- [dirname.md](dirname.md) — dirname コマンドと関数
- [yes.md](yes.md) — yes コマンド
- [pwd.md](pwd.md) — pwd コマンド
- [queue.md](queue.md) — BSD のリストマクロ (CIRCLEQ / SLIST)
