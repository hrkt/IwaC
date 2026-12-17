/* version.h -- iwac と libc のバージョン
 * (設計は doc/libc.md)
 *
 * iwac 本体と libc は同じ番号で進める。
 * 正本はリポジトリ直下の VERSION で、ここは
 * その写し (test.sh が一致を確認する)。
 * iwac --version でも同じ番号が出る。
 */
#ifndef VERSION_H
#define VERSION_H

#define IWAC_VERSION "0.1.0"
#define IWAC_VERSION_MAJOR 0
#define IWAC_VERSION_MINOR 1
#define IWAC_VERSION_PATCH 0

#endif
