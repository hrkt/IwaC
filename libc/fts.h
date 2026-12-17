/* fts.h -- ディレクトリの木を辿る (設計は doc/libc.md)
 *
 * BSD の fts(3) のうち、ls が使う範囲を実装する。
 * 使い方は man/fts.md。実装は libc/fts.c で、
 * opendir/readdir と stat の上に載る。
 */
#ifndef FTS_H
#define FTS_H

#include <sys/types.h>
#include <sys/stat.h>

/* fts_open のオプション (BSD と同じ番号) */
#define FTS_COMFOLLOW 0x0001    /* 引数のリンクを辿る */
#define FTS_LOGICAL   0x0002    /* リンクを辿る */
#define FTS_NOCHDIR   0x0004    /* chdir しない */
#define FTS_NOSTAT    0x0008    /* stat を取らない */
#define FTS_PHYSICAL  0x0010    /* リンクを辿らない */
#define FTS_SEEDOT    0x0020    /* "." と ".." も返す */
#define FTS_XDEV      0x0040    /* 別のデバイスへ降りない */
#define FTS_WHITEOUT  0x0080
#define FTS_OPTIONMASK 0x00ff

/* fts_children のオプション */
#define FTS_NAMEONLY  0x0100    /* 名前だけ (stat なし) */

/* fts_set の指示 */
#define FTS_AGAIN     1         /* もう一度返す */
#define FTS_FOLLOW    2         /* リンクを辿る */
#define FTS_NOINSTR   3         /* 指示なしに戻す */
#define FTS_SKIP      4         /* この木へ降りない */

/* fts_info の値 */
#define FTS_D         1         /* ディレクトリ (降りる前) */
#define FTS_DC        2         /* ディレクトリの循環 */
#define FTS_DEFAULT   3         /* その他 */
#define FTS_DNR       4         /* 読めないディレクトリ */
#define FTS_DOT       5         /* "." か ".." */
#define FTS_DP        6         /* ディレクトリ (降りた後) */
#define FTS_ERR       7         /* エラー */
#define FTS_F         8         /* 通常ファイル */
#define FTS_INIT      9         /* 初期化中 */
#define FTS_NS        10        /* stat できない */
#define FTS_NSOK      11        /* stat なしでよい */
#define FTS_SL        12        /* シンボリックリンク */
#define FTS_SLNONE    13        /* 切れたリンク */

#define FTS_ROOTLEVEL 0
#define FTS_ROOTPARENTLEVEL (-1)

struct _ftsent {
    struct _ftsent *fts_cycle;      /* 循環の相手 (今は使わない) */
    struct _ftsent *fts_parent;     /* 親 */
    struct _ftsent *fts_link;       /* 子リストの次の要素 */
    long fts_number;        /* 利用側が自由に使う */
    void *fts_pointer;      /* 利用側が自由に使う */
    char *fts_accpath;      /* アクセス用のパス */
    char *fts_path;         /* 根からのパス */
    int fts_errno;          /* エラーの理由 */
    int fts_symfd;
    short fts_pathlen;      /* fts_path の長さ */
    short fts_namelen;      /* fts_name の長さ */
    short fts_level;        /* 深さ (根は FTS_ROOTLEVEL) */
    short fts_info;         /* FTS_D など */
    short fts_flags;
    short fts_instr;        /* fts_set の指示 */
    struct stat *fts_statp; /* stat の結果 */
    char fts_name[256];     /* 要素名 (根は引数のまま) */
    /* ここから先はこの実装の内部 */
    struct _ftsent *child;          /* 子リストの先頭 */
    struct _ftsent *stack_next;     /* 辿る途中のスタック */
    int state;              /* 0 = 未訪問、1 = 降りた、2 = 済み */
    int built;              /* 子リストを作ったか */
    int nostat;             /* stat を取っていない子か */
};

/* FTS の中身は本来隠すものだが、iwac に前方宣言が
 * 無いためここで定義する。利用側は触らないこと */
struct _fts {
    struct _ftsent *fts_cur;        /* 直近に返した要素 */
    struct _ftsent *fts_child;      /* 子リストの先頭 (作業用) */
    struct _ftsent **fts_array;
    int fts_dev;
    char *fts_path;
    int fts_rfd;
    int fts_cwd_fd;
    int fts_options;
    void *fts_compar;       /* 比較関数 (型は fts_open 参照) */
    /* ここから先はこの実装の内部 */
    struct _ftsent *roots;          /* 根のリスト */
    struct _ftsent *stack;          /* 辿る途中のスタック */
    struct _ftsent *last_dir;       /* 直近に返したディレクトリ */
    struct _ftsent *pending;        /* 子を積む前のディレクトリ */
    int started;            /* fts_read を始めたか */
};

typedef struct _fts FTS;
typedef struct _ftsent FTSENT;

FTS *fts_open(char **path_argv, int options,
              int (*compar)(const FTSENT **, const FTSENT **));
FTSENT *fts_read(FTS *ftsp);
FTSENT *fts_children(FTS *ftsp, int options);
int fts_set(FTS *ftsp, FTSENT *p, int instr);
int fts_close(FTS *ftsp);

#endif
