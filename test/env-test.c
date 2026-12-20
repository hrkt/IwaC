/* env-test.c -- 環境変数の単体テスト
 * (設計は KosabaOS doc/env-design.md 段0・段1)
 *
 * ケースIDと根拠:
 * EN-01 ベアメタル入口の envp は NULL
 *       (自前判断。設計メモ 2.1)
 * EN-02 envp = NULL は空の環境。ベアメタルでは
 *       kosaba_init 自体が呼ばれず environ は
 *       NULL のままで、getenv は空として扱う
 *       (設計メモ 2.1)
 * EN-03 envp を写す。元の文字列を書き換えても
 *       environ は変わらない (設計メモ 2.5)
 * EN-04 重複名は後勝ち、不正要素は捨てる
 *       (自前判断。カーネル経由では弾かれる)
 * EN-05 getenv の不在・空名・= 入りは NULL
 *       (POSIX getenv)
 * EN-06 setenv の上書き・overwrite=0・空値
 *       (POSIX setenv)
 * EN-07 setenv の不正名・NULL 値は EINVAL
 *       (POSIX setenv)
 * EN-08 unsetenv と不在時の 0、不正名 EINVAL
 *       (POSIX unsetenv)
 * EN-09 putenv は写しを取る。元の書き換えが
 *       効かない (自前判断。man getenv)
 * EN-10 putenv の = 無しは削除、不正は EINVAL
 *       (BSD putenv の形、自前判断)
 * EN-11 clearenv で空になり、再び入れられる
 *       (BSD clearenv)
 * EN-12 表の成長 (64要素) と environ の走査
 *       (カーネル上限64要素に合わせる)
 * EN-13 利用者が代入した environ を写して操作
 *       し、元の表を触らない (自前判断)
 * EN-14 __kosaba_env_start の envp=NULL 再呼び出しで
 *       環境を消さない (自前判断。検証ハーネス)
 * 入力は固定文字列で作る。
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <err.h>

void __kosaba_env_start(int argc, char **argv, char **envp);

static int checks;
static int fails;

static void expect(int cond, char *id) {
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", id);
    }
}

static int env_len(void) {
    int n;
    n = 0;
    while (environ[n] != NULL)
        n = n + 1;
    return n;
}

int main(int argc, char **argv, char **envp) {
    char *initial[6];
    char *fake_argv[2];
    char buf[32];
    char name[16];
    int i;
    checks = 0;
    fails = 0;

    /* EN-01 / EN-02: ベアメタル入口の後
     * (スタートアップは呼ばれない) */
    expect(envp == NULL, "EN-01");
    expect(environ == NULL || environ[0] == NULL,
           "EN-02a");
    expect(getenv("PATH") == NULL, "EN-02b");
    expect(__progname != NULL, "EN-02c");
    fake_argv[0] = "env-test";
    fake_argv[1] = NULL;

    /* EN-03 / EN-04 */
    strcpy(buf, "FOO=one");
    initial[0] = buf;
    initial[1] = "BAR=two words";
    initial[2] = "FOO=second";
    initial[3] = "NOEQUALS";
    initial[4] = "=empty-name";
    initial[5] = NULL;
    __kosaba_env_start(1, fake_argv, initial);
    expect(strcmp(getenv("FOO"), "second") == 0,
           "EN-04a");
    expect(strcmp(getenv("BAR"), "two words") == 0,
           "EN-03a");
    expect(env_len() == 2, "EN-04b");
    strcpy(buf, "FOO=mutated");
    expect(strcmp(getenv("FOO"), "second") == 0,
           "EN-03b");

    /* EN-05 */
    expect(getenv("MISSING") == NULL, "EN-05a");
    expect(getenv("") == NULL, "EN-05b");
    expect(getenv("FOO=x") == NULL, "EN-05c");
    expect(getenv(NULL) == NULL, "EN-05d");

    /* EN-06 / EN-07 */
    expect(setenv("FOO", "third", 0) == 0, "EN-06a");
    expect(strcmp(getenv("FOO"), "second") == 0,
           "EN-06b");
    expect(setenv("FOO", "third", 1) == 0, "EN-06c");
    expect(strcmp(getenv("FOO"), "third") == 0,
           "EN-06d");
    expect(setenv("EMPTY", "", 1) == 0, "EN-06e");
    expect(getenv("EMPTY") != NULL &&
           getenv("EMPTY")[0] == 0, "EN-06f");
    errno = 0;
    expect(setenv("", "x", 1) == -1 &&
           errno == EINVAL, "EN-07a");
    errno = 0;
    expect(setenv("A=B", "x", 1) == -1 &&
           errno == EINVAL, "EN-07b");
    errno = 0;
    expect(setenv("A", NULL, 1) == -1 &&
           errno == EINVAL, "EN-07c");

    /* EN-08 */
    expect(unsetenv("BAR") == 0, "EN-08a");
    expect(getenv("BAR") == NULL, "EN-08b");
    expect(unsetenv("BAR") == 0, "EN-08c");
    errno = 0;
    expect(unsetenv("A=B") == -1 &&
           errno == EINVAL, "EN-08d");

    /* EN-09 / EN-10 */
    strcpy(buf, "PUT=before");
    expect(putenv(buf) == 0, "EN-09a");
    strcpy(buf, "PUT=after!!");
    expect(strcmp(getenv("PUT"), "before") == 0,
           "EN-09b");
    expect(putenv("PUT") == 0, "EN-10a");
    expect(getenv("PUT") == NULL, "EN-10b");
    errno = 0;
    expect(putenv("=x") == -1 && errno == EINVAL,
           "EN-10c");
    errno = 0;
    expect(putenv(NULL) == -1 && errno == EINVAL,
           "EN-10d");

    /* EN-11 */
    expect(clearenv() == 0, "EN-11a");
    expect(env_len() == 0, "EN-11b");
    expect(setenv("AGAIN", "1", 1) == 0, "EN-11c");
    expect(strcmp(getenv("AGAIN"), "1") == 0,
           "EN-11d");

    /* EN-12 */
    clearenv();
    for (i = 0; i < 64; i++) {
        snprintf(name, sizeof(name), "V%d", i);
        if (setenv(name, "x", 1) != 0)
            break;
    }
    expect(i == 64, "EN-12a");
    expect(env_len() == 64, "EN-12b");
    expect(strcmp(getenv("V63"), "x") == 0, "EN-12c");
    expect(environ[64] == NULL, "EN-12d");

    /* EN-13 */
    {
        char *mine[3];
        mine[0] = "MINE=1";
        mine[1] = "KEEP=2";
        mine[2] = NULL;
        environ = mine;
        expect(setenv("MINE", "changed", 1) == 0,
               "EN-13a");
        expect(strcmp(mine[0], "MINE=1") == 0,
               "EN-13b");
        expect(strcmp(getenv("MINE"), "changed") == 0,
               "EN-13c");
        expect(strcmp(getenv("KEEP"), "2") == 0,
               "EN-13d");
    }

    /* EN-14 */
    __kosaba_env_start(1, fake_argv, NULL);
    expect(strcmp(getenv("MINE"), "changed") == 0,
           "EN-14");

    if (fails == 0)
        printf("ALL OK (%d checks)\n", checks);
    else
        printf("%d FAILS (%d checks)\n", fails, checks);
    return fails;
}
