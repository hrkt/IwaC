/* fts.c -- ディレクトリの木を辿る
 * (設計は doc/libc.md、使い方は man/fts.md)
 *
 * BSD の fts(3) のうち ls が使う範囲。子リストは
 * 降りる時 (fts_read で次へ進む時、または
 * fts_children) に作る遅延構築で、降りない枝は
 * 読まない。fts_read は先行順 (親、子、...、
 * 親の後始末) に返す。シンボリックリンクが
 * 無いため、
 * FTS_LOGICAL / FTS_COMFOLLOW は受け付けるだけ。
 */
#include <fts.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static FTSENT *fts_new(char *name, char *path, int level) {
    FTSENT *p;
    p = (FTSENT *)malloc(sizeof(FTSENT));
    if (p == NULL)
        return NULL;
    memset(p, 0, sizeof(FTSENT));
    p->fts_statp = (struct stat *)malloc(sizeof(struct stat));
    if (p->fts_statp == NULL) {
        free(p);
        return NULL;
    }
    memset(p->fts_statp, 0, sizeof(struct stat));
    p->fts_path = (char *)malloc(strlen(path) + 1);
    if (p->fts_path == NULL) {
        free(p->fts_statp);
        free(p);
        return NULL;
    }
    strcpy(p->fts_path, path);
    p->fts_accpath = p->fts_path;
    p->fts_pathlen = strlen(path);
    strncpy(p->fts_name, name, sizeof(p->fts_name) - 1);
    p->fts_name[sizeof(p->fts_name) - 1] = '\0';
    p->fts_namelen = strlen(p->fts_name);
    p->fts_level = level;
    p->fts_info = FTS_INIT;
    return p;
}

/* 子リストを compar で並べ替える (挿入ソート)。
 * compar は要素へのポインタのポインタを受け取る */
typedef int (*fts_cmp)(const FTSENT **, const FTSENT **);

static FTSENT *fts_sort(FTS *ftsp, FTSENT *list) {
    fts_cmp compar;
    compar = (fts_cmp)ftsp->fts_compar;
    FTSENT *sorted;
    FTSENT *p;
    FTSENT *next;
    if (compar == NULL)
        return list;
    sorted = NULL;
    p = list;
    while (p != NULL) {
        next = p->fts_link;
        if (sorted == NULL ||
            compar(&p, &sorted) < 0) {
            p->fts_link = sorted;
            sorted = p;
        } else {
            FTSENT *q;
            q = sorted;
            while (q->fts_link != NULL &&
                   compar(&p, &q->fts_link) >= 0)
                q = q->fts_link;
            p->fts_link = q->fts_link;
            q->fts_link = p;
        }
        p = next;
    }
    return sorted;
}

/* パスをつなぐ。根が "/" なら二重にしない */
static char *fts_join(char *dir, char *name) {
    char *path;
    int dlen;
    dlen = strlen(dir);
    path = (char *)malloc(dlen + strlen(name) + 2);
    if (path == NULL)
        return NULL;
    strcpy(path, dir);
    if (dlen == 0 || dir[dlen - 1] != '/')
        strcat(path, "/");
    strcat(path, name);
    return path;
}

/* 要素の stat を取り、種類を決める。子は作らない。
 * nostat のときは dirent の種類 (dtype) で決め、
 * statp は 0 のまま、info は FTS_NSOK にする
 * (ディレクトリだけは降りる判断が要るので
 * FTS_D にする) */
static void fts_stat_one(FTSENT *p, int nostat, int dtype) {
    if (nostat) {
        p->nostat = 1;
        if (dtype == DT_DIR)
            p->fts_info = FTS_D;
        else
            p->fts_info = FTS_NSOK;
        return;
    }
    if (stat(p->fts_path, p->fts_statp) != 0) {
        p->fts_info = FTS_NS;
        p->fts_errno = errno;
        return;
    }
    if (!S_ISDIR(p->fts_statp->st_mode)) {
        p->fts_info = S_ISREG(p->fts_statp->st_mode) ? FTS_F
                                                     : FTS_DEFAULT;
        return;
    }
    p->fts_info = FTS_D;
}

/* ディレクトリ p の子リストを作る (1 回だけ)。
 * nameonly のときは子の stat を取らない */
static void fts_build_children(FTS *ftsp, FTSENT *p, int nameonly) {
    DIR *d;
    struct dirent *e;
    FTSENT *child;
    FTSENT *tail;
    char *path;
    int nostat;

    if (p->built)
        return;
    p->built = 1;
    nostat = nameonly || (ftsp->fts_options & FTS_NOSTAT);
    d = opendir(p->fts_path);
    if (d == NULL) {
        p->fts_info = FTS_DNR;
        p->fts_errno = errno;
        return;
    }
    tail = NULL;
    if (ftsp->fts_options & FTS_SEEDOT) {
        char *dots[2];
        int i;
        dots[0] = ".";
        dots[1] = "..";
        for (i = 0; i < 2; i++) {
            path = fts_join(p->fts_path, dots[i]);
            child = fts_new(dots[i], path, p->fts_level + 1);
            free(path);
            if (child == NULL)
                continue;
            child->fts_parent = p;
            child->fts_info = FTS_DOT;
            if (stat(child->fts_path, child->fts_statp) != 0)
                memset(child->fts_statp, 0, sizeof(struct stat));
            if (tail == NULL)
                p->child = child;
            else
                tail->fts_link = child;
            tail = child;
        }
    }
    while ((e = readdir(d)) != NULL) {
        path = fts_join(p->fts_path, e->d_name);
        if (path == NULL)
            continue;
        child = fts_new(e->d_name, path, p->fts_level + 1);
        free(path);
        if (child == NULL)
            continue;
        child->fts_parent = p;
        fts_stat_one(child, nostat, e->d_type);
        if (tail == NULL)
            p->child = child;
        else
            tail->fts_link = child;
        tail = child;
    }
    closedir(d);
    p->child = fts_sort(ftsp, p->child);
}

FTS *fts_open(char **path_argv, int options,
              int (*compar)(const FTSENT **, const FTSENT **)) {
    FTS *ftsp;
    FTSENT *p;
    FTSENT *tail;
    int i;

    if (path_argv == NULL || path_argv[0] == NULL) {
        errno = EINVAL;
        return NULL;
    }
    ftsp = (FTS *)malloc(sizeof(FTS));
    if (ftsp == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    memset(ftsp, 0, sizeof(FTS));
    ftsp->fts_options = options;
    ftsp->fts_compar = (void *)compar;
    tail = NULL;
    for (i = 0; path_argv[i] != NULL; i++) {
        p = fts_new(path_argv[i], path_argv[i], FTS_ROOTLEVEL);
        if (p == NULL) {
            errno = ENOMEM;
            return NULL;
        }
        fts_stat_one(p, 0, 0);
        if (tail == NULL)
            ftsp->roots = p;
        else
            tail->fts_link = p;
        tail = p;
    }
    ftsp->roots = fts_sort(ftsp, ftsp->roots);
    return ftsp;
}

/* スタックへ積む (リストの逆順に積んで先行順にする) */
static void fts_push_list(FTS *ftsp, FTSENT *list) {
    FTSENT *p;
    FTSENT *rev;
    FTSENT *next;
    rev = NULL;
    for (p = list; p != NULL; p = p->fts_link) {
        p->stack_next = rev;
        rev = p;
    }
    while (rev != NULL) {
        next = rev->stack_next;
        rev->stack_next = ftsp->stack;
        ftsp->stack = rev;
        rev = next;
    }
}

FTSENT *fts_read(FTS *ftsp) {
    FTSENT *p;
    if (!ftsp->started) {
        ftsp->started = 1;
        fts_push_list(ftsp, ftsp->roots);
    }
    if (ftsp->pending != NULL) {
        /* 直前に返したディレクトリへ降りる。
         * その間に FTS_SKIP が来ていたら降りない */
        p = ftsp->pending;
        ftsp->pending = NULL;
        if (p->fts_instr != FTS_SKIP) {
            fts_build_children(ftsp, p, 0);
            if (p->fts_info == FTS_D) {
                /* 後始末用に自分を積み直してから子を積む */
                p->stack_next = ftsp->stack;
                ftsp->stack = p;
                fts_push_list(ftsp, p->child);
            } else {
                p->state = 2;
            }
        } else {
            p->state = 2;
        }
    }
    while (ftsp->stack != NULL) {
        p = ftsp->stack;
        ftsp->stack = p->stack_next;
        p->stack_next = NULL;
        if (p->state == 1) {
            /* 降りた後の後始末 */
            p->state = 2;
            p->fts_info = FTS_DP;
            ftsp->fts_cur = p;
            return p;
        }
        if (p->state == 2)
            continue;
        p->state = 1;
        ftsp->fts_cur = p;
        if (p->fts_info == FTS_D) {
            ftsp->last_dir = p;
            ftsp->pending = p;
        }
        return p;
    }
    errno = 0;
    return NULL;
}

FTSENT *fts_children(FTS *ftsp, int options) {
    if (!ftsp->started)
        return ftsp->roots;
    if (ftsp->last_dir == NULL) {
        errno = 0;
        return NULL;
    }
    fts_build_children(ftsp, ftsp->last_dir,
                       options & FTS_NAMEONLY);
    return ftsp->last_dir->child;
}

int fts_set(FTS *ftsp, FTSENT *p, int instr) {
    if (instr == FTS_SKIP) {
        p->fts_instr = FTS_SKIP;
        if (ftsp->pending == p) {
            /* 子は読まず、後始末 (FTS_DP) だけ返す */
            ftsp->pending = NULL;
            p->stack_next = ftsp->stack;
            ftsp->stack = p;
        }
        /* 既に子を積んでいたら取り除く */
        if (p->state == 1 && p->fts_info == FTS_D) {
            FTSENT **pp;
            pp = &ftsp->stack;
            while (*pp != NULL) {
                if ((*pp)->fts_level > p->fts_level)
                    *pp = (*pp)->stack_next;
                else
                    pp = &(*pp)->stack_next;
            }
        }
        return 0;
    }
    if (instr == FTS_NOINSTR) {
        p->fts_instr = 0;
        return 0;
    }
    errno = EINVAL;
    return -1;
}

static void fts_free_list(FTSENT *list) {
    FTSENT *p;
    FTSENT *next;
    for (p = list; p != NULL; p = next) {
        next = p->fts_link;
        fts_free_list(p->child);
        free(p->fts_path);
        free(p->fts_statp);
        free(p);
    }
}

int fts_close(FTS *ftsp) {
    fts_free_list(ftsp->roots);
    free(ftsp);
    return 0;
}
