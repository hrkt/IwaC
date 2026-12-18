/* sys/mount.h -- BSD の互換ヘッダ (設計は
 * doc/libc.md)
 *
 * rm -P と mv が statfs を見るために include
 * する。マウントの概念は /mnt/sd だけで、
 * statfs / fstatfs は実体が無く失敗を返す
 * (rm -P はブロック大きさの目安が取れず
 * エラーになる割り切り。man/fileops.md)。
 */
#ifndef SYS_MOUNT_H
#define SYS_MOUNT_H

#include <sys/types.h>

struct statfs {
    long f_iosize;          /* ブロック大きさの目安 */
    char f_mntonname[64];   /* マウント先 */
};

int statfs(char *path, struct statfs *buf);
int fstatfs(int fd, struct statfs *buf);

#endif
