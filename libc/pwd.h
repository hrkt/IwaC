/* pwd.h -- ユーザ情報 (設計は doc/libc.md)
 *
 * KosabaOS にはまだユーザの実体が無い。
 * ls 移植 (2026-12-17) のために置く薄い形で、
 * 名前の引きは util.h の user_from_uid が
 * 固定表で受ける。
 */
#ifndef PWD_H
#define PWD_H

#include <sys/types.h>

struct passwd {
    char *pw_name;
    uid_t pw_uid;
    gid_t pw_gid;
    char *pw_dir;
    char *pw_shell;
};

struct passwd *getpwuid(uid_t uid);

#endif
