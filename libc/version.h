/* version.h -- libc のバージョン (設計は doc/libc.md)
 *
 * libc は iwac 本体とは別にバージョンを進める。
 * 機能が増えたら上げる。正本は libc/VERSION で、
 * ここはその写し (test.sh が一致を確認する)。
 */
#ifndef VERSION_H
#define VERSION_H

#define LIBC_VERSION "0.20.0"
#define LIBC_VERSION_MAJOR 0
#define LIBC_VERSION_MINOR 20
#define LIBC_VERSION_PATCH 0

#endif
