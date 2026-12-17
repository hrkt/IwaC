# libc リリースノート

libc は iwac 本体とは別にバージョンを進める。
機能が増えたら上げる。正本は `libc/VERSION`。
番号を上げるときはここに節を足し、
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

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
