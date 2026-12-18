# libc リリースノート

libc は iwac 本体とは別にバージョンを進める。
機能が増えたら上げる。正本は `libc/VERSION`。
番号を上げるときはここに節を足し、
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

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
