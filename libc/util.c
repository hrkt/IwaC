/* util.c -- OpenBSD の小物 (設計は doc/libc.md)
 *
 * ls 移植 (2026-12-17) で追加。ユーザと
 * グループの実体が無い間、名前の引きは
 * 固定表で受ける: 0 は root、1000 は user
 * (グループも同じ)、それ以外は数字の文字列。
 * 権限分離の設計が入ったら実体へ差し替える。
 */
#include <util.h>
#include <pwd.h>
#include <grp.h>
#include <stdio.h>
#include <string.h>

static char name_buf[32];

static char *num_name(long id) {
    snprintf(name_buf, sizeof(name_buf), "%ld", id);
    return name_buf;
}

char *user_from_uid(uid_t uid, int nouser) {
    if (uid == 0)
        return "root";
    if (uid == 1000)
        return "user";
    if (nouser)
        return 0;
    return num_name(uid);
}

char *group_from_gid(gid_t gid, int nogroup) {
    if (gid == 0)
        return "root";
    if (gid == 1000)
        return "user";
    if (nogroup)
        return 0;
    return num_name(gid);
}

static struct passwd pw;
static struct group gr;

struct passwd *getpwuid(uid_t uid) {
    pw.pw_name = user_from_uid(uid, 1);
    if (!pw.pw_name)
        return 0;
    pw.pw_uid = uid;
    pw.pw_gid = uid;
    pw.pw_dir = "/";
    pw.pw_shell = "/bin/nish";
    return &pw;
}

struct group *getgrgid(gid_t gid) {
    gr.gr_name = group_from_gid(gid, 1);
    if (!gr.gr_name)
        return 0;
    gr.gr_gid = gid;
    return &gr;
}

/* ファイルフラグは無いので常に空 */
char *fflagstostr(unsigned long flags) {
    return "";
}

