/* patchcore.c -- パッチ解析と適用の核
 *
 * 参照仕様と依存関係は patchcore.h 冒頭のとおり。
 * ここでは仕様の項目ごとに、どの約束を実装して
 * いるかをコメントに書き、仕様で決まらない
 * 選び方は「自前判断」と区別する。
 *
 * 段0の範囲: unified / normal 形式、git 拡張
 * ヘッダの読み飛ばしと作成・削除判定、offset
 * 走査、fuzz、逆適用。context / ed 形式、
 * rename / copy / binary patch の実適用は
 * 段1以降・移植側の範囲で、未対応として返す。
 */
#include "patchcore.h"

/* ---- 小さい道具 (libc に依存しない) ---- */

static int
span_eq(struct patch_span *span, char *word)
{
    size_t i;
    size_t n;

    n = 0;
    while (word[n] != 0)
        n++;
    if (span->len != n)
        return 0;
    for (i = 0; i < n; i++) {
        if (span->ptr[i] != (unsigned char)word[i])
            return 0;
    }
    return 1;
}

static int
span_starts(struct patch_span *span, char *word)
{
    size_t i;
    size_t n;

    n = 0;
    while (word[n] != 0)
        n++;
    if (span->len < n)
        return 0;
    for (i = 0; i < n; i++) {
        if (span->ptr[i] != (unsigned char)word[i])
            return 0;
    }
    return 1;
}

static void
span_slice(struct patch_span *out,
    struct patch_span *span, size_t from, size_t to)
{
    out->ptr = span->ptr + from;
    out->len = to - from;
}

/* 末尾の空白と CR を落とす。名前の後ろの時刻は
 * タブで切る (unified ヘッダの公開記述)。 */
static void
span_name(struct patch_span *out,
    struct patch_span *span)
{
    size_t end;
    size_t i;

    end = span->len;
    for (i = 0; i < span->len; i++) {
        if (span->ptr[i] == '\t') {
            end = i;
            break;
        }
    }
    while (end > 0 && (span->ptr[end - 1] == ' ' ||
        span->ptr[end - 1] == '\r'))
        end--;
    span_slice(out, span, 0, end);
}

static int
is_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

/* 10進数を読む。読めなければ -1。 */
static int
parse_uint(struct patch_span *span, size_t *pos,
    uint32_t *out)
{
    uint32_t value;
    size_t i;

    i = *pos;
    if (i >= span->len || !is_digit(span->ptr[i]))
        return -1;
    value = 0;
    while (i < span->len && is_digit(span->ptr[i])) {
        value = value * 10 +
            (uint32_t)(span->ptr[i] - '0');
        i++;
    }
    *pos = i;
    *out = value;
    return 0;
}

/* 8進数 (git ヘッダのモード) を読む。 */
static int
parse_octal(struct patch_span *span, size_t *pos,
    uint32_t *out)
{
    uint32_t value;
    size_t i;

    i = *pos;
    if (i >= span->len || span->ptr[i] < '0' ||
        span->ptr[i] > '7')
        return -1;
    value = 0;
    while (i < span->len && span->ptr[i] >= '0' &&
        span->ptr[i] <= '7') {
        value = value * 8 +
            (uint32_t)(span->ptr[i] - '0');
        i++;
    }
    *pos = i;
    *out = value;
    return 0;
}

/* ---- 解析 ---- */

struct parser {
    unsigned char *text;
    size_t len;
    size_t pos;
    size_t line_no;
    struct patch_parse_job *job;
    int error;
};

/* 次の1行を返す。改行は含めず、has_newline に
 * 有無を入れる。末尾なら 0。 */
static int
next_line(struct parser *p, struct patch_span *line,
    int *has_newline)
{
    size_t start;
    size_t i;

    if (p->pos >= p->len)
        return 0;
    start = p->pos;
    i = start;
    while (i < p->len && p->text[i] != '\n')
        i++;
    line->ptr = p->text + start;
    line->len = i - start;
    if (i < p->len) {
        *has_newline = 1;
        p->pos = i + 1;
    } else {
        *has_newline = 0;
        p->pos = i;
    }
    p->line_no++;
    return 1;
}

static int
peek_line(struct parser *p, struct patch_span *line,
    int *has_newline)
{
    struct parser save;
    int got;

    save.text = p->text;
    save.len = p->len;
    save.pos = p->pos;
    save.line_no = p->line_no;
    save.job = p->job;
    save.error = p->error;
    got = next_line(p, line, has_newline);
    p->text = save.text;
    p->len = save.len;
    p->pos = save.pos;
    p->line_no = save.line_no;
    p->job = save.job;
    p->error = save.error;
    return got;
}

/* 構造体のまるごと代入は IwaC のサブセットに
 * 無いため、フィールド単位で写す。 */
static void
copy_file(struct patch_file *dst,
    struct patch_file *src)
{
    dst->format = src->format;
    dst->flags = src->flags;
    dst->unsupported = src->unsupported;
    dst->old_name.ptr = src->old_name.ptr;
    dst->old_name.len = src->old_name.len;
    dst->new_name.ptr = src->new_name.ptr;
    dst->new_name.len = src->new_name.len;
    dst->old_mode = src->old_mode;
    dst->new_mode = src->new_mode;
    dst->first_hunk = src->first_hunk;
    dst->hunk_count = src->hunk_count;
}

static void
copy_hunk(struct patch_hunk *dst,
    struct patch_hunk *src)
{
    dst->old_start = src->old_start;
    dst->old_count = src->old_count;
    dst->new_start = src->new_start;
    dst->new_count = src->new_count;
    dst->old_pos = src->old_pos;
    dst->new_pos = src->new_pos;
    dst->first_line = src->first_line;
    dst->line_count = src->line_count;
    dst->status = src->status;
    dst->offset = src->offset;
    dst->fuzz = src->fuzz;
}

static void
copy_line(struct patch_line *dst,
    struct patch_line *src)
{
    dst->text.ptr = src->text.ptr;
    dst->text.len = src->text.len;
    dst->has_newline = src->has_newline;
    dst->kind = src->kind;
}

static size_t
add_file(struct parser *p, struct patch_file *pf)
{
    struct patch_parse_job *job;
    size_t index;

    job = p->job;
    index = job->files_len;
    if (index < job->files_cap)
        copy_file(job->files + index, pf);
    job->files_len = index + 1;
    return index;
}

static size_t
add_hunk(struct parser *p, struct patch_hunk *hunk)
{
    struct patch_parse_job *job;
    size_t index;

    job = p->job;
    index = job->hunks_len;
    if (index < job->hunks_cap)
        copy_hunk(job->hunks + index, hunk);
    job->hunks_len = index + 1;
    return index;
}

static void
add_line(struct parser *p, struct patch_span *text,
    int has_newline, int kind)
{
    struct patch_parse_job *job;
    size_t index;

    job = p->job;
    index = job->lines_len;
    if (index < job->lines_cap) {
        struct patch_line *dst;

        dst = job->lines + index;
        dst->text.ptr = text->ptr;
        dst->text.len = text->len;
        dst->has_newline = has_newline;
        dst->kind = kind;
    }
    job->lines_len = index + 1;
}

/* 直前に足した行の改行有無を消す
 * (\ No newline at end of file の印)。 */
static void
mark_no_newline(struct parser *p)
{
    struct patch_parse_job *job;
    size_t index;

    job = p->job;
    if (job->lines_len == 0)
        return;
    index = job->lines_len - 1;
    if (index < job->lines_cap) {
        struct patch_line *dst;

        dst = job->lines + index;
        dst->has_newline = 0;
    }
}

static void
init_file(struct patch_file *file, int format)
{
    file->format = format;
    file->flags = 0;
    file->unsupported = PATCH_UNSUPPORTED_NONE;
    file->old_name.ptr = NULL;
    file->old_name.len = 0;
    file->new_name.ptr = NULL;
    file->new_name.len = 0;
    file->old_mode = 0;
    file->new_mode = 0;
    file->first_hunk = 0;
    file->hunk_count = 0;
}

static void
init_hunk(struct patch_hunk *hunk)
{
    hunk->old_start = 0;
    hunk->old_count = 0;
    hunk->new_start = 0;
    hunk->new_count = 0;
    hunk->old_pos = 0;
    hunk->new_pos = 0;
    hunk->first_line = 0;
    hunk->line_count = 0;
    hunk->status = PATCH_HUNK_PENDING;
    hunk->offset = 0;
    hunk->fuzz = 0;
}

/* @@ -a[,b] +c[,d] @@ を読む。unified 形式の
 * 公開記述どおり、件数を省くと1、件数0のとき
 * 開始行は「直前の行」を指す。 */
static int
parse_unified_head(struct patch_span *line,
    struct patch_hunk *hunk)
{
    size_t pos;

    if (!span_starts(line, "@@ -"))
        return -1;
    pos = 4;
    if (parse_uint(line, &pos, &hunk->old_start) != 0)
        return -1;
    hunk->old_count = 1;
    if (pos < line->len && line->ptr[pos] == ',') {
        pos++;
        if (parse_uint(line, &pos,
            &hunk->old_count) != 0)
            return -1;
    }
    if (pos + 2 > line->len || line->ptr[pos] != ' ' ||
        line->ptr[pos + 1] != '+')
        return -1;
    pos += 2;
    if (parse_uint(line, &pos, &hunk->new_start) != 0)
        return -1;
    hunk->new_count = 1;
    if (pos < line->len && line->ptr[pos] == ',') {
        pos++;
        if (parse_uint(line, &pos,
            &hunk->new_count) != 0)
            return -1;
    }
    if (pos + 3 > line->len || line->ptr[pos] != ' ' ||
        line->ptr[pos + 1] != '@' ||
        line->ptr[pos + 2] != '@')
        return -1;
    hunk->old_pos = hunk->old_count > 0 ?
        hunk->old_start - 1 : hunk->old_start;
    hunk->new_pos = hunk->new_count > 0 ?
        hunk->new_start - 1 : hunk->new_start;
    if ((hunk->old_count > 0 && hunk->old_start == 0) ||
        (hunk->new_count > 0 && hunk->new_start == 0))
        return -1;
    return 0;
}

/* unified hunk の本文を読む。件数が満たされる
 * まで、文脈・削除・挿入行と改行なしの印を
 * 受ける。空行は文脈の空行として受ける
 * (自前判断。行頭の空白が落ちたパッチの救済)。 */
static int
parse_unified_body(struct parser *p,
    struct patch_hunk *hunk)
{
    struct patch_span line;
    struct patch_span text;
    int has_newline;
    uint32_t old_seen;
    uint32_t new_seen;

    old_seen = 0;
    new_seen = 0;
    hunk->first_line = p->job->lines_len;
    while (old_seen < hunk->old_count ||
        new_seen < hunk->new_count) {
        if (!next_line(p, &line, &has_newline))
            return -1;
        if (line.len == 0) {
            text.ptr = line.ptr;
            text.len = line.len;
            add_line(p, &text, has_newline,
                PATCH_LINE_CONTEXT);
            old_seen++;
            new_seen++;
            continue;
        }
        span_slice(&text, &line, 1, line.len);
        if (line.ptr[0] == ' ') {
            add_line(p, &text, has_newline,
                PATCH_LINE_CONTEXT);
            old_seen++;
            new_seen++;
        } else if (line.ptr[0] == '-') {
            add_line(p, &text, has_newline,
                PATCH_LINE_DELETE);
            old_seen++;
        } else if (line.ptr[0] == '+') {
            add_line(p, &text, has_newline,
                PATCH_LINE_INSERT);
            new_seen++;
        } else if (line.ptr[0] == '\\') {
            mark_no_newline(p);
        } else {
            return -1;
        }
        if (old_seen > hunk->old_count ||
            new_seen > hunk->new_count)
            return -1;
    }
    /* 本文の直後の改行なしの印も受ける。 */
    if (peek_line(p, &line, &has_newline) &&
        line.len > 0 && line.ptr[0] == '\\') {
        next_line(p, &line, &has_newline);
        mark_no_newline(p);
    }
    hunk->line_count =
        p->job->lines_len - hunk->first_line;
    return 0;
}

/* normal 形式の範囲 a[,b] を読む。 */
static int
parse_range(struct patch_span *line, size_t *pos,
    uint32_t *start, uint32_t *count)
{
    uint32_t end;

    if (parse_uint(line, pos, start) != 0)
        return -1;
    *count = 1;
    if (*pos < line->len && line->ptr[*pos] == ',') {
        *pos = *pos + 1;
        if (parse_uint(line, pos, &end) != 0)
            return -1;
        if (end < *start)
            return -1;
        *count = end - *start + 1;
    }
    return 0;
}

/* normal 形式の命令行かどうか。読めたら hunk に
 * 範囲を入れ、命令文字を返す。読めなければ0。
 * 追加 (a) の左辺は「その行の後へ入れる」約束
 * なので old_pos はそのまま、削除 (d) の右辺は
 * 「削除後の直前の行」なので new_pos はそのまま
 * (normal 形式の公開記述)。 */
static int
parse_normal_head(struct patch_span *line,
    struct patch_hunk *hunk)
{
    size_t pos;
    uint32_t start;
    uint32_t count;
    int cmd;

    pos = 0;
    if (parse_range(line, &pos, &start, &count) != 0)
        return 0;
    if (pos >= line->len)
        return 0;
    cmd = line->ptr[pos];
    if (cmd != 'a' && cmd != 'c' && cmd != 'd')
        return 0;
    pos++;
    if (cmd == 'a') {
        hunk->old_start = start;
        hunk->old_count = 0;
        hunk->old_pos = start;
        if (parse_range(line, &pos, &hunk->new_start,
            &hunk->new_count) != 0)
            return 0;
        hunk->new_pos = hunk->new_start - 1;
    } else if (cmd == 'd') {
        hunk->old_start = start;
        hunk->old_count = count;
        hunk->old_pos = start - 1;
        if (parse_uint(line, &pos,
            &hunk->new_start) != 0)
            return 0;
        hunk->new_count = 0;
        hunk->new_pos = hunk->new_start;
    } else {
        hunk->old_start = start;
        hunk->old_count = count;
        hunk->old_pos = start - 1;
        if (parse_range(line, &pos, &hunk->new_start,
            &hunk->new_count) != 0)
            return 0;
        hunk->new_pos = hunk->new_start - 1;
    }
    if (pos != line->len)
        return 0;
    if ((hunk->old_count > 0 && hunk->old_start == 0) ||
        (hunk->new_count > 0 && hunk->new_start == 0))
        return 0;
    return cmd;
}

/* normal hunk の本文。削除側は "< "、挿入側は
 * "> " で始まり、変更 (c) は "---" で分かれる。 */
static int
parse_normal_body(struct parser *p,
    struct patch_hunk *hunk, int cmd)
{
    struct patch_span line;
    struct patch_span text;
    int has_newline;
    uint32_t i;

    hunk->first_line = p->job->lines_len;
    if (cmd == 'c' || cmd == 'd') {
        for (i = 0; i < hunk->old_count; i++) {
            if (!next_line(p, &line, &has_newline))
                return -1;
            if (line.len > 0 && line.ptr[0] == '\\') {
                mark_no_newline(p);
                i--;
                continue;
            }
            if (!span_starts(&line, "< "))
                return -1;
            span_slice(&text, &line, 2, line.len);
            add_line(p, &text, has_newline,
                PATCH_LINE_DELETE);
        }
    }
    if (cmd == 'c') {
        if (peek_line(p, &line, &has_newline) &&
            line.len > 0 && line.ptr[0] == '\\') {
            next_line(p, &line, &has_newline);
            mark_no_newline(p);
        }
        if (!next_line(p, &line, &has_newline))
            return -1;
        if (!span_eq(&line, "---"))
            return -1;
    }
    if (cmd == 'c' || cmd == 'a') {
        for (i = 0; i < hunk->new_count; i++) {
            if (!next_line(p, &line, &has_newline))
                return -1;
            if (line.len > 0 && line.ptr[0] == '\\') {
                mark_no_newline(p);
                i--;
                continue;
            }
            if (!span_starts(&line, "> "))
                return -1;
            span_slice(&text, &line, 2, line.len);
            add_line(p, &text, has_newline,
                PATCH_LINE_INSERT);
        }
    }
    if (peek_line(p, &line, &has_newline) &&
        line.len > 0 && line.ptr[0] == '\\') {
        next_line(p, &line, &has_newline);
        mark_no_newline(p);
    }
    hunk->line_count =
        p->job->lines_len - hunk->first_line;
    return 0;
}

static void
note_unsupported(struct patch_file *file, int reason)
{
    file->flags |= PATCH_FILE_UNSUPPORTED;
    if (file->unsupported == PATCH_UNSUPPORTED_NONE)
        file->unsupported = reason;
}

static void
finish_names(struct patch_file *file)
{
    if (span_eq(&file->old_name, "/dev/null"))
        file->flags |= PATCH_FILE_CREATE;
    if (span_eq(&file->new_name, "/dev/null"))
        file->flags |= PATCH_FILE_DELETE;
    if (file->old_mode == 0120000 ||
        file->new_mode == 0120000)
        note_unsupported(file,
            PATCH_UNSUPPORTED_SYMLINK);
    if (file->hunk_count == 0 &&
        file->old_mode != 0 && file->new_mode != 0 &&
        file->old_mode != file->new_mode &&
        !(file->flags & PATCH_FILE_UNSUPPORTED))
        file->flags |= PATCH_FILE_MODE_CHANGE;
}

/* git 拡張ヘッダ1行を処理する。処理したら1、
 * ヘッダでなければ0。読み飛ばしてよいものと
 * 意味を持つものの切り分けは棚卸しメモのとおり
 * (git diff 拡張ヘッダの公開文書)。 */
static int
parse_git_header(struct patch_file *file,
    struct patch_span *line)
{
    struct patch_span rest;
    size_t pos;
    uint32_t mode;

    if (span_starts(line, "index ") ||
        span_starts(line, "similarity index ") ||
        span_starts(line, "dissimilarity index ") ||
        span_eq(line, "===\n") ||
        span_starts(line, "==="))
        return 1;
    if (span_starts(line, "old mode ")) {
        span_slice(&rest, line, 9, line->len);
        pos = 0;
        if (parse_octal(&rest, &pos, &mode) == 0)
            file->old_mode = mode;
        return 1;
    }
    if (span_starts(line, "new mode ")) {
        span_slice(&rest, line, 9, line->len);
        pos = 0;
        if (parse_octal(&rest, &pos, &mode) == 0)
            file->new_mode = mode;
        return 1;
    }
    if (span_starts(line, "new file mode ")) {
        span_slice(&rest, line, 14, line->len);
        pos = 0;
        if (parse_octal(&rest, &pos, &mode) == 0)
            file->new_mode = mode;
        file->flags |= PATCH_FILE_CREATE;
        return 1;
    }
    if (span_starts(line, "deleted file mode ")) {
        span_slice(&rest, line, 18, line->len);
        pos = 0;
        if (parse_octal(&rest, &pos, &mode) == 0)
            file->old_mode = mode;
        file->flags |= PATCH_FILE_DELETE;
        return 1;
    }
    if (span_starts(line, "rename from ") ||
        span_starts(line, "rename to ")) {
        note_unsupported(file, PATCH_UNSUPPORTED_RENAME);
        return 1;
    }
    if (span_starts(line, "copy from ") ||
        span_starts(line, "copy to ")) {
        note_unsupported(file, PATCH_UNSUPPORTED_COPY);
        return 1;
    }
    if (span_starts(line, "Binary files ") ||
        span_eq(line, "GIT binary patch")) {
        note_unsupported(file, PATCH_UNSUPPORTED_BINARY);
        return 1;
    }
    return 0;
}

/* unified 形式のファイル単位パッチを読む。
 * 開始行 (diff --git / Index: / ---) は呼び手が
 * 消費済みで、名前の初期値は file に入っている
 * 場合がある。 */
static int
parse_unified_file(struct parser *p,
    struct patch_file *file, int saw_names)
{
    struct patch_span line;
    struct patch_span rest;
    struct patch_hunk hunk;
    int has_newline;

    file->first_hunk = p->job->hunks_len;
    for (;;) {
        if (!peek_line(p, &line, &has_newline))
            break;
        if (parse_git_header(file, &line)) {
            next_line(p, &line, &has_newline);
            continue;
        }
        if (span_starts(&line, "--- ") && !saw_names) {
            next_line(p, &line, &has_newline);
            span_slice(&rest, &line, 4, line.len);
            span_name(&file->old_name, &rest);
            if (!next_line(p, &line, &has_newline) ||
                !span_starts(&line, "+++ "))
                return -1;
            span_slice(&rest, &line, 4, line.len);
            span_name(&file->new_name, &rest);
            saw_names = 1;
            if ((file->old_name.len > 0 &&
                file->old_name.ptr[0] == '"') ||
                (file->new_name.len > 0 &&
                file->new_name.ptr[0] == '"'))
                note_unsupported(file,
                    PATCH_UNSUPPORTED_QUOTED_PATH);
            continue;
        }
        if (span_starts(&line, "@@ ")) {
            next_line(p, &line, &has_newline);
            init_hunk(&hunk);
            if (parse_unified_head(&line, &hunk) != 0)
                return -1;
            if (parse_unified_body(p, &hunk) != 0)
                return -1;
            add_hunk(p, &hunk);
            file->hunk_count++;
            continue;
        }
        break;
    }
    finish_names(file);
    add_file(p, file);
    return 0;
}

/* normal 形式のファイル単位パッチ。名前を持た
 * ないので、対象は呼び手が決める。連続する
 * 命令行を同じファイル分としてまとめる。 */
static int
parse_normal_file(struct parser *p,
    struct patch_span *first)
{
    struct patch_file file;
    struct patch_hunk hunk;
    struct patch_span line;
    int has_newline;
    int cmd;

    init_file(&file, PATCH_FORMAT_NORMAL);
    file.first_hunk = p->job->hunks_len;
    line.ptr = first->ptr;
    line.len = first->len;
    for (;;) {
        init_hunk(&hunk);
        cmd = parse_normal_head(&line, &hunk);
        if (cmd == 0)
            return -1;
        if (parse_normal_body(p, &hunk, cmd) != 0)
            return -1;
        add_hunk(p, &hunk);
        file.hunk_count++;
        if (!peek_line(p, &line, &has_newline))
            break;
        init_hunk(&hunk);
        if (parse_normal_head(&line, &hunk) == 0)
            break;
        next_line(p, &line, &has_newline);
    }
    add_file(p, &file);
    return 0;
}

int
patch_parse(unsigned char *text, size_t len,
    struct patch_parse_job *job)
{
    struct parser p;
    struct patch_file file;
    struct patch_hunk hunk;
    struct patch_span line;
    struct patch_span rest;
    struct parser save;
    int has_newline;
    size_t i;

    if (job == NULL || (text == NULL && len > 0))
        return PATCH_INVALID_ARGUMENT;
    job->files_len = 0;
    job->hunks_len = 0;
    job->lines_len = 0;
    job->error_line = 0;
    p.text = text;
    p.len = len;
    p.pos = 0;
    p.line_no = 0;
    p.job = job;
    p.error = 0;
    while (peek_line(&p, &line, &has_newline)) {
        if (span_starts(&line, "diff --git ")) {
            next_line(&p, &line, &has_newline);
            init_file(&file, PATCH_FORMAT_UNIFIED);
            span_slice(&rest, &line, 11, line.len);
            if (rest.len > 0 && rest.ptr[0] == '"') {
                note_unsupported(&file,
                    PATCH_UNSUPPORTED_QUOTED_PATH);
            } else {
                for (i = 0; i < rest.len; i++) {
                    if (rest.ptr[i] == ' ')
                        break;
                }
                span_slice(&file.old_name, &rest, 0, i);
                if (i < rest.len) {
                    struct patch_span tail;

                    span_slice(&tail, &rest, i + 1,
                        rest.len);
                    span_name(&file.new_name, &tail);
                }
            }
            if (parse_unified_file(&p, &file, 0) != 0)
                goto parse_error;
            continue;
        }
        if (span_starts(&line, "Index: ")) {
            next_line(&p, &line, &has_newline);
            init_file(&file, PATCH_FORMAT_UNIFIED);
            span_slice(&rest, &line, 7, line.len);
            span_name(&file.old_name, &rest);
            file.new_name.ptr = file.old_name.ptr;
            file.new_name.len = file.old_name.len;
            if (parse_unified_file(&p, &file, 0) != 0)
                goto parse_error;
            continue;
        }
        if (span_starts(&line, "--- ")) {
            save.text = p.text;
            save.len = p.len;
            save.pos = p.pos;
            save.line_no = p.line_no;
            save.job = p.job;
            save.error = p.error;
            next_line(&p, &line, &has_newline);
            if (peek_line(&p, &line, &has_newline) &&
                span_starts(&line, "+++ ")) {
                p.text = save.text;
                p.len = save.len;
                p.pos = save.pos;
                p.line_no = save.line_no;
                p.job = save.job;
                p.error = save.error;
                next_line(&p, &line, &has_newline);
                init_file(&file, PATCH_FORMAT_UNIFIED);
                span_slice(&rest, &line, 4, line.len);
                span_name(&file.old_name, &rest);
                next_line(&p, &line, &has_newline);
                span_slice(&rest, &line, 4, line.len);
                span_name(&file.new_name, &rest);
                if ((file.old_name.len > 0 &&
                    file.old_name.ptr[0] == '"') ||
                    (file.new_name.len > 0 &&
                    file.new_name.ptr[0] == '"'))
                    note_unsupported(&file,
                        PATCH_UNSUPPORTED_QUOTED_PATH);
                if (parse_unified_file(&p, &file, 1) != 0)
                    goto parse_error;
                continue;
            }
            p.text = save.text;
            p.len = save.len;
            p.pos = save.pos;
            p.line_no = save.line_no;
            p.job = save.job;
            p.error = save.error;
        }
        init_hunk(&hunk);
        if (parse_normal_head(&line, &hunk) != 0) {
            next_line(&p, &line, &has_newline);
            if (parse_normal_file(&p, &line) != 0)
                goto parse_error;
            continue;
        }
        /* パッチとして読めない行は読み飛ばす。 */
        next_line(&p, &line, &has_newline);
    }
    if (job->files_len > job->files_cap ||
        job->hunks_len > job->hunks_cap ||
        job->lines_len > job->lines_cap)
        return PATCH_BUFFER_TOO_SMALL;
    return PATCH_OK;
parse_error:
    job->error_line = p.line_no;
    return PATCH_PARSE_ERROR;
}

/* ---- 適用 ---- */

static int
line_eq(struct patch_line *a, struct patch_line *b)
{
    size_t i;

    if (a->text.len != b->text.len ||
        a->has_newline != b->has_newline)
        return 0;
    for (i = 0; i < a->text.len; i++) {
        if (a->text.ptr[i] != b->text.ptr[i])
            return 0;
    }
    return 1;
}

/* hunk の旧側・新側の行列を取り出すための
 * 種別判定。逆適用では削除と挿入が入れ替わる。 */
static int
is_old_kind(int kind, int reverse)
{
    if (kind == PATCH_LINE_CONTEXT)
        return 1;
    if (reverse)
        return kind == PATCH_LINE_INSERT;
    return kind == PATCH_LINE_DELETE;
}

static int
is_new_kind(int kind, int reverse)
{
    if (kind == PATCH_LINE_CONTEXT)
        return 1;
    if (reverse)
        return kind == PATCH_LINE_DELETE;
    return kind == PATCH_LINE_INSERT;
}

/* hunk の旧側のうち、両端の文脈を lead / trail
 * 行落とした部分が、対象の at から合うか。 */
static int
match_at(struct patch_line *target, size_t target_len,
    struct patch_hunk *hunk, struct patch_line *lines,
    int reverse, size_t at, size_t lead, size_t trail)
{
    size_t old_index;
    size_t seen;
    size_t total;
    size_t i;

    total = reverse ? hunk->new_count : hunk->old_count;
    if (lead + trail > total)
        return 0;
    if (at + (total - lead - trail) > target_len)
        return 0;
    old_index = 0;
    seen = 0;
    for (i = 0; i < hunk->line_count; i++) {
        struct patch_line *pl;

        pl = &lines[hunk->first_line + i];
        if (!is_old_kind(pl->kind, reverse))
            continue;
        if (seen >= lead && seen < total - trail) {
            if (!line_eq(&target[at + old_index], pl))
                return 0;
            old_index++;
        }
        seen++;
    }
    return 1;
}

/* 両端の文脈行数を数える。 */
static void
context_ends(struct patch_hunk *hunk,
    struct patch_line *lines, int reverse,
    size_t *lead_all, size_t *trail_all)
{
    size_t i;
    size_t lead;
    size_t trail;
    int seen_non_context;

    lead = 0;
    trail = 0;
    seen_non_context = 0;
    for (i = 0; i < hunk->line_count; i++) {
        struct patch_line *pl;

        pl = &lines[hunk->first_line + i];
        if (!is_old_kind(pl->kind, reverse))
            continue;
        if (pl->kind == PATCH_LINE_CONTEXT) {
            if (!seen_non_context)
                lead++;
            trail++;
        } else {
            seen_non_context = 1;
            trail = 0;
        }
    }
    *lead_all = lead;
    *trail_all = trail;
}

static void
emit_line(struct patch_apply_job *job,
    struct patch_line *line)
{
    if (job->out_len < job->out_cap)
        copy_line(job->out + job->out_len, line);
    job->out_len++;
}

int
patch_apply(struct patch_line *target,
    size_t target_len, struct patch_file *file,
    struct patch_hunk *hunks,
    struct patch_line *lines,
    struct patch_apply_job *job)
{
    size_t cursor;
    long shift;
    size_t hi;

    if (file == NULL || job == NULL ||
        (target == NULL && target_len > 0) ||
        (file->hunk_count > 0 &&
        (hunks == NULL || lines == NULL)))
        return PATCH_INVALID_ARGUMENT;
    if (job->max_fuzz < 0)
        return PATCH_INVALID_ARGUMENT;
    job->out_len = 0;
    job->applied = 0;
    job->rejected = 0;
    cursor = 0;
    shift = 0;
    for (hi = 0; hi < file->hunk_count; hi++) {
        struct patch_hunk *hunk;
        size_t old_count;
        size_t new_count;
        long expected;
        size_t lead_all;
        size_t trail_all;
        int found;
        size_t found_at;
        size_t found_lead;
        size_t found_trail;
        int fuzz;

        hunk = &hunks[file->first_hunk + hi];
        old_count = job->reverse ?
            hunk->new_count : hunk->old_count;
        new_count = job->reverse ?
            hunk->old_count : hunk->new_count;
        expected = (long)(job->reverse ?
            hunk->new_pos : hunk->old_pos) + shift;
        context_ends(hunk, lines, job->reverse,
            &lead_all, &trail_all);
        found = 0;
        found_at = 0;
        found_lead = 0;
        found_trail = 0;
        for (fuzz = 0; fuzz <= job->max_fuzz && !found;
            fuzz++) {
            size_t lead;
            size_t trail;
            long dist;

            lead = lead_all < (size_t)fuzz ?
                lead_all : (size_t)fuzz;
            trail = trail_all < (size_t)fuzz ?
                trail_all : (size_t)fuzz;
            if (lead + trail > old_count)
                continue;
            for (dist = 0;
                dist <= (long)target_len + 1 && !found;
                dist++) {
                int side;

                for (side = 0; side < 2; side++) {
                    long full;
                    long at;

                    if (dist == 0 && side == 1)
                        continue;
                    full = side == 0 ?
                        expected - dist :
                        expected + dist;
                    at = full + (long)lead;
                    if (at < (long)cursor ||
                        at > (long)target_len)
                        continue;
                    if (match_at(target, target_len,
                        hunk, lines, job->reverse,
                        (size_t)at, lead, trail)) {
                        found = 1;
                        found_at = (size_t)at;
                        found_lead = lead;
                        found_trail = trail;
                        hunk->offset =
                            (int32_t)(full - expected);
                        hunk->fuzz = fuzz;
                        break;
                    }
                }
            }
        }
        if (!found) {
            hunk->status = PATCH_HUNK_REJECTED;
            hunk->offset = 0;
            hunk->fuzz = job->max_fuzz;
            job->rejected++;
            continue;
        }
        while (cursor < found_at) {
            emit_line(job, &target[cursor]);
            cursor++;
        }
        {
            size_t i;
            size_t new_seen;
            size_t skip_head;
            size_t skip_tail;

            skip_head = found_lead;
            skip_tail = found_trail;
            new_seen = 0;
            for (i = 0; i < hunk->line_count; i++) {
                struct patch_line *pl;

                pl = &lines[hunk->first_line + i];
                if (!is_new_kind(pl->kind, job->reverse))
                    continue;
                if (new_seen >= skip_head &&
                    new_seen < new_count - skip_tail)
                    emit_line(job, pl);
                new_seen++;
            }
        }
        cursor = found_at +
            (old_count - found_lead - found_trail);
        shift += (long)new_count - (long)old_count;
        hunk->status = PATCH_HUNK_APPLIED;
        job->applied++;
    }
    while (cursor < target_len) {
        emit_line(job, &target[cursor]);
        cursor++;
    }
    if (job->out_len > job->out_cap)
        return PATCH_BUFFER_TOO_SMALL;
    return PATCH_OK;
}
