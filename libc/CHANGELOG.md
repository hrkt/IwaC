# libc リリースノート

libc は iwac 本体とは別にバージョンを進める。
機能が増えたら上げる。正本は `libc/VERSION`。
番号を上げるときはここに節を足し、
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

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
