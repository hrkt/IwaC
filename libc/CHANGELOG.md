# libc リリースノート

libc は iwac 本体とは別にバージョンを進める。
機能が増えたら上げる。正本は `libc/VERSION`。
番号を上げるときはここに節を足し、
`libc/version.h` も一緒に変える
(test.sh が一致を確認する)。

## 0.1.0 (2026-12-18)

最初のバージョン番号。ここまでの到達点:

- printf 一族、FILE 入出力、malloc 一族
- dirent、fts (遅延構築)
- OpenBSD ユーティリティ移植の土台
  (wc / cat / head / tail / ls)
