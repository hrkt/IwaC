/* fcntl.h -- open のフラグ (設計は doc/libc.md)
 *
 * 値は Linux の x86_64 / RISC-V の並びに
 * そろえた。OS への受け口 (kosaba_io.c) が
 * O_CREAT を見て create システムコールへ
 * 振り分ける。
 */
#ifndef FCNTL_H
#define FCNTL_H

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 64
#define O_TRUNC 512
#define O_APPEND 1024

/* POSIX の形: 第3引数は mode (O_CREAT のとき)。
 * KosabaOS には mode の概念が無いので受けて
 * 捨てる */
int open(char *path, int flags, ...);

#endif
