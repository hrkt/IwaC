/* sys/file.h -- BSD の互換ヘッダ (設計は doc/libc.md)
 *
 * BSD では open のフラグや flock がここに来る。
 * open のフラグは fcntl.h が実体なので、そちらへ
 * 寄せる。flock の操作 (LOCK_*) は BSD の値で、
 * 実体は libc/file.c からカーネルの flock (87) へ
 * 写す (man/flock.md、2026-12-26)。
 */
#ifndef SYS_FILE_H
#define SYS_FILE_H

#include <fcntl.h>

#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

int flock(int fd, int operation);

#endif
