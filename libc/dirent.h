/* dirent.h -- ディレクトリの列挙 (設計は doc/libc.md)
 *
 * KosabaOS の readdir システムコール (7) の上に
 * POSIX の opendir / readdir / closedir を載せる。
 * OS 側は「番号を指定して 1 件ずつ名前を取る」形
 * なので、DIR はパスと次の番号を覚えるだけになる。
 * 途中でファイルが増減すると番号がずれるのは
 * OS 側の仕様そのまま (man/dirent.md 参照)。
 */
#ifndef DIRENT_H
#define DIRENT_H

#include <sys/types.h>

/* d_type の値 (BSD と同じ番号) */
#define DT_UNKNOWN 0
#define DT_FIFO    1
#define DT_CHR     2
#define DT_DIR     4
#define DT_BLK     6
#define DT_REG     8
#define DT_LNK    10
#define DT_SOCK   12

struct dirent {
    ino_t d_ino;            /* inode 相当 (今は 0) */
    unsigned char d_type;   /* DT_REG / DT_DIR */
    unsigned char d_namlen; /* d_name の長さ (BSD 拡張) */
    char d_name[64];
};

/* DIR の中身は本来隠すものだが、iwac に前方宣言が
 * 無いためここで定義する。利用側は触らないこと */
struct __dir {
    char *path;
    int index;
    struct dirent ent;
};
typedef struct __dir DIR;

DIR *opendir(char *name);
struct dirent *readdir(DIR *dirp);
int closedir(DIR *dirp);
void rewinddir(DIR *dirp);

#endif
