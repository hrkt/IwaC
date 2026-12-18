/* ktime.c -- コマンドの実時間を測る (自作)
 *
 * 本物の time は fork + exec + wait4 +
 * getrusage 前提で KosabaOS に無いので、
 * job_run / job_wait と uptime で組んだ
 * 自作版。ユーザー時間とシステム時間の
 * 区別は OS に計測が無いので実時間だけ。
 *
 * コマンド解決は Nish を真似る: 名前に /
 * があればそのまま、無ければ cwd、/bin、
 * /usr/bin、/mnt/sd の順に、名前そのまま
 * と名前.elf を試す。試す方法は job_run
 * そのもので、起動できたらそれが答え。
 * 実行ビットの確認は OS 側 (job_run) に
 * 任せる点が Nish と違う (Nish は候補を
 * 実行可能なものだけに絞る)。
 *
 * 引数は空白でつないで 1 本の文字列にする
 * (OS の入口の約束。引用符やエスケープは
 * 扱わないので、空白を含む引数は渡せない)。
 * 上限は 511 バイト・16 要素。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <err.h>

int kosaba_job_run(char *path, char *args);
int kosaba_job_wait(int job);

static int pflag;

static void
usage(void)
{
    fprintf(stderr, "usage: ktime [-p] command [args ...]\n");
    exit(1);
}

static long
now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* 候補パスを組み立てて job_run を試す。
 * 起動できたらジョブ番号、だめなら -1 */
static int
try_run(char *prefix, char *name, int elf, char *args)
{
    char path[256];
    int n;
    n = snprintf(path, sizeof(path), "%s%s%s",
        prefix, name, elf ? ".elf" : "");
    if (n < 0 || n >= (int)sizeof(path))
        return -1;
    return kosaba_job_run(path, args);
}

static int
run_command(char *name, char *args)
{
    char *dirs[4];
    int i;
    int job;
    if (strchr(name, '/') != NULL)
        return kosaba_job_run(name, args);
    dirs[0] = "";
    dirs[1] = "/bin/";
    dirs[2] = "/usr/bin/";
    dirs[3] = "/mnt/sd/";
    for (i = 0; i < 4; i++) {
        job = try_run(dirs[i], name, 0, args);
        if (job >= 1)
            return job;
        job = try_run(dirs[i], name, 1, args);
        if (job >= 1)
            return job;
    }
    return -1;
}

int
main(int argc, char **argv)
{
    char args[512];
    int i;
    int n;
    int job;
    int status;
    long start;
    long elapsed;
    double sec;
    if (argc >= 2 && strcmp(argv[1], "-p") == 0) {
        pflag = 1;
        argc--;
        argv++;
    }
    if (argc < 2)
        usage();
    if (argc > 16)
        errx(1, "too many arguments (max 16)");
    /* 引数文字列: argv[1] 以降を空白でつなぐ。
     * 先頭要素が子の argv[0] になる */
    n = 0;
    args[0] = 0;
    for (i = 1; i < argc; i++) {
        int len;
        len = strlen(argv[i]);
        if (n + len + 1 >= (int)sizeof(args))
            errx(1, "arguments too long (max 511 bytes)");
        if (i > 1)
            args[n++] = ' ';
        strcpy(args + n, argv[i]);
        n += len;
    }
    start = now_ms();
    job = run_command(argv[1], args);
    if (job < 1)
        errx(127, "%s: cannot run", argv[1]);
    status = kosaba_job_wait(job);
    elapsed = now_ms() - start;
    sec = elapsed / 1000.0;
    if (pflag) {
        fprintf(stderr, "real %.2f\n", sec);
        fprintf(stderr, "user 0.00\n");
        fprintf(stderr, "sys 0.00\n");
    } else {
        fprintf(stderr, "%9.2f real %9.2f user %9.2f sys\n",
            sec, 0.0, 0.0);
    }
    if (status < 0) {
        /* -2 は保護違反、-1 はジョブが無い。
         * シグナル終了は -(100 + 番号) */
        fprintf(stderr, "ktime: exit status %d\n", status);
        return 1;
    }
    return status;
}
