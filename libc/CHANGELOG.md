# libc リリースノート

libc は iwac 本体とは別にバージョンを進める。
機能が増えたら上げる。正本は `libc/VERSION`。
番号を上げるときはここに節を足し、
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

## 0.25.0 (2026-12-30)

数学ライブラリ (`float.h` / `math.h` / `math.c`) の
段 0〜3 をクリーンルーム実装で追加した
(設計は `doc/math.md`、参照仕様は ISO C17 N2176
§5.2.4.2.2・§7.12・Annex F、IEEE 754-2019、
POSIX.1-2017):

- `libc/float.h` (段 0): `FLT_*` / `DBL_*` / `LDBL_*`
  特性マクロ (`FLT_RADIX`, `FLT_EVAL_METHOD=0`,
  `FLT_ROUNDS=1`, 最大・最小・イプシロン・`*_TRUE_MIN`)
- `libc/math.h` / `libc/math.c` (段 1): `HUGE_VAL*` /
  `INFINITY` / `NAN` / POSIX `M_*` 定数、分類マクロ
  (`fpclassify`, `isfinite`, `isinf`, `isnan`, `isnormal`,
  `signbit`)、0 ULP ビット操作・丸め・剰余・指数操作
  (`fabs`, `copysign`, `fmin`, `fmax`, `fdim`, `trunc`,
  `floor`, `ceil`, `round`, `modf`, `fmod`, `frexp`,
  `ldexp`, `scalbn` および `*f` 版)
- `libc/math.c` (段 2): `sqrt`, `cbrt`, `hypot`, `exp`,
  `exp2`, `log`, `log2`, `log10`, `pow` および `*f` 版
  (C17 Annex F 特殊値表準拠、double-double 補助により
  `pow` 含め通常域 ≤ 1 ULP)
- `libc/math.c` (段 3): `sin`, `cos`, `tan` (Cody-Waite
  3 段分割 + 大引数 `|x| >= 2^20` 向け Payne-Hanek 法),
  `atan`, `atan2`, `asin`, `acos` および `*f` 版
- 初期実装では `errno` と `fenv.h` 例外フラグは対象外
  (`math_errhandling == 0`、自前判断)

## 0.24.0 (2026-12-26)

KosabaOS のファイルロック実装 (main 56f853c、
syscall 86〜89) に合わせて受け口を差し替えた。
86〜89 は失敗が負の errno で返る:

- open: open_ex (86) への写しになった。
  O_CREAT | O_EXCL の存在確認と作成は
  1 回の中で完結し原子性がある。
  O_SHLOCK / O_EXLOCK (BSD 拡張) は
  ENOSYS でなく実体のあるロックになった。
  mode は新規作成時の下位9ビットを umask で
  落として渡す。写し先の無い旗は EINVAL。
  旧カーネルへのフォールバックは無い
  (man/open.md)
- sys/file.h: LOCK_SH / LOCK_EX / LOCK_NB /
  LOCK_UN と flock (87 への写し、実体は
  libc/file.c。man/flock.md)
- fsync: no-op を外し 88 への写しになった。
  ftruncate: 伸ばす方向だけの受け口を外し
  89 への写しになった (縮小も可)
- errno.h: EAGAIN / EWOULDBLOCK (11)、
  EROFS (30)、EDEADLK (35) と strerror

## 0.23.0 (2026-12-26)

LP64 化への追随 (iwac 0.2.0 と対。
設計は doc/int-width-design.md):

- limits.h: plain char は符号なし
  (RISC-V ABI) なので CHAR_MAX 255 /
  CHAR_MIN 0。LONG_MAX / LONG_MIN の
  式を 1L 始まりに直した (int が
  4 バイトになり 1 << 62 が溢れるため)
- mode_t / uid_t / gid_t / pid_t /
  nlink_t 等の int 系の型は 4 バイトに、
  struct stat の配置も LP64 の形になった。
  カーネル境界の写し (kosaba_io.c の
  stat_copy) は固定レイアウト読みのまま
- printf の整数変換は引数の置き場を
  読む形のまま (int は符号拡張、
  unsigned int はゼロ拡張した正規形で
  渡る)。man printf に明記

## 0.22.0 (2026-12-25)

シグナルマスクを足した:

- signal.h: sigset_t、sigemptyset /
  sigfillset / sigaddset / sigdelset /
  sigismember、sigprocmask
  (SIG_BLOCK / SIG_UNBLOCK / SIG_SETMASK)。
  実体はカーネルの sig_mask (syscall 85、
  KosabaOS main 8c82219) で、マスク中の
  シグナルは保留として覚えられ解除時点で
  届く。SIGKILL は止められない。
  man/sigprocmask.md
- stdlib.h: mkstemp (libc/file.c。
  sigset の次に BDB の壁として出てきた。
  man/mkstemp.md)

## 0.21.0 (2026-12-25)

Berkeley DB 1.85 対応で、libc に無い名前を
補充した:

- fcntl.h: O_ACCMODE、O_EXCL (既にあれば
  EEXIST。原子性は無い)、O_SHLOCK /
  O_EXLOCK (BSD 拡張。実体が無いので open は
  ENOSYS で失敗する)、F_GETFD / F_SETFD /
  FD_CLOEXEC と fcntl (表の往復だけ。
  man/open.md、man/fcntl.md)
- machine/endian.h と endian.h:
  LITTLE_ENDIAN / BIG_ENDIAN / PDP_ENDIAN /
  BYTE_ORDER (リトルエンディアン固定)。
  sys/param.h と sys/types.h からも見える。
  sys/param.h に MAXPATHLEN (1024)
- errno.h: EFTYPE (79、OpenBSD の並び)
- stdlib.h: abort (libc/abort.c。
  SIGABRT は OS に無く _exit(134) で終わる。
  man/abort.md)。signal.h に SIGABRT (6)

## 0.20.0 (2026-12-25)

- sys/queue.h に CIRCLEQ 一式を追加
  (自作、BSD queue(3) の仕様どおりの形)。
  Berkeley DB 1.85 の mpool が使うためで、
  iwac 側の匿名構造体メンバ対応と対。
  SLIST の簡略形はそのまま。LIST / TAILQ /
  STAILQ はまだ無い (man queue)
- sys/types.h に caddr_t (char *) を追加
  (Berkeley DB 1.85 の btree.h が使う)

## 0.19.0 (2026-12-24)

chmod と小物の束 (basename / dirname / yes /
pwd) の移植に伴う追加:

- libgen.h と basename / dirname (自作、
  libc/libgen.c)。引数は書き換えず静的
  バッファを返す割り切り (man basename)
- strtoul / strtoull (stdlib.c)、
  EXIT_SUCCESS / EXIT_FAILURE
- getcwd(NULL, 0) の malloc 形 (file.c)
- fchownat (EPERM)、uid_from_user /
  gid_from_group (固定表の逆引き)、
  strtofflags (名前の解析のみ、実体なし)
- limits.h の UINT_MAX を 16 進表記へ
  (10 進リテラルでは書けない大きさのため)

## 0.18.0 (2026-12-23)

readv / writev をシステムコール経由へ差し替え
(振る舞いが変わるので番号を上げた):

- 実体は KosabaOS システムコール
  readv = 68 / writev = 69 (OS 0.4.0 以降) で、
  カーネルが 1 回でまとめて処理する。
  libc/uio.c は検証 (EINVAL の区別) を残し、
  libc/kosaba_io.c の kosaba_readv /
  kosaba_writev を 1 回呼ぶ形になった
- 原子性はパイプ合計 4096 バイト以下と
  コンソール出力で保証。詳細は man readv
- 旧カーネルへのフォールバックは無い
  (-1 / EIO)。原子性の約束が黙って消えない
  単純さを取った判断

## 0.17.0 (2026-12-22)

Berkeley DB 1.85 までの最初の一個
(doc/bdb-probe.md):

- sys/uio.h と readv / writev を追加。
  実体は libc/uio.c で read / write の
  繰り返し。原子性は約束しない割り切り
  (man readv)。使うプログラムはレシピに
  libc/uio.c を足すこと
- limits.h に IOV_MAX (1024) を追加

## 0.16.0 (2026-12-21)

環境変数 段0・段1 の IwaC 側
(設計は KosabaOS doc/env-design.md):

- 入口生成が a2 = envp を退避して
  kosaba_init(argc, argv, envp) と
  __kosaba_env_start(argc, argv, envp)
  (リンクされている場合だけ) と main へ渡す
  ようになった。ベアメタル出力では a2 = 0
  (envp = NULL は空の環境)。古い
  kosaba_init(argc, argv) の定義が残っていても
  レジスタ渡しでは壊れない
- environ の実体と getenv / setenv / unsetenv /
  putenv / clearenv を libc/env.c に追加。
  起動時に envp を所有表へ写す。putenv は
  POSIX と違い写しを取る割り切り (man getenv)。
  kosaba_init は err.c から env.c へ移し、
  __progname と environ の初期化を集約した。
  レシピに libc/env.c を足すこと (足さない
  プログラムもリンクできるが __progname は
  "prog" のままで environ は空)
- 子起動の口を libc/kosaba.h にまとめ、
  kosaba_exec / kosaba_exec_argv /
  kosaba_job_run_argv を追加。どの口も現在の
  environ を明示的に子へ渡す (setenv した分も
  見える)。標準名 execve は名乗らない
- env / printenv コマンドを userland/own/env へ
  薄く追加。素の名前の自作例外 (man env)。
  -i / -u / name=value / command 起動と
  printenv [name]。man getenv / env を追加
- setlocale("") の環境読みは段2のまま
  (man setlocale の記述を更新)

## 0.15.0 (2026-12-21)

wc 最新版への差し替え (OpenBSD v1.32):

- fdopen を追加 (stdio.c)。既に開いている fd を
  FILE で包み、fclose で fd も閉じる。失敗したら
  fd は閉じない。mode と fd の開き方は照合しない
- sys/types.h が stdint.h を取り込み、int64_t 等を
  見せるようになった (BSD の形)
- wc を OpenBSD 4.6 (v1.12) から最新版 v1.32
  (2024-09-11、公式 cvsweb から取得) へ差し替え。
  本体は元の形のまま。-m の文字数と iswspace の
  単語区切りは本体の実装そのものになった

## 0.14.0 (2026-12-21)

ロケールとワイド文字の実体化 (設計は
doc/locale-design.md):

- setlocale は受け口だけだった所を、C
  (US-ASCII) と C.UTF-8 の2ロケールで実体化。
  カテゴリ別設定、複合名の往復、別名
  (POSIX、ja_JP.UTF-8 等)。既定は C.UTF-8
  (ISO C の「開始時は C」からの意図的な逸脱)。
  環境変数はまだ読まない
- ロケール定義は表の1行で、codec / ctype /
  collate の番号で処理を切り替える形。将来
  EUC-JP や Shift_JIS、別言語の分類表を足す
  ときに公開 API を変えずに済む
- mbrtowc / wcrtomb / mbsrtowcs / wcsrtombs /
  mbstowcs / wcstombs / mbsinit を追加し、
  mblen / mbtowc / wctomb をロケールに従う形へ
  移した (libc/locale.c)。不完全な列は -2 で
  状態保持、不正な列は -1 / EILSEQ (EILSEQ を
  errno.h に追加)。MB_CUR_MAX は現在の
  ロケールに応じた式になった
- isw* 分類と towlower / towupper、wctype /
  wctrans を実体化。iswspace は全角空白
  U+3000 を含む Unicode White_Space、
  iswblank は空白とタブだけ。分類表は範囲表
- localeconv と nl_langinfo(CODESET) を追加。
  数値・通貨の書式は C の値のまま
- wc の -m が文字数を数えるようになった
  (今の OpenBSD 版に合わせた適応。単語区切りも
  iswspace)。man wc / setlocale / mbrtowc /
  iswspace を追加
- 単体テストは test/locale-test.c (47 checks)、
  test.sh の locale 節で QEMU 実行

## 0.13.0 (2026-12-20)

多倍長計算 段0 (核自作と dc 先行):

- 主成果物は核そのもの。二層で、下層
  libc/bignum.h / libc/bignum.c は符号付き
  多倍長整数 (基数10^9リム、符号・絶対値、
  リトルエンディアン、正規化あり)、上層
  libc/decnum.h / libc/decnum.c は「整数 +
  scale」の10進小数で、POSIX bc Operations
  の scale 規則を一度だけ書く。どちらも
  FILE・malloc・errno・グローバル状態に
  依存せず、置き場と作業領域は呼び出し側
  供給。容量不足は必要量を書き戻して
  出力先を壊さず返し、重なりを許す
- dc コマンドは副産物として
  userland/own/dc へ薄く置いた。名前は素の
  dc (言語互換の自作例外)。段0は四則・
  剰余・べき乗・平方根、スタック、レジスタと
  配列、文字列マクロと条件分岐、入力/出力
  基数と scale。! シェル実行は入れず、
  暴走計算への上限を決めた (man dc)。
  bc は段1、Karatsuba 法・最大公約数・
  fmt_float.c の核への寄せは段2候補
- 設計・実装はクリーンルーム
  (doc/clean-room.md)。参照仕様とテスト
  ケースは doc/bignum-inventory.md、核単体
  テストは test/bignum-test.c、相互運用は
  test/bignum-host.py (Python 多倍長を
  ブラックボックスの相手にする)

## 0.12.0 (2026-12-20)

tar 段0 (核自作と薄いコマンド):

- 主成果物は核そのもの。libc/tarcore.h /
  libc/tarcore.c に tar 形式の読み書きを
  置いた。512 バイトブロック単位の
  ストリーミングで全体をメモリに載せず、
  FILE・malloc・errno・グローバル状態に
  依存せず、作業領域は呼び出し側供給。
  書きは ustar のみ、読みは ustar に加えて
  pax 拡張ヘッダ (x / g)、GNU 長い名前
  (L / K)、base-256 数値まで受ける
- tar コマンドは副産物として
  userland/own/tar へ薄く置いた。段0は
  c / t / x、-f、-z、-v、-C、stdin / stdout、
  メンバー指定 (完全一致・接頭辞)、
  モード文字形式とハイフン形式、展開の
  安全規則。gzip 連携は外部プロセスではなく
  tar 核と gzip 核をライブラリの中で直接
  つなぐ BSD 系の形で、-z 無指定でも gzip を
  自動判定する。時刻・所有者・symlink の
  復元は持たない
- 設計・実装はクリーンルーム
  (doc/clean-room.md)。参照仕様とテスト
  ケースは doc/tar-inventory.md、核単体
  テストは test/tarcore-test.c、相互運用は
  test/tar-host.py

## 0.11.0 (2026-12-20)

patch 段0 (核自作と薄いコマンド):

- 主成果物は核そのもの。libc/patchcore.h /
  libc/patchcore.c にパッチの解析と適用の2段を
  置いた。unified / normal 形式と git 拡張
  ヘッダの読み飛ばし・作成・削除判定を受け、
  解析結果はゼロコピー参照、FILE・malloc・
  errno・ファイルシステム・グローバル状態に
  依存せず、作業領域は呼び出し側供給
- patch コマンドは副産物として
  userland/own/patch へ薄く置いた。段0は
  -p / -i / -d / -R / -N / -C (--dry-run) /
  -b / -r / -f / -s / -o / -u / -n、offset 走査と
  fuzz 既定2、パスの安全、失敗時に元を壊さない
  書き換え。context / ed 形式や git rename 等は
  段1以降・BSD 系移植で試す対象とし、自作
  コマンドは太らせない
- 設計・実装はクリーンルーム
  (doc/clean-room.md)。参照仕様とテスト
  ケースは doc/patch-inventory.md、核単体
  テストは test/patchcore-test.c、相互運用は
  test/patch-host.py

## 0.10.0 (2026-12-20)

diff 段0 (核自作と薄いコマンド):

- 主成果物は核そのもの。libc/diffseq.h /
  libc/diffseq.c に Myers の線形空間版
  (中央の蛇で分割) を置いた。ID 列2本を受けて
  範囲演算の編集列を返し、FILE・malloc・errno・
  グローバル状態に依存せず、作業領域は
  呼び出し側供給。決定的で、編集列は最小
- diff コマンドは副産物として
  userland/own/diff へ薄く置いた。段0は
  2ファイル比較、normal 既定、-u / -U、-q、
  -a、-L、stdin、片方ディレクトリ、バイナリ
  判定、末尾改行なし、終了ステータス 0/1/2。
  再帰や context 形式は段1以降、厚い拡張は
  BSD 系移植で試す対象とし、自作コマンドは
  太らせない
- 設計・実装はクリーンルーム
  (doc/clean-room.md)。参照仕様とテスト
  ケースは doc/diff-inventory.md、核単体
  テストは test/diffseq-test.c、ホスト diff
  との相互運用は test/diff-host.py

## 0.9.0 (2026-12-20)

圧縮・伸長の段1 (固定 Huffman の圧縮):

- 主成果物は核そのもの。libc/deflate.h /
  libc/deflate.c に DEFLATE 圧縮 (固定 Huffman
  ブロックと無圧縮ブロックの逃げ道) と gzip
  包みの書き出しを足した。段0と同じく FILE・
  malloc・errno・グローバル状態に依存せず、
  状態・作業領域は呼び出し側供給、入出力
  バッファは呼び手所有。区間単位の圧縮と
  事前辞書、決定的な出力に対応
- 圧縮率は追い込んでいない。調整点
  (ブロックの大きさ、ハッシュ表の大きさ、
  一致探索の深さ) は deflate.h の定数と設定
  構造体に集め、実測の物差しを
  test/deflate-measure.py と設計メモに残した。
  題材は合成入力に加え、指定コミットの
  IwaC / KosabaOS ソース一式とバイナリ
- gzip コマンドは副産物として
  userland/own/gunzip へ薄く足した (同じ
  バイナリで argv[0] 切り替え)。オプションは
  -c -d -f -k -t のみで圧縮レベルは持たない。
  厚い機能は BSD 系移植で試す対象とし、
  自作コマンドは太らせない
- 動的 Huffman と zlib 形式の包みは段2へ見送り

## 0.8.0 (2026-12-19)

圧縮・伸長の段0 (伸長のみ):

- 主成果物は核そのもの。libc/deflate.h /
  libc/deflate.c に DEFLATE 伸長 (RFC 1951) と
  gzip 包み (RFC 1952) と CRC32 を置いた。
  libc 相当の道具として OS 層 (カーネル・kfs)
  でも使える形を設計条件にし、FILE・malloc・
  errno・グローバル状態に依存せず、核の
  ソース単体で完結する。状態・辞書窓・作業
  領域は呼び出し側供給、入出力バッファは
  呼び手所有、エラーは戻り値の列挙。
  区間単位の伸長と事前辞書にも対応
- gunzip / zcat は核の最初の利用者であり
  副産物として userland/own/gunzip へ薄く
  置いた。オプションは -c -d -f -k -t のみ。
  厚い機能は BSD 系移植で試す対象とし、
  自作コマンドは太らせない
- 設計・実装はクリーンルーム (doc/clean-room.md)。
  参照仕様と節、そこから導いたテストケースは
  doc/compression-design.md、核単体テストは
  test/deflate-test.c、ホスト gzip との
  相互運用は test/deflate-host.py
- zlib 形式の包みと圧縮は段1以降へ見送り

## 0.7.0 (2026-12-19)

ファイル操作 (cp / mv / rm / mkdir / rmdir
移植用):

- libc/file.c を新設: unlink / mkdir / rmdir /
  chmod / access / chdir / getcwd / rename /
  remove / realpath / setmode / getmode /
  arc4random_buf と、実体の無い symlink /
  mkfifo / mknod / chown 一族 / futimens /
  utimensat / fchflags / chflagsat / statfs /
  fstatfs の受け口。rename は通常ファイルの
  コピー+unlink、ディレクトリは EXDEV
- umask を kosaba_io.c で持ち、open の
  新規作成と mkdir が mode を付けるようにした
  (cp で実行ビットが写る)
- warnc / errc、strncat、sys/mount.h、
  sys/time.h、sys/wait.h を追加。
  errno に EXDEV / ENOTEMPTY / ELOOP /
  ENAMETOOLONG / EOPNOTSUPP を追加
- OpenBSD cp / mv / rm / mkdir / rmdir を
  userland/ports/ へ移植

## 0.6.0 (2026-12-19)

経過時間の計測 (ktime 用):

- clock_gettime (CLOCK_MONOTONIC のみ、
  uptime の写し、分解能 1ms) と
  struct timespec を time.h へ追加。
  CLOCK_REALTIME は壁時計が無く EINVAL
- kosaba_job_run / kosaba_job_wait を
  kosaba_io.c へ追加 (ktime の相手)
- 自作コマンド ktime を userland/own/ktime へ

## 0.5.0 (2026-12-19)

シグナルと PID (KosabaOS の sig_disposition /
kill / getpid への写し):

- signal / kill / raise を実体化
  (libc/signal.c)。SIGINT / SIGKILL /
  SIGTERM の3種。捕捉は保留フラグ + EINTR
  型で、確認は独自の sig_take_pending、
  問い合わせは sig_get_disposition
- kill の対象は PID。sig=0 は存在確認。
  OpenBSD kill 本体を userland/ports/kill へ移植
- getpid / getppid を追加 (unistd.h)。
  PID は単調増加で再利用しない
- read / write / sleep の中断を errno=EINTR
  へ写す。errno に EINTR / ESRCH を追加
- sys_signame は INT / KILL / TERM のみ

## 0.4.0 (2026-12-19)

printf の浮動小数点変換:

- %f / %F / %e / %E / %g / %G / %a / %A。
  double の正確な10進展開から最近接偶数で
  丸める (設計は doc/printf-float.md)
- 変換の核は libc/fmt_float.c に分けた。
  printf を使うプログラムは stdio.c と
  一緒にリンクする

## 0.3.0 (2026-12-19)

OpenBSD od (hexdump) 移植に伴う追加:

- strrchr、strdup / strndup、asprintf /
  vasprintf (実体は libc/strdup.c)
- fgetln (libc/getline.c)
- setvbuf と _IOFBF / _IOLBF / _IONBF、
  fseeko / ftello
- sys/types.h に u_char / u_short / u_int /
  u_long / u_int8_t 等、sys/cdefs.h に __inline

## 0.2.0 (2026-12-18)

小物移植 (echo / tee / tr / cut / uniq /
true / false) に伴う追加:

- getline、assert.h、signal.h (仮実装)、
  strings.h、wchar.h / wctype.h (バイト単位)、
  sys/queue.h
- strcasecmp / strncasecmp、strspn / strcspn、
  strsep、strstr、strpbrk、bzero
- isxdigit / isblank / isgraph / ispunct、
  mbtowc / mblen、MB_CUR_MAX
- LLONG_MAX 等、_POSIX2_LINE_MAX、
  DEFFILEMODE、__dead

## 0.1.0 (2026-12-18)

最初のバージョン番号。ここまでの到達点:

- printf 一族、FILE 入出力、malloc 一族
- dirent、fts (遅延構築)
- OpenBSD ユーティリティ移植の土台
  (wc / cat / head / tail / ls)
