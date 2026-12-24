/* grp.h -- グループ情報 (設計は doc/libc.md)
 *
 * pwd.h と同じく、ls 移植のための薄い形。
 * 名前の引きは util.h の group_from_gid が
 * 固定表で受ける。
 */
#ifndef GRP_H
#define GRP_H

#include <sys/types.h>

struct group {
    char *gr_name;
    gid_t gr_gid;
};

struct group *getgrgid(gid_t gid);
char *group_from_gid(gid_t gid, int nogroup);
/* chmod 移植 (2026-12-24) で追加。BSD では
 * util.h の宣言だが、chmod が grp.h だけ
 * include するのでここにも置く */
int gid_from_group(char *name, gid_t *gid);

#endif
