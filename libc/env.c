/* env.c -- 環境変数 (environ 一族) と
 * スタートアップ __kosaba_env_start
 * (設計は KosabaOS doc/env-design.md 段0・段1、
 * man getenv)
 *
 * 参照仕様: POSIX の getenv / setenv /
 * unsetenv (XBD の環境変数と XSH の各関数) と、
 * putenv / clearenv は POSIX 2024 / BSD の形。
 * 実装は自前で、既存実装のソースは参照しない
 * (doc/clean-room.md)。
 *
 * environ は libc が所有する表である。入口の
 * envp (a2) は子のスタック上の文字列を指す
 * だけなので、起動時に写しを取る。envp = NULL
 * (古いカーネル、ベアメタル) は空の環境。
 *
 * environ を使うプログラムだけがレシピに
 * libc/env.c を足す。足さないプログラムは
 * 従来どおりで、environ は NULL のまま
 * (子起動はカーネルの起動時環境引き継ぎに
 * 落ちる)。全プログラムへ強制すると mv の
 * 翻訳単位がノード数上限に当たったため、
 * __progname の kosaba_init (err.c) とは
 * 分けて、入口が両方を呼ぶ形にした。
 */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <err.h>

/* 空の環境を指す番兵。スタートアップ後は
 * environ は常に NULL 終端の表を指す。
 * 初期化前は NULL で、getenv 等は空として扱う
 * (ファイル範囲の初期化子に配列名を書けない
 * 言語の制約のため) */
static char *env_empty[1];
char **environ;

/* 所有する表と容量 (NULL 終端込みの要素数)。
 * 利用者が environ へ自分の表を代入しても、
 * 所有表は別に覚えておいて解放できるように
 * する */
static char **env_table;
static int env_cap;
static int env_inited;

static int env_count(void) {
    int n;
    n = 0;
    if (environ == NULL)
        return 0;
    while (environ[n] != NULL)
        n = n + 1;
    return n;
}

/* "NAME=value" の名前部分の長さ。= が無ければ -1 */
static int env_name_len(char *s) {
    int i;
    if (s == NULL)
        return -1;
    for (i = 0; s[i] != 0; i++) {
        if (s[i] == 61)
            return i;
    }
    return -1;
}

static int env_find(char *name, int nlen) {
    int i;
    if (environ == NULL)
        return -1;
    for (i = 0; environ[i] != NULL; i++) {
        if (env_name_len(environ[i]) == nlen &&
            strncmp(environ[i], name, nlen) == 0)
            return i;
    }
    return -1;
}

static char *env_dup(char *s) {
    int len;
    char *p;
    len = strlen(s) + 1;
    p = malloc(len);
    if (p == NULL)
        return NULL;
    memcpy(p, s, len);
    return p;
}

/* 所有表だけを解放する (environ が利用者の
 * 表を指していても触らない) */
static void env_free_table(void) {
    int i;
    if (env_table == NULL)
        return;
    for (i = 0; env_table[i] != NULL; i++)
        free(env_table[i]);
    free(env_table);
    env_table = NULL;
    env_cap = 0;
}

/* environ を所有表にする。利用者が environ へ
 * 自分の表を代入していた場合は、文字列ごと
 * 写してから操作する (元の表は触らない)。
 * 失敗したら -1 (errno = ENOMEM) で元のまま */
static int env_ensure_owned(void) {
    char **table;
    int n;
    int cap;
    int i;
    if (env_table != NULL && environ == env_table)
        return 0;
    n = env_count();
    cap = n + 8;
    table = malloc(cap * sizeof(char *));
    if (table == NULL) {
        errno = ENOMEM;
        return -1;
    }
    for (i = 0; i < n; i++) {
        table[i] = env_dup(environ[i]);
        if (table[i] == NULL) {
            while (i > 0) {
                i = i - 1;
                free(table[i]);
            }
            free(table);
            errno = ENOMEM;
            return -1;
        }
    }
    table[n] = NULL;
    env_free_table();
    env_table = table;
    environ = table;
    env_cap = cap;
    return 0;
}

static void env_free_all(void) {
    env_free_table();
    environ = env_empty;
}

/* getenv は libc/stdlib.c にある (environ が
 * NULL の間は常に NULL を返す受け口を兼ねる) */

static int env_valid_name(char *name) {
    if (name == NULL || name[0] == 0)
        return 0;
    if (env_name_len(name) >= 0)
        return 0;
    return 1;
}

/* "NAME=value" 1要素を入れる (写しを取る)。
 * overwrite が 0 で既にあれば何もしない */
static int env_put_entry(char *entry, int overwrite) {
    int nlen;
    int i;
    int n;
    char *copy;
    char **table;
    nlen = env_name_len(entry);
    if (nlen <= 0) {
        errno = EINVAL;
        return -1;
    }
    i = env_find(entry, nlen);
    if (i >= 0 && !overwrite)
        return 0;
    copy = env_dup(entry);
    if (copy == NULL) {
        errno = ENOMEM;
        return -1;
    }
    if (env_ensure_owned() < 0) {
        free(copy);
        return -1;
    }
    /* ensure_owned で表が写った場合に備えて
     * 位置を引き直す */
    i = env_find(entry, nlen);
    if (i >= 0) {
        free(environ[i]);
        environ[i] = copy;
        return 0;
    }
    n = env_count();
    if (n + 2 > env_cap) {
        int cap;
        cap = env_cap * 2;
        if (cap < n + 8)
            cap = n + 8;
        table = realloc(environ, cap * sizeof(char *));
        if (table == NULL) {
            free(copy);
            errno = ENOMEM;
            return -1;
        }
        environ = table;
        env_table = table;
        env_cap = cap;
    }
    environ[n] = copy;
    environ[n + 1] = NULL;
    return 0;
}

int setenv(char *name, char *value, int overwrite) {
    int nlen;
    int vlen;
    char *entry;
    int r;
    if (!env_valid_name(name) || value == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (!overwrite && getenv(name) != NULL)
        return 0;
    nlen = strlen(name);
    vlen = strlen(value);
    entry = malloc(nlen + vlen + 2);
    if (entry == NULL) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(entry, name, nlen);
    entry[nlen] = 61;
    memcpy(entry + nlen + 1, value, vlen + 1);
    r = env_put_entry(entry, overwrite);
    free(entry);
    return r;
}

int unsetenv(char *name) {
    int i;
    int n;
    if (!env_valid_name(name)) {
        errno = EINVAL;
        return -1;
    }
    i = env_find(name, strlen(name));
    if (i < 0)
        return 0;
    if (env_ensure_owned() < 0)
        return -1;
    i = env_find(name, strlen(name));
    if (i < 0)
        return 0;
    free(environ[i]);
    n = env_count();
    while (i + 1 < n) {
        environ[i] = environ[i + 1];
        i = i + 1;
    }
    environ[n - 1] = NULL;
    return 0;
}

/* putenv: POSIX では渡した文字列自体が環境の
 * 一部になり、呼び出し側は書き換えては
 * ならない。ここでは写しを取る割り切り
 * (man getenv に明記)。所有権の追跡を持たず
 * に済み、呼び出し側は文字列を自由に扱える。
 * "=" の無い文字列はその名前を消す */
int putenv(char *string) {
    if (string == NULL || string[0] == 0 ||
        string[0] == 61) {
        errno = EINVAL;
        return -1;
    }
    if (env_name_len(string) < 0)
        return unsetenv(string);
    return env_put_entry(string, 1);
}

int clearenv(void) {
    env_free_all();
    /* 空の所有表を用意する。確保に失敗しても
     * 環境は空であり、environ は番兵を指す */
    if (env_ensure_owned() < 0)
        return -1;
    return 0;
}

/* 起動時の envp を所有表へ写す。envp = NULL は
 * 空の環境。形の合わない要素 (空の名前、= が
 * 無い) は捨て、重複した名前は後勝ちで畳む
 * (カーネル経由では重複・不正は起動前に
 * 弾かれるので、これは手渡しの envp 向け) */
void __kosaba_env_init(char **envp) {
    int i;
    env_free_all();
    env_inited = 1;
    if (envp == NULL)
        return;
    for (i = 0; envp[i] != NULL; i++)
        env_put_entry(envp[i], 1);
}

/* スタートアップ: iwac の入口が kosaba_init の
 * 後、main の前に呼ぶ約束 (__kosaba_env_start)。
 * このファイルがリンクされている場合だけ
 * 呼ばれる。envp = NULL の再呼び出し (検証
 * ハーネスが main の中から手で呼ぶ形) では、
 * 既に用意した環境を消さない。envp を渡せば
 * 作り直す */
void __kosaba_env_start(int argc, char *argv[],
                        char **envp) {
    if (argc > 0 && argv != NULL && argv[0] != NULL)
        __progname = argv[0];
    if (envp != NULL || !env_inited)
        __kosaba_env_init(envp);
}
