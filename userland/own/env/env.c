/* env.c -- 環境を表示し、環境を変えて
 * コマンドを起動する (自作、man env)
 *
 * 置き場は userland/own (自作)。名前は素の
 * env / printenv で、「素の名前 = 本物の移植」
 * の約束の例外である。理由は dc / bc / gzip /
 * diff / patch / tar と同じで、インターフェース
 * 互換の薄い自作であり、主成果物は libc の
 * environ 一族でこのコマンドはその利用者・
 * 副産物だからである。厚い機能が要るように
 * なったら BSD 移植で試す。
 *
 * printenv は同じ ELF の複製配置で、argv[0]
 * の末尾が printenv なら printenv として動く
 * (gunzip / zcat と同じ形)。
 *
 * コマンド起動は job_run_argv + job_wait で、
 * 現在の environ が明示的に渡る (libc/kosaba.h)。
 * -i / -u / NAME=value は自分の environ を
 * 変えてから起動する形なので、表示と起動で
 * 同じ表を見る。コマンド解決は ktime と同じ
 * Nish 順序 (cwd、/bin、/usr/bin、/mnt/sd、
 * 名前そのまま → 名前.elf)。PATH 環境化は
 * 段2で、ここではまだ固定順序である。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <err.h>
#include <kosaba.h>

static int printenv_mode;

static void usage(void) {
    if (printenv_mode)
        fprintf(stderr, "usage: printenv [name]\n");
    else
        fprintf(stderr,
            "usage: env [-i] [-u name]... "
            "[name=value]... [command [args ...]]\n");
    exit(1);
}

static void print_all(void) {
    int i;
    if (environ == NULL)
        return;
    for (i = 0; environ[i] != NULL; i++)
        printf("%s\n", environ[i]);
}

static int is_assignment(char *s) {
    int i;
    if (s[0] == 0 || s[0] == 61)
        return 0;
    for (i = 0; s[i] != 0; i++) {
        if (s[i] == 61)
            return 1;
    }
    return 0;
}

/* 候補パスを組み立てて job_run_argv を試す */
static int try_run(char *prefix, char *name, int elf,
                   char **argv) {
    char path[256];
    int n;
    n = snprintf(path, sizeof(path), "%s%s%s",
        prefix, name, elf ? ".elf" : "");
    if (n < 0 || n >= (int)sizeof(path))
        return -1;
    return kosaba_job_run_argv(path, argv);
}

static int run_command(char **argv) {
    char *dirs[4];
    int i;
    int job;
    if (strchr(argv[0], '/') != NULL)
        return kosaba_job_run_argv(argv[0], argv);
    dirs[0] = "";
    dirs[1] = "/bin/";
    dirs[2] = "/usr/bin/";
    dirs[3] = "/mnt/sd/";
    for (i = 0; i < 4; i++) {
        job = try_run(dirs[i], argv[0], 0, argv);
        if (job >= 1)
            return job;
        job = try_run(dirs[i], argv[0], 1, argv);
        if (job >= 1)
            return job;
    }
    return -1;
}

static int run_and_wait(char **argv) {
    int job;
    int status;
    job = run_command(argv);
    if (job < 1)
        errx(127, "%s: cannot run", argv[0]);
    status = kosaba_job_wait(job);
    if (status < 0) {
        fprintf(stderr, "env: exit status %d\n", status);
        return 1;
    }
    return status;
}

int main(int argc, char **argv) {
    char *base;
    int i;
    base = argv[0];
    if (base != NULL) {
        char *slash;
        slash = strrchr(base, '/');
        if (slash != NULL)
            base = slash + 1;
        if (strcmp(base, "printenv") == 0 ||
            strcmp(base, "printenv.elf") == 0)
            printenv_mode = 1;
    }
    if (printenv_mode) {
        char *value;
        if (argc == 1) {
            print_all();
            return 0;
        }
        if (argc != 2)
            usage();
        value = getenv(argv[1]);
        if (value == NULL)
            return 1;
        printf("%s\n", value);
        return 0;
    }
    i = 1;
    while (i < argc) {
        if (strcmp(argv[i], "-i") == 0 ||
            strcmp(argv[i], "-") == 0) {
            clearenv();
            i = i + 1;
        } else if (strcmp(argv[i], "-u") == 0) {
            if (i + 1 >= argc)
                usage();
            if (unsetenv(argv[i + 1]) < 0)
                errx(1, "unsetenv %s: invalid name",
                     argv[i + 1]);
            i = i + 2;
        } else if (strncmp(argv[i], "-u", 2) == 0 &&
                   argv[i][2] != 0) {
            if (unsetenv(argv[i] + 2) < 0)
                errx(1, "unsetenv %s: invalid name",
                     argv[i] + 2);
            i = i + 1;
        } else if (strcmp(argv[i], "--") == 0) {
            i = i + 1;
            break;
        } else {
            break;
        }
    }
    while (i < argc && is_assignment(argv[i])) {
        if (putenv(argv[i]) < 0)
            errx(1, "%s: invalid assignment", argv[i]);
        i = i + 1;
    }
    if (i >= argc) {
        print_all();
        return 0;
    }
    return run_and_wait(argv + i);
}
