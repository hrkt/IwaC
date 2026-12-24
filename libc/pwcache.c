/* pwcache.c -- 名前と番号の引き、フラグ文字列
 * (自作、設計は doc/libc.md)
 *
 * chmod 束移植 (2026-12-24) で追加。util.c に
 * 置くと mv の TU がノード数上限に当たるので、
 * 使うプログラムだけがリンクする形に分けた。
 * ユーザとグループの実体が無い間、名前の引きは
 * 固定表 (root=0、user=1000) で受ける。
 */
#include <util.h>
#include <pwd.h>
#include <grp.h>
#include <string.h>

/* 名前から番号への引き。固定表 (root=0、
 * user=1000) の逆引きで、それ以外は無い */
int uid_from_user(char *name, uid_t *uid) {
    if (strcmp(name, "root") == 0) {
        *uid = 0;
        return 0;
    }
    if (strcmp(name, "user") == 0) {
        *uid = 1000;
        return 0;
    }
    return -1;
}

int gid_from_group(char *name, gid_t *gid) {
    if (strcmp(name, "root") == 0) {
        *gid = 0;
        return 0;
    }
    if (strcmp(name, "user") == 0) {
        *gid = 1000;
        return 0;
    }
    return -1;
}

/* strtofflags: chflags のフラグ文字列を
 * 解析する。カンマ区切りで、"no" を付けると
 * 消す側に入る。名前は BSD の chflags の
 * 語彙を受けるが、フラグの実体が無いので
 * ビットは仮のもので、chflagsat は
 * EOPNOTSUPP を返す。未知の名前では -1 を
 * 返し、*stringp をその名前の頭へ戻す */
static char *flag_names[10];
static int flag_names_init;

static void init_flag_names(void) {
    flag_names[0] = "nodump";
    flag_names[1] = "sappnd";
    flag_names[2] = "schg";
    flag_names[3] = "uappnd";
    flag_names[4] = "uchg";
    flag_names[5] = "uunlnk";
    flag_names[6] = "sunlnk";
    flag_names[7] = "opaque";
    flag_names[8] = "arch";
    flag_names[9] = "snapshot";
    flag_names_init = 1;
}

int strtofflags(char **stringp, unsigned long *setp,
                unsigned long *clrp) {
    char *p;
    char *start;
    long len;
    int i;
    int clear;
    int found;
    if (!flag_names_init)
        init_flag_names();
    *setp = 0;
    *clrp = 0;
    p = *stringp;
    if (*p == 0)
        return -1;
    while (*p != 0) {
        start = p;
        while (*p != 0 && *p != ',')
            p = p + 1;
        len = p - start;
        clear = 0;
        /* "nodump" 自体が名前なので、まず
         * そのまま引いて、無ければ "no" を
         * 落として引く */
        found = -1;
        for (i = 0; i < 10; i++) {
            if (strlen(flag_names[i]) == len &&
                strncmp(start, flag_names[i], len) == 0)
                found = i;
        }
        /* "nodump" の消す側は "dump" */
        if (found < 0 && len == 4 &&
            strncmp(start, "dump", 4) == 0) {
            found = 0;
            clear = 1;
        }
        if (found < 0 && len > 2 &&
            start[0] == 'n' && start[1] == 'o') {
            for (i = 0; i < 10; i++) {
                if (strlen(flag_names[i]) == len - 2 &&
                    strncmp(start + 2, flag_names[i],
                            len - 2) == 0)
                    found = i;
            }
            if (found >= 0)
                clear = 1;
        }
        if (found < 0) {
            *stringp = start;
            return -1;
        }
        if (clear)
            *clrp = *clrp | (1 << found);
        else
            *setp = *setp | (1 << found);
        if (*p == ',')
            p = p + 1;
    }
    return 0;
}
