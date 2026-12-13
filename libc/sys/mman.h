/* sys/mman.h -- メモリ割り当て (設計は doc/libc.md)
 *
 * KosabaOS の匿名 mmap (syscall 24/25) の上に、
 * POSIX の形の受け口を置く。使えるのは
 * addr = NULL、MAP_PRIVATE | MAP_ANONYMOUS、
 * fd = -1 の組み合わせだけ (それ以外は
 * MAP_FAILED)。戻り値はページ整列 (4KB)、
 * ゼロ埋め済み、読み書きのみ。
 * munmap は領域全体の解放だけを受ける
 * (OS の約束)。
 */
#ifndef SYS_MMAN_H
#define SYS_MMAN_H

#include <stddef.h>

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4

#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 32

#define MAP_FAILED ((void *)-1)

void *mmap(void *addr, size_t length, int prot,
           int flags, int fd, long offset);
int munmap(void *addr, size_t length);

#endif
