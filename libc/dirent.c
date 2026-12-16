/* dirent.c -- opendir / readdir / closedir
 * (設計は doc/libc.md、使い方は man/dirent.md)
 *
 * OS 側の口は kosaba_readdir (kosaba_io.c):
 * 番号を指定して要素名を 1 件取る。戻り値は
 * 1 = ファイル、2 = ディレクトリ、0 = 終わり、
 * -1 = そのディレクトリは無い。DIR はパスと
 * 次の番号を持つ。名前バッファは OS 側が
 * 32 バイトなので、長い名前はそこで切れる。
 */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int kosaba_readdir(int index, char *name, char *path);

DIR *opendir(char *name) {
    struct stat sb;
    DIR *d;
    if (stat(name, &sb) != 0)
        return (DIR *)0;    /* errno は stat が付けた */
    if (!S_ISDIR(sb.st_mode)) {
        errno = ENOTDIR;
        return (DIR *)0;
    }
    d = (DIR *)malloc(sizeof(struct __dir));
    if (d == (DIR *)0) {
        errno = ENOMEM;
        return (DIR *)0;
    }
    d->path = (char *)malloc(strlen(name) + 1);
    if (d->path == (char *)0) {
        free(d);
        errno = ENOMEM;
        return (DIR *)0;
    }
    strcpy(d->path, name);
    d->index = 0;
    return d;
}

struct dirent *readdir(DIR *dirp) {
    char name[32];
    int r;
    r = kosaba_readdir(dirp->index, name, dirp->path);
    if (r == 0)
        return (struct dirent *)0;  /* 終わり。errno は変えない */
    if (r < 0) {
        errno = ENOENT;
        return (struct dirent *)0;
    }
    dirp->index++;
    dirp->ent.d_ino = 0;
    dirp->ent.d_type = (r == 2) ? DT_DIR : DT_REG;
    dirp->ent.d_namlen = strlen(name);
    strcpy(dirp->ent.d_name, name);
    return &dirp->ent;
}

int closedir(DIR *dirp) {
    free(dirp->path);
    free(dirp);
    return 0;
}

void rewinddir(DIR *dirp) {
    dirp->index = 0;
}
