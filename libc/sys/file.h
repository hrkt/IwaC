/* sys/file.h -- BSD の互換ヘッダ (設計は doc/libc.md)
 *
 * BSD では open のフラグや flock がここに来る。
 * うちでは fcntl.h が実体なので、そちらへ寄せる。
 */
#ifndef SYS_FILE_H
#define SYS_FILE_H

#include <fcntl.h>

#endif
