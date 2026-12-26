/* fcntl.h -- open のフラグ (設計は doc/libc.md)
 *
 * 値は Linux の x86_64 / RISC-V の並びに
 * そろえた。OS への受け口 (kosaba_io.c) が
 * カーネルの open_ex (86) の旗へ写す
 * (2026-12-26)。
 */
#ifndef FCNTL_H
#define FCNTL_H

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
/* アクセスモードの取り出しマスク (POSIX)。
 * Berkeley DB 1.85 が flags & O_ACCMODE と
 * 書く (2026-12-25) */
#define O_ACCMODE (O_RDONLY | O_WRONLY | O_RDWR)
#define O_CREAT 64
/* O_CREAT と一緒のとき、既にあれば失敗する
 * (POSIX)。存在確認と作成は open_ex (86) の
 * 1 回の中で完結するので原子性がある
 * (man/open.md) */
#define O_EXCL 128
#define O_TRUNC 512
#define O_APPEND 1024
#define O_NONBLOCK 2048
#define O_NOFOLLOW 131072

/* 開くときのファイルロック (BSD 拡張)。
 * 値は BSD の並び。実体はカーネルの
 * open_ex (86) で、開くのと同時に共有 /
 * 排他ロックを取る (man/open.md、
 * man/flock.md)。Berkeley DB 1.85 の
 * dbopen が使う */
#define O_SHLOCK 16
#define O_EXLOCK 32

/* fcntl のコマンド (POSIX)。実体は
 * kosaba_io.c で、F_GETFD / F_SETFD の
 * FD_CLOEXEC だけを libc の表で持つ。
 * 子起動 (exec 系) で実際に閉じるかは
 * OS 側の対応待ち (man/fcntl.md) */
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1

/* *at 系の基準。fd 相対は無く、AT_FDCWD
 * (カレント) だけを受ける (libc/file.c) */
#define AT_FDCWD -100
#define AT_SYMLINK_NOFOLLOW 256

/* POSIX の形: 第3引数は mode (O_CREAT のとき)。
 * 新規作成のときだけ、下位9ビットを umask で
 * 落として open_ex (86) へ渡す (man/open.md) */
int open(char *path, int flags, ...);
int fcntl(int fd, int cmd, ...);

#endif
