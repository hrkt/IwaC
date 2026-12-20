/* patch.c -- パッチ適用 (自作、段0)
 *
 * 主成果物は libc の核 (patchcore.h /
 * patchcore.c、解析と適用の2段) で、この
 * コマンドは核の利用者であり副産物。薄く保ち、
 * 厚い機能 (context / ed 形式、対話、番号付き
 * バックアップ、git rename / copy / binary
 * patch の実適用等) は自作で追いかけない。
 * 厚い機能が欲しくなったら BSD 系の移植で
 * 試す対象である (doc/patch-inventory.md)。
 *
 * 名前は素の patch を使う。名前の約束 (素の
 * 名前=本物の移植) の例外で、理由は POSIX の
 * 範囲で形式互換・相互運用できる自作である
 * こと。fgrep、gzip、diff の前例に倣う。
 *
 * 参照仕様: POSIX の patch ユーティリティ仕様
 * (オプション、形式の自動判定、-p のパス剥がし、
 * 逆適用、終了ステータス 0/1/2) と unified /
 * normal 形式、git diff 拡張ヘッダの公開記述。
 * 公開仕様を基準にクリーンルームで自作した。
 * 既存 patch の実装ソースは参照していない。
 *
 * 段0の範囲: unified + normal、git ヘッダの
 * 読み飛ばしと作成・削除判定、offset 走査と
 * fuzz 既定2、-p / -i / -d / -R / -N / -C
 * (--dry-run) / -b / -r / -f / -s / -o / -u / -n。
 * 書き換えはメモリ上で適用し、一時ファイルへ
 * 書いてから rename する。失敗時に元を壊さない
 * ことが要で、rename がコピー+unlink で原子的
 * でない点は割り切り (man patch)。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <patchcore.h>

static char *prog;
static int opt_strip;      /* -1 は無指定 */
static int opt_reverse;
static int opt_ignore_applied;
static int opt_dry_run;
static int opt_backup;
static int opt_force;
static int opt_quiet;
static int opt_format;     /* 0 は自動判定 */
static char *opt_reject;
static char *opt_outfile;

/* バックアップ済みの対象名 (.orig は最初の
 * 1回だけ、という POSIX の定め)。 */
static char **backed_up;
static size_t backed_up_len;

static void
usage(void)
{
    fprintf(stderr,
        "usage: %s [-bCfNRsun] [-p num] "
        "[-i patchfile] [-d dir] [-r rejectfile] "
        "[-o outfile] [file]\n", prog);
    exit(2);
}

static void *
xmalloc(size_t n)
{
    void *p;

    if (n == 0)
        n = 1;
    p = malloc(n);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", prog);
        exit(2);
    }
    return p;
}

static void *
xrealloc(void *ptr, size_t n)
{
    void *p;

    if (n == 0)
        n = 1;
    p = realloc(ptr, n);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", prog);
        exit(2);
    }
    return p;
}

static char *
xstrdup(char *s)
{
    char *p;
    size_t n;

    n = strlen(s) + 1;
    p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

static char *
span_to_string(struct patch_span *span)
{
    char *s;

    s = xmalloc(span->len + 1);
    memcpy(s, span->ptr, span->len);
    s[span->len] = 0;
    return s;
}

/* ファイル全体を読む。name が NULL なら標準入力。
 * 読めなければ NULL を返し errno を残す。 */
static unsigned char *
read_whole(char *name, size_t *size_out)
{
    FILE *fp;
    unsigned char *data;
    size_t cap;
    size_t size;
    size_t got;

    if (name == NULL) {
        fp = stdin;
    } else {
        fp = fopen(name, "rb");
        if (fp == NULL)
            return NULL;
    }
    cap = 8192;
    size = 0;
    data = xmalloc(cap);
    for (;;) {
        if (size == cap) {
            cap = cap * 2;
            data = xrealloc(data, cap);
        }
        got = fread(data + size, 1, cap - size, fp);
        size += got;
        if (got == 0) {
            if (ferror(fp)) {
                if (fp != stdin)
                    fclose(fp);
                free(data);
                return NULL;
            }
            break;
        }
    }
    if (fp != stdin)
        fclose(fp);
    *size_out = size;
    return data;
}

/* 対象本文を行に分ける。改行の有無は行の
 * 同一性に含める (核の約束)。 */
static struct patch_line *
split_lines(unsigned char *data, size_t size,
    size_t *nlines_out)
{
    struct patch_line *lines;
    size_t cap;
    size_t n;
    size_t start;
    size_t i;

    cap = 256;
    n = 0;
    lines = xmalloc(cap * sizeof(struct patch_line));
    start = 0;
    for (i = 0; i < size; i++) {
        if (data[i] == '\n') {
            if (n == cap) {
                cap = cap * 2;
                lines = xrealloc(lines,
                    cap * sizeof(struct patch_line));
            }
            lines[n].text.ptr = data + start;
            lines[n].text.len = i - start;
            lines[n].has_newline = 1;
            lines[n].kind = PATCH_LINE_CONTEXT;
            n++;
            start = i + 1;
        }
    }
    if (start < size) {
        if (n == cap) {
            cap = cap * 2;
            lines = xrealloc(lines,
                cap * sizeof(struct patch_line));
        }
        lines[n].text.ptr = data + start;
        lines[n].text.len = size - start;
        lines[n].has_newline = 0;
        lines[n].kind = PATCH_LINE_CONTEXT;
        n++;
    }
    *nlines_out = n;
    return lines;
}

static int
has_nul(unsigned char *data, size_t size)
{
    size_t i;

    for (i = 0; i < size; i++) {
        if (data[i] == 0)
            return 1;
    }
    return 0;
}

/* -p のパス剥がし。無指定 (-1) は basename のみ
 * (POSIX の定め)。剥がし切れなければ NULL。 */
static char *
strip_path(char *name, int strip)
{
    char *p;
    int i;

    if (strip < 0) {
        p = strrchr(name, '/');
        return xstrdup(p != NULL ? p + 1 : name);
    }
    p = name;
    for (i = 0; i < strip; i++) {
        p = strchr(p, '/');
        if (p == NULL)
            return NULL;
        p++;
    }
    if (*p == 0)
        return NULL;
    return xstrdup(p);
}

/* パスの安全 (自前判断): 剥がした後の絶対パスと
 * .. 要素は拒否し、対象をカレント配下に閉じる。
 * 対象引数を明示した場合はこの限りではない。 */
static int
path_is_safe(char *path)
{
    char *p;

    if (path == NULL || path[0] == 0 || path[0] == '/')
        return 0;
    p = path;
    for (;;) {
        if (p[0] == '.' && p[1] == '.' &&
            (p[2] == '/' || p[2] == 0))
            return 0;
        p = strchr(p, '/');
        if (p == NULL)
            return 1;
        p++;
    }
}

static int
write_lines(FILE *fp, struct patch_line *lines,
    size_t nlines)
{
    size_t i;

    for (i = 0; i < nlines; i++) {
        if (lines[i].text.len > 0 &&
            fwrite(lines[i].text.ptr, 1,
            lines[i].text.len, fp) != lines[i].text.len)
            return -1;
        if (lines[i].has_newline && fputc('\n', fp) < 0)
            return -1;
    }
    return 0;
}

static int
already_backed_up(char *target)
{
    size_t i;

    for (i = 0; i < backed_up_len; i++) {
        if (strcmp(backed_up[i], target) == 0)
            return 1;
    }
    return 0;
}

/* .orig バックアップ。元の本文はメモリにある
 * ので、それを書く。最初の1回だけ。 */
static int
make_backup(char *target, unsigned char *data,
    size_t size)
{
    char *path;
    FILE *fp;
    int ok;

    if (already_backed_up(target))
        return 0;
    path = xmalloc(strlen(target) + 6);
    sprintf(path, "%s.orig", target);
    fp = fopen(path, "wb");
    if (fp == NULL) {
        fprintf(stderr, "%s: %s: %s\n", prog, path,
            strerror(errno));
        free(path);
        return -1;
    }
    ok = size == 0 || fwrite(data, 1, size, fp) == size;
    if (fclose(fp) != 0)
        ok = 0;
    free(path);
    if (!ok) {
        fprintf(stderr, "%s: %s: cannot write backup\n",
            prog, target);
        return -1;
    }
    backed_up = xrealloc(backed_up,
        (backed_up_len + 1) * sizeof(char *));
    backed_up[backed_up_len++] = xstrdup(target);
    return 0;
}

/* 親ディレクトリを作る (作成パッチ用、自前判断)。
 * 既にある所は素通りする。 */
static int
make_parents(char *path)
{
    char *copy;
    char *p;
    struct stat st;

    copy = xstrdup(path);
    for (p = copy + 1; *p != 0; p++) {
        if (*p == '/') {
            *p = 0;
            if (stat(copy, &st) != 0 &&
                mkdir(copy, 0777) != 0) {
                fprintf(stderr, "%s: %s: %s\n",
                    prog, copy, strerror(errno));
                free(copy);
                return -1;
            }
            *p = '/';
        }
    }
    free(copy);
    return 0;
}

/* 一時ファイルへ書いて rename で置き換える。
 * mkstemp が無いため、候補名の空きを stat で
 * 確かめてから作る。確認と作成の間の競合は
 * 塞げない割り切り (man patch)。失敗時は
 * 一時ファイルを消し、元はそのまま残る
 * (rename の途中失敗だけは守れない)。 */
static int
write_via_temp(char *target, struct patch_line *lines,
    size_t nlines, int mode)
{
    char *temp;
    FILE *fp;
    struct stat st;
    int counter;
    int ok;

    temp = xmalloc(strlen(target) + 32);
    for (counter = 0; counter < 100; counter++) {
        sprintf(temp, "%s.patchtmp%d.%d", target,
            (int)getpid(), counter);
        if (stat(temp, &st) != 0)
            break;
    }
    if (counter >= 100) {
        fprintf(stderr,
            "%s: %s: cannot find temporary name\n",
            prog, target);
        free(temp);
        return -1;
    }
    fp = fopen(temp, "wb");
    if (fp == NULL) {
        fprintf(stderr, "%s: %s: %s\n", prog, temp,
            strerror(errno));
        free(temp);
        return -1;
    }
    ok = write_lines(fp, lines, nlines) == 0;
    if (fclose(fp) != 0)
        ok = 0;
    if (!ok) {
        fprintf(stderr, "%s: %s: cannot write\n",
            prog, temp);
        unlink(temp);
        free(temp);
        return -1;
    }
    if (mode != 0)
        chmod(temp, (mode_t)(mode & 0777));
    if (rename(temp, target) != 0) {
        fprintf(stderr, "%s: %s: %s\n", prog, target,
            strerror(errno));
        unlink(temp);
        free(temp);
        return -1;
    }
    free(temp);
    return 0;
}

static void
write_span_line(FILE *fp, char *prefix,
    struct patch_line *line)
{
    fputs(prefix, fp);
    if (line->text.len > 0)
        fwrite(line->text.ptr, 1, line->text.len, fp);
    fputc('\n', fp);
    if (!line->has_newline)
        fputs("\\ No newline at end of file\n", fp);
}

static void
write_range(FILE *fp, uint32_t start, uint32_t count)
{
    if (count == 1)
        fprintf(fp, "%u", (unsigned int)start);
    else
        fprintf(fp, "%u,%u", (unsigned int)start,
            (unsigned int)(start + count - 1));
}

/* reject ファイル。形式は入力形式のまま出す
 * (unified 入力の reject 形式は POSIX では
 * 実装定義。自前判断)。 */
static int
write_reject(char *target, struct patch_file *file,
    struct patch_hunk *hunks, struct patch_line *lines)
{
    char *path;
    FILE *fp;
    size_t hi;
    size_t i;
    char *old_name;
    char *new_name;

    if (opt_reject != NULL) {
        path = xstrdup(opt_reject);
    } else {
        path = xmalloc(strlen(target) + 5);
        sprintf(path, "%s.rej", target);
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        fprintf(stderr, "%s: %s: %s\n", prog, path,
            strerror(errno));
        free(path);
        return -1;
    }
    if (file->format == PATCH_FORMAT_UNIFIED) {
        old_name = file->old_name.len > 0 ?
            span_to_string(&file->old_name) :
            xstrdup(target);
        new_name = file->new_name.len > 0 ?
            span_to_string(&file->new_name) :
            xstrdup(target);
        fprintf(fp, "--- %s\n+++ %s\n", old_name,
            new_name);
        free(old_name);
        free(new_name);
    }
    for (hi = 0; hi < file->hunk_count; hi++) {
        struct patch_hunk *hunk;

        hunk = &hunks[file->first_hunk + hi];
        if (hunk->status != PATCH_HUNK_REJECTED)
            continue;
        if (file->format == PATCH_FORMAT_UNIFIED) {
            fprintf(fp, "@@ -%u,%u +%u,%u @@\n",
                (unsigned int)hunk->old_start,
                (unsigned int)hunk->old_count,
                (unsigned int)hunk->new_start,
                (unsigned int)hunk->new_count);
            for (i = 0; i < hunk->line_count; i++) {
                struct patch_line *pl;

                pl = &lines[hunk->first_line + i];
                write_span_line(fp,
                    pl->kind == PATCH_LINE_CONTEXT ?
                    " " :
                    pl->kind == PATCH_LINE_DELETE ?
                    "-" : "+", pl);
            }
        } else {
            int cmd;

            cmd = hunk->old_count == 0 ? 'a' :
                hunk->new_count == 0 ? 'd' : 'c';
            if (cmd == 'a') {
                fprintf(fp, "%u", 
                    (unsigned int)hunk->old_start);
            } else {
                write_range(fp, hunk->old_start,
                    hunk->old_count);
            }
            fputc(cmd, fp);
            if (cmd == 'd') {
                fprintf(fp, "%u",
                    (unsigned int)hunk->new_start);
            } else {
                write_range(fp, hunk->new_start,
                    hunk->new_count);
            }
            fputc('\n', fp);
            for (i = 0; i < hunk->line_count; i++) {
                struct patch_line *pl;

                pl = &lines[hunk->first_line + i];
                if (pl->kind == PATCH_LINE_DELETE)
                    write_span_line(fp, "< ", pl);
            }
            if (cmd == 'c')
                fputs("---\n", fp);
            for (i = 0; i < hunk->line_count; i++) {
                struct patch_line *pl;

                pl = &lines[hunk->first_line + i];
                if (pl->kind == PATCH_LINE_INSERT)
                    write_span_line(fp, "> ", pl);
            }
        }
    }
    if (fclose(fp) != 0) {
        fprintf(stderr, "%s: %s: cannot write\n",
            prog, path);
        free(path);
        return -1;
    }
    if (!opt_quiet)
        fprintf(stderr, "%s: saving rejects to %s\n",
            prog, path);
    free(path);
    return 0;
}

static char *
unsupported_word(int reason)
{
    if (reason == PATCH_UNSUPPORTED_RENAME)
        return "rename";
    if (reason == PATCH_UNSUPPORTED_COPY)
        return "copy";
    if (reason == PATCH_UNSUPPORTED_BINARY)
        return "binary patch";
    if (reason == PATCH_UNSUPPORTED_SYMLINK)
        return "symlink";
    if (reason == PATCH_UNSUPPORTED_QUOTED_PATH)
        return "quoted path";
    return "unsupported patch";
}

/* 対象ファイル名を決める。明示引数があれば
 * それを使い、無ければ旧名・新名の存在で選ぶ
 * (POSIX の手順を薄くした形、自前判断)。
 * 決まらなければ NULL。 */
static char *
choose_target(struct patch_file *file, int creating,
    int deleting, char *explicit_target)
{
    char *old_name;
    char *new_name;
    char *candidate;
    struct stat st;

    if (explicit_target != NULL)
        return xstrdup(explicit_target);
    old_name = file->old_name.len > 0 ?
        span_to_string(&file->old_name) : NULL;
    new_name = file->new_name.len > 0 ?
        span_to_string(&file->new_name) : NULL;
    candidate = NULL;
    if (creating && new_name != NULL) {
        candidate = strip_path(new_name, opt_strip);
    } else if (deleting && old_name != NULL) {
        candidate = strip_path(old_name, opt_strip);
    } else if (old_name != NULL) {
        candidate = strip_path(old_name, opt_strip);
        if (candidate != NULL &&
            stat(candidate, &st) != 0 &&
            new_name != NULL) {
            char *alt;

            alt = strip_path(new_name, opt_strip);
            if (alt != NULL && stat(alt, &st) == 0) {
                free(candidate);
                candidate = alt;
            } else {
                free(alt);
            }
        }
    } else if (new_name != NULL) {
        candidate = strip_path(new_name, opt_strip);
    }
    free(old_name);
    free(new_name);
    if (candidate != NULL && !path_is_safe(candidate)) {
        fprintf(stderr,
            "%s: %s: unsafe path in patch, skipped\n",
            prog, candidate);
        free(candidate);
        return NULL;
    }
    return candidate;
}

/* ファイル単位パッチ1つを処理する。戻り値は
 * 終了ステータスの部品 (0 成功、1 reject、
 * 2 エラー)。 */
static int
process_file(struct patch_file *file,
    struct patch_hunk *hunks, struct patch_line *lines,
    size_t patch_lines_len, char *explicit_target)
{
    int creating;
    int deleting;
    char *target;
    struct stat st;
    int exists;
    unsigned char *data;
    size_t size;
    struct patch_line *target_lines;
    size_t ntarget;
    struct patch_line *out_lines;
    struct patch_apply_job ajob;
    int mode;
    int result;
    size_t hi;

    if (file->flags & PATCH_FILE_UNSUPPORTED) {
        fprintf(stderr, "%s: %s: not supported\n",
            prog, unsupported_word(file->unsupported));
        return 2;
    }
    if (opt_format != 0 && file->format != opt_format) {
        fprintf(stderr,
            "%s: patch format does not match option\n",
            prog);
        return 2;
    }
    creating = (file->flags & PATCH_FILE_CREATE) != 0;
    deleting = (file->flags & PATCH_FILE_DELETE) != 0;
    if (opt_reverse) {
        int swap;

        swap = creating;
        creating = deleting;
        deleting = swap;
    }
    target = choose_target(file, creating, deleting,
        explicit_target);
    if (target == NULL) {
        fprintf(stderr,
            "%s: cannot determine file to patch\n",
            prog);
        return 2;
    }
    exists = stat(target, &st) == 0;
    mode = exists ? (int)st.st_mode : 0644;
    if (file->new_mode != 0 && !opt_reverse)
        mode = (int)file->new_mode;
    if (file->old_mode != 0 && opt_reverse)
        mode = (int)file->old_mode;

    /* モード変更だけのパッチ。 */
    if ((file->flags & PATCH_FILE_MODE_CHANGE) &&
        file->hunk_count == 0) {
        if (!exists) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                target, strerror(ENOENT));
            free(target);
            return 2;
        }
        if (!opt_quiet)
            printf("patching file %s\n", target);
        if (!opt_dry_run &&
            chmod(target, (mode_t)(mode & 0777)) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                target, strerror(errno));
            free(target);
            return 2;
        }
        free(target);
        return 0;
    }

    if (creating && exists) {
        fprintf(stderr,
            "%s: %s: file exists, cannot create\n",
            prog, target);
        free(target);
        return 2;
    }
    if (!creating && !exists) {
        fprintf(stderr, "%s: %s: %s\n", prog, target,
            strerror(ENOENT));
        free(target);
        return opt_force ? 1 : 2;
    }
    data = NULL;
    size = 0;
    if (exists) {
        data = read_whole(target, &size);
        if (data == NULL) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                target, strerror(errno));
            free(target);
            return 2;
        }
        if (has_nul(data, size)) {
            fprintf(stderr,
                "%s: %s: binary file, not patched\n",
                prog, target);
            free(data);
            free(target);
            return 2;
        }
    } else {
        data = xmalloc(1);
    }
    target_lines = split_lines(data, size, &ntarget);
    out_lines = xmalloc((ntarget + patch_lines_len + 1) *
        sizeof(struct patch_line));
    ajob.out = out_lines;
    ajob.out_cap = ntarget + patch_lines_len + 1;
    ajob.reverse = opt_reverse;
    ajob.max_fuzz = 2;
    patch_apply(target_lines, ntarget, file, hunks,
        lines, &ajob);
    if (!opt_quiet) {
        printf("patching file %s\n", target);
        for (hi = 0; hi < file->hunk_count; hi++) {
            struct patch_hunk *hunk;

            hunk = &hunks[file->first_hunk + hi];
            if (hunk->status == PATCH_HUNK_APPLIED &&
                (hunk->offset != 0 || hunk->fuzz != 0))
                printf("Hunk #%u succeeded at %u "
                    "(offset %d, fuzz %d)\n",
                    (unsigned int)(hi + 1),
                    (unsigned int)(hunk->old_pos + 1),
                    (int)hunk->offset, hunk->fuzz);
            if (hunk->status == PATCH_HUNK_REJECTED)
                printf("Hunk #%u FAILED\n",
                    (unsigned int)(hi + 1));
        }
    }
    result = ajob.rejected > 0 ? 1 : 0;

    /* 全部合わなければ、逆向きに当たるか見て
     * 適用済みを検出する (POSIX の -N / -R の
     * 前提)。作成・削除では検出しない。 */
    if (ajob.rejected > 0 && ajob.applied == 0 &&
        !creating && !deleting && file->hunk_count > 0) {
        struct patch_apply_job rjob;
        int *saved_status;
        int32_t *saved_offset;
        int *saved_fuzz;

        saved_status = xmalloc(file->hunk_count *
            sizeof(int));
        saved_offset = xmalloc(file->hunk_count *
            sizeof(int32_t));
        saved_fuzz = xmalloc(file->hunk_count *
            sizeof(int));
        for (hi = 0; hi < file->hunk_count; hi++) {
            saved_status[hi] =
                hunks[file->first_hunk + hi].status;
            saved_offset[hi] =
                hunks[file->first_hunk + hi].offset;
            saved_fuzz[hi] =
                hunks[file->first_hunk + hi].fuzz;
        }
        rjob.out = out_lines;
        rjob.out_cap = ajob.out_cap;
        rjob.reverse = !opt_reverse;
        rjob.max_fuzz = 2;
        patch_apply(target_lines, ntarget, file, hunks,
            lines, &rjob);
        if (rjob.rejected == 0) {
            if (!opt_quiet)
                fprintf(stderr,
                    "%s: %s: patch already applied\n",
                    prog, target);
            if (opt_ignore_applied) {
                free(saved_status);
                free(saved_offset);
                free(saved_fuzz);
                free(out_lines);
                free(target_lines);
                free(data);
                free(target);
                return 0;
            }
        }
        for (hi = 0; hi < file->hunk_count; hi++) {
            hunks[file->first_hunk + hi].status =
                saved_status[hi];
            hunks[file->first_hunk + hi].offset =
                saved_offset[hi];
            hunks[file->first_hunk + hi].fuzz =
                saved_fuzz[hi];
        }
        free(saved_status);
        free(saved_offset);
        free(saved_fuzz);
    }

    if (opt_dry_run) {
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return result;
    }
    if (opt_outfile != NULL) {
        FILE *fp;

        fp = fopen(opt_outfile, "wb");
        if (fp == NULL ||
            write_lines(fp, out_lines, ajob.out_len) != 0 ||
            fclose(fp) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                opt_outfile, strerror(errno));
            free(out_lines);
            free(target_lines);
            free(data);
            free(target);
            return 2;
        }
        if (ajob.rejected > 0)
            write_reject(target, file, hunks, lines);
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return result;
    }
    if (deleting && ajob.rejected == 0) {
        if (ajob.out_len != 0) {
            fprintf(stderr,
                "%s: %s: deletion patch leaves content\n",
                prog, target);
            write_reject(target, file, hunks, lines);
            free(out_lines);
            free(target_lines);
            free(data);
            free(target);
            return 1;
        }
        if (opt_backup &&
            make_backup(target, data, size) != 0) {
            free(out_lines);
            free(target_lines);
            free(data);
            free(target);
            return 2;
        }
        if (unlink(target) != 0) {
            fprintf(stderr, "%s: %s: %s\n", prog,
                target, strerror(errno));
            free(out_lines);
            free(target_lines);
            free(data);
            free(target);
            return 2;
        }
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return 0;
    }
    if (ajob.applied == 0 && ajob.rejected > 0) {
        /* 1つも当たらなければ元に触れない。 */
        write_reject(target, file, hunks, lines);
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return 1;
    }
    if (creating && make_parents(target) != 0) {
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return 2;
    }
    if (opt_backup && exists &&
        make_backup(target, data, size) != 0) {
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return 2;
    }
    if (write_via_temp(target, out_lines, ajob.out_len,
        mode) != 0) {
        free(out_lines);
        free(target_lines);
        free(data);
        free(target);
        return 2;
    }
    if (ajob.rejected > 0)
        write_reject(target, file, hunks, lines);
    free(out_lines);
    free(target_lines);
    free(data);
    free(target);
    return result;
}

int
main(int argc, char **argv)
{
    char *patch_name;
    char *dir;
    char *explicit_target;
    unsigned char *patch_text;
    size_t patch_size;
    struct patch_parse_job pjob;
    struct patch_file *files;
    struct patch_hunk *hunks;
    struct patch_line *lines;
    int c;
    int i;
    int result;
    int rc;

    prog = argv[0];
    opt_strip = -1;
    patch_name = NULL;
    dir = NULL;
    /* 長いオプションは --dry-run だけ自前で受ける
     * (getopt_long が無い。自前判断)。 */
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dry-run") == 0)
            argv[i] = "-C";
        else if (strcmp(argv[i], "--help") == 0)
            usage();
    }
    while ((c = getopt(argc, argv,
        "bCdfi:Nno:p:r:Rsu")) != -1) {
        switch (c) {
        case 'b':
            opt_backup = 1;
            break;
        case 'C':
            opt_dry_run = 1;
            break;
        case 'd':
            dir = optarg;
            break;
        case 'f':
            opt_force = 1;
            break;
        case 'i':
            patch_name = optarg;
            break;
        case 'N':
            opt_ignore_applied = 1;
            break;
        case 'n':
            opt_format = PATCH_FORMAT_NORMAL;
            break;
        case 'o':
            opt_outfile = optarg;
            break;
        case 'p':
            opt_strip = atoi(optarg);
            if (opt_strip < 0)
                usage();
            break;
        case 'r':
            opt_reject = optarg;
            break;
        case 'R':
            opt_reverse = 1;
            break;
        case 's':
            opt_quiet = 1;
            break;
        case 'u':
            opt_format = PATCH_FORMAT_UNIFIED;
            break;
        default:
            usage();
        }
    }
    if (argc - optind > 1)
        usage();
    explicit_target = argc - optind == 1 ?
        argv[optind] : NULL;
    if (dir != NULL && chdir(dir) != 0) {
        fprintf(stderr, "%s: %s: %s\n", prog, dir,
            strerror(errno));
        return 2;
    }
    patch_text = read_whole(patch_name, &patch_size);
    if (patch_text == NULL) {
        fprintf(stderr, "%s: %s: %s\n", prog,
            patch_name != NULL ? patch_name : "stdin",
            strerror(errno));
        return 2;
    }
    if (has_nul(patch_text, patch_size)) {
        fprintf(stderr, "%s: binary patch input\n",
            prog);
        return 2;
    }
    pjob.files = NULL;
    pjob.files_cap = 0;
    pjob.hunks = NULL;
    pjob.hunks_cap = 0;
    pjob.lines = NULL;
    pjob.lines_cap = 0;
    rc = patch_parse(patch_text, patch_size, &pjob);
    if (rc == PATCH_PARSE_ERROR) {
        fprintf(stderr,
            "%s: malformed patch at line %u\n", prog,
            (unsigned int)pjob.error_line);
        return 2;
    }
    files = xmalloc(pjob.files_len *
        sizeof(struct patch_file));
    hunks = xmalloc(pjob.hunks_len *
        sizeof(struct patch_hunk));
    lines = xmalloc(pjob.lines_len *
        sizeof(struct patch_line));
    pjob.files = files;
    pjob.files_cap = pjob.files_len;
    pjob.hunks = hunks;
    pjob.hunks_cap = pjob.hunks_len;
    pjob.lines = lines;
    pjob.lines_cap = pjob.lines_len;
    rc = patch_parse(patch_text, patch_size, &pjob);
    if (rc != PATCH_OK) {
        fprintf(stderr, "%s: malformed patch\n", prog);
        return 2;
    }
    if (pjob.files_len == 0) {
        fprintf(stderr, "%s: no patch found\n", prog);
        return 2;
    }
    if (opt_outfile != NULL && pjob.files_len > 1) {
        fprintf(stderr,
            "%s: -o with multiple files not supported\n",
            prog);
        return 2;
    }
    result = 0;
    for (i = 0; i < (int)pjob.files_len; i++) {
        rc = process_file(&files[i], hunks, lines,
            pjob.lines_len, explicit_target);
        if (rc > result)
            result = rc;
    }
    return result;
}
