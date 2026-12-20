/* bc.c -- 多倍長電卓の言語 (自作、段1)
 *
 * 主成果物は libc の核 (bignum.h / decnum.h、
 * man bignum / decnum) で、このコマンドは核の
 * 利用者であり副産物。薄く保ち、厚い機能は
 * 自作で追いかけない。dc (段0) と同じ
 * 10進小数層の利用者である。
 *
 * 名前は素の bc を使う。名前の約束 (素の名前=
 * 本物の移植) の例外で、理由は言語互換で
 * 相互運用できる自作であること。fgrep、gzip、
 * diff、patch、tar、dc の前例に倣う。
 *
 * 参照仕様: POSIX bc ユーティリティ仕様
 * (Open Group Base Specifications Issue 8) の
 * Grammar、Lexical Conventions、Operations、
 * および -l 数学ライブラリの関数仕様
 * (s/c/a/l/e/j)。scale 規則は decnum 層に
 * 一度だけ書いてある。クリーンルームで自作し、
 * 既存 bc の実装ソースや内部構造の解説は
 * 参照していない (doc/clean-room.md)。
 * 仕様外の判断は「自前判断」と書く。
 * 割り切りと上限は man bc。
 *
 * 保持形式 (自前判断): AST (抽象構文木)。
 * while や関数定義は文の列を保持して繰り返し
 * 実行する必要がある。最上位の文は1つずつ
 * 解析してすぐ実行し (対話入力で次行を待た
 * ないため)、関数定義だけ AST を保持する。
 * バイトコードにしないのは、規模が小さく、
 * 実行器が AST を直接辿る方が読みやすいため。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <decnum.h>

/* 暴走計算への上限 (自前判断。dc と揃える。
 * 再帰深さだけは C のスタックを踏むため
 * dc のマクロ深さ 1000 より小さい。man bc) */
#define BC_MAX_DIGITS 1000000
#define BC_MAX_SCALE 100000
#define BC_MAX_DEPTH 256
#define BC_MAX_ARRAY 10000
#define BC_MAX_EXPONENT 1000000
#define BC_MAX_NODES 1000000
#define BC_MAX_NAME 63

/* トークン種別 */
#define TOK_EOF 0
#define TOK_NEWLINE 1
#define TOK_NUMBER 2
#define TOK_STRING 3
#define TOK_IDENT 4
#define TOK_KEYWORD 5
#define TOK_SYMBOL 6

/* キーワード (TOK_KEYWORD の op) */
#define KW_DEFINE 1
#define KW_AUTO 2
#define KW_IF 3
#define KW_ELSE 4
#define KW_WHILE 5
#define KW_FOR 6
#define KW_BREAK 7
#define KW_CONTINUE 8
#define KW_RETURN 9
#define KW_QUIT 10
#define KW_LENGTH 11
#define KW_SQRT 12
#define KW_SCALE 13
#define KW_IBASE 14
#define KW_OBASE 15
#define KW_PRINT 16
#define KW_LAST 17

/* 複数文字の記号 (TOK_SYMBOL の op。
 * 1文字の記号はその文字そのもの) */
#define SY_LE 256
#define SY_GE 257
#define SY_EQ 258
#define SY_NE 259
#define SY_AND 260
#define SY_OR 261
#define SY_INC 262
#define SY_DEC 263
#define SY_ADD_ASSIGN 264
#define SY_SUB_ASSIGN 265
#define SY_MUL_ASSIGN 266
#define SY_DIV_ASSIGN 267
#define SY_MOD_ASSIGN 268
#define SY_POW_ASSIGN 269

/* AST の節種別 */
#define ND_NUMBER 1
#define ND_VAR 2
#define ND_ELEM 3
#define ND_ARRAYREF 4
#define ND_CALL 5
#define ND_BUILTIN 6
#define ND_REGISTER 7
#define ND_LAST 8
#define ND_UNARY 9
#define ND_BINARY 10
#define ND_ASSIGN 11
#define ND_PREINC 12
#define ND_POSTINC 13
#define ND_STRING 14
#define ND_EXPR_STMT 15
#define ND_STRING_STMT 16
#define ND_PRINT_STMT 17
#define ND_BLOCK 18
#define ND_IF 19
#define ND_WHILE 20
#define ND_FOR 21
#define ND_BREAK 22
#define ND_CONTINUE 23
#define ND_RETURN 24
#define ND_QUIT 25
#define ND_EMPTY 26

/* 実行の流れ */
#define FLOW_NORMAL 0
#define FLOW_BREAK 1
#define FLOW_CONTINUE 2
#define FLOW_RETURN 3
#define FLOW_QUIT 4
#define FLOW_ERROR 5

struct value {
    struct decnum num;
};

struct node {
    int kind;
    int op;
    int line;
    int depth;
    char *name;
    char *text;
    struct value num;
    struct node *a;
    struct node *b;
    struct node *c;
    struct node *d;
    struct node *next;
};

struct param {
    char *name;
    int is_array;
};

struct func {
    char *name;
    struct param *params;
    int nparams;
    struct param *autos;
    int nautos;
    struct node *body;
    struct func *next;
};

struct binding {
    char *name;
    int is_array;
    struct value val;
    struct value *arr;
    int arr_len;
    int arr_cap;
};

struct frame {
    struct binding *binds;
    int nbinds;
    struct frame *prev;
};

struct source {
    char *text;
    int pos;
    int len;
    int is_stdin;
    char *name;
    int line;
    int pushback;
    int has_pushback;
};

struct token {
    int kind;
    int op;
    int line;
    char *text;
};

static char *prog;
static int status;
static int quit_flag;
static int ibase_reg;
static int obase_reg;
static int scale_reg;
static struct source src;
static struct token tok;
static int tok_valid;
static int parse_failed;
static int parse_loop_depth;
static int parse_in_function;
static int parse_depth;
static int node_count;
static struct binding *globals;
static int nglobals;
static int globals_cap;
static struct func *funcs;
static struct frame *current_frame;
static int call_depth;
static struct value last_value;
static struct value return_value;
static int src_at_eof;
static uint32_t *work;
static int work_cap;

static void *
xmalloc(size_t n)
{
    void *p;
    if (n == 0)
        n = 1;
    p = malloc(n);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", prog);
        exit(1);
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
        exit(1);
    }
    return p;
}

static char *
xstrdup(char *s)
{
    char *p;
    p = xmalloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static void
error_at(int line, char *msg)
{
    fprintf(stderr, "%s: %s:%d: %s\n",
        prog, src.name, line, msg);
    status = 1;
}

static int
fail_at(int line, char *msg)
{
    error_at(line, msg);
    return -1;
}

static void
ensure_work(int n)
{
    if (n > work_cap) {
        work = xrealloc(work,
            sizeof(uint32_t) * (size_t)n);
        work_cap = n;
    }
}

/* ---- 値 (decnum の利用者側の管理) ---- */

static void
value_init(struct value *v)
{
    dec_init(&v->num, NULL, 0, 0);
}

static void
value_clear(struct value *v)
{
    free(v->num.v.limb);
    value_init(v);
}

/* dst は初期化済みで空。src は空になる。 */
static void
value_move(struct value *dst, struct value *src)
{
    if (dst == src)
        return;
    dst->num.v.sign = src->num.v.sign;
    dst->num.v.len = src->num.v.len;
    dst->num.v.cap = src->num.v.cap;
    dst->num.v.limb = src->num.v.limb;
    dst->num.scale = src->num.scale;
    value_init(src);
}

static void
value_alloc(struct value *v, int cap)
{
    if (cap < 16)
        cap = 16;
    dec_init(&v->num,
        xmalloc(sizeof(uint32_t) * (size_t)cap),
        cap, 0);
}

static void
value_grow(struct value *v, int cap)
{
    if (cap <= v->num.v.cap)
        return;
    v->num.v.limb = xrealloc(v->num.v.limb,
        sizeof(uint32_t) * (size_t)cap);
    v->num.v.cap = cap;
}

/* dst は初期化済みで空であること */
static void
value_copy(struct value *dst, struct value *src)
{
    value_alloc(dst, src->num.v.len + 4);
    dec_copy(&dst->num, &src->num, NULL);
}

static void
value_set_long(struct value *v, long n)
{
    value_alloc(v, 16);
    dec_set_long(&v->num, n, NULL);
}

static int
check_result(struct value *v, int line)
{
    if (bn_digits10(&v->num.v) > BC_MAX_DIGITS ||
        v->num.scale > BC_MAX_SCALE) {
        value_clear(v);
        return fail_at(line, "result too large");
    }
    return 0;
}

/* 二項演算。dst は初期化済みで空。
 * scale 規則は decnum 層 (POSIX Operations)。 */
static int
apply_binary(int op, struct value *dst,
    struct value *a, struct value *b, int line)
{
    int tries;
    int r;
    int need;
    value_alloc(dst,
        a->num.v.len + b->num.v.len +
        scale_reg / 9 + 16);
    ensure_work(a->num.v.len + b->num.v.len +
        scale_reg / 9 + 256);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        if (op == '+')
            r = dec_add(&dst->num, &a->num,
                &b->num, work, work_cap, &need);
        else if (op == '-')
            r = dec_sub(&dst->num, &a->num,
                &b->num, work, work_cap, &need);
        else if (op == '*')
            r = dec_mul(&dst->num, &a->num,
                &b->num, scale_reg, work,
                work_cap, &need);
        else if (op == '/')
            r = dec_div(&dst->num, &a->num,
                &b->num, scale_reg, work,
                work_cap, &need);
        else
            r = dec_mod(&dst->num, &a->num,
                &b->num, scale_reg, work,
                work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000) {
            value_clear(dst);
            return fail_at(line, "result too large");
        }
        value_grow(dst, need + 16);
        ensure_work(need + 16);
    }
    if (r == BN_DIV_ZERO) {
        value_clear(dst);
        return fail_at(line, op == '%'
            ? "remainder by zero"
            : "divide by zero");
    }
    if (r != BN_OK) {
        value_clear(dst);
        return fail_at(line, "result too large");
    }
    return check_result(dst, line);
}

static int
value_to_long(struct value *v, long *out)
{
    int need;
    ensure_work(v->num.v.len + 64);
    return dec_to_long(&v->num, out,
        work, work_cap, &need);
}

/* べき乗。指数は整数部へ切り捨てる
 * (自前判断。POSIX は指数が整数であることを
 * 前提にする)。上限は dc と揃える。 */
static int
apply_pow(struct value *dst, struct value *a,
    struct value *b, int line)
{
    long exp;
    long eabs;
    int tries;
    int r;
    int need;
    if (value_to_long(b, &exp) != BN_OK ||
        exp > BC_MAX_EXPONENT ||
        exp < -BC_MAX_EXPONENT)
        return fail_at(line, "exponent too large");
    eabs = exp < 0 ? -exp : exp;
    if (eabs > 0 && a->num.v.len > 1 &&
        eabs > BC_MAX_DIGITS /
            bn_digits10(&a->num.v))
        return fail_at(line, "result too large");
    value_alloc(dst, 64);
    ensure_work(1024);
    r = BN_CAPACITY;
    for (tries = 0; tries < 30; tries++) {
        need = 0;
        r = dec_pow(&dst->num, &a->num, exp,
            scale_reg, work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow(dst, need + 16);
        ensure_work(need + 16);
    }
    if (r == BN_DIV_ZERO) {
        value_clear(dst);
        return fail_at(line, "divide by zero");
    }
    if (r != BN_OK) {
        value_clear(dst);
        return fail_at(line, "result too large");
    }
    return check_result(dst, line);
}

static int
apply_sqrt(struct value *dst, struct value *a,
    int line)
{
    int tries;
    int r;
    int need;
    value_alloc(dst,
        a->num.v.len + scale_reg / 9 + 16);
    ensure_work(a->num.v.len +
        scale_reg / 9 + 256);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        r = dec_sqrt(&dst->num, &a->num,
            scale_reg, work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow(dst, need + 16);
        ensure_work(need + 16);
    }
    if (r == BN_NEGATIVE) {
        value_clear(dst);
        return fail_at(line,
            "square root of negative number");
    }
    if (r != BN_OK) {
        value_clear(dst);
        return fail_at(line, "result too large");
    }
    return check_result(dst, line);
}

/* 数リテラルを読む。ibase は解析時点の値で
 * 変換する (POSIX Lexical Conventions の
 * 入力変換。関数本体の定数は定義時点で
 * 決まる。自前判断として man bc に書く)。
 * dst は初期化済みで空。 */
static int
parse_number(char *text, struct value *dst,
    int line)
{
    int len;
    int tries;
    int r;
    int need;
    int used;
    len = (int)strlen(text);
    value_alloc(dst, len / 4 + 16);
    ensure_work(len + 256);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        used = 0;
        r = dec_parse(&dst->num, text, ibase_reg,
            &used, work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow(dst, need + 16);
        ensure_work(need + 16);
    }
    if (r != BN_OK) {
        value_clear(dst);
        return fail_at(line, "bad number");
    }
    return check_result(dst, line);
}

/* obase で表示する。長い数の折り返しはしない
 * (自前判断。dc と揃える。man bc)。 */
static void
print_value(struct value *v)
{
    char *buf;
    int cap;
    int need;
    int r;
    int tries;
    cap = (bn_digits10(&v->num.v) +
        v->num.scale + 2) * 4 + 16;
    buf = xmalloc((size_t)cap);
    ensure_work(cap + v->num.v.len * 2 + 64);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        r = dec_format(&v->num, buf, cap,
            obase_reg, work, work_cap, &need);
        if (r == BN_OK)
            break;
        if (r != BN_CAPACITY || need <= 0)
            break;
        if (need + 16 > cap) {
            cap = need + 16;
            buf = xrealloc(buf, (size_t)cap);
        }
        ensure_work(need + 16);
    }
    if (r == BN_OK)
        fputs(buf, stdout);
    free(buf);
}

/* ---- 変数・配列・関数の束縛 ----
 * 変数・配列・関数は別々の名前空間
 * (POSIX Grammar)。パラメータと auto は
 * 呼び出しの間だけ見える形で積む
 * (伝統的な bc の動的束縛。自前判断)。 */

static void
binding_init(struct binding *b, char *name,
    int is_array)
{
    b->name = xstrdup(name);
    b->is_array = is_array;
    value_init(&b->val);
    value_set_long(&b->val, 0);
    b->arr = NULL;
    b->arr_len = 0;
    b->arr_cap = 0;
}

static void
binding_clear(struct binding *b)
{
    int i;
    free(b->name);
    value_clear(&b->val);
    for (i = 0; i < b->arr_len; i++)
        value_clear(b->arr + i);
    free(b->arr);
    b->name = NULL;
    b->arr = NULL;
    b->arr_len = 0;
    b->arr_cap = 0;
}

static struct binding *
find_binding(char *name, int is_array)
{
    struct frame *f;
    int i;
    for (f = current_frame; f != NULL;
        f = f->prev) {
        for (i = 0; i < f->nbinds; i++) {
            if (f->binds[i].is_array == is_array &&
                strcmp(f->binds[i].name, name) == 0)
                return f->binds + i;
        }
    }
    for (i = 0; i < nglobals; i++) {
        if (globals[i].is_array == is_array &&
            strcmp(globals[i].name, name) == 0)
            return globals + i;
    }
    return NULL;
}

/* 無ければ大域に作る。戻り値のポインタは
 * 次に大域が増えるまでしか有効でないため、
 * 保持せずすぐ使うこと。 */
static struct binding *
ensure_binding(char *name, int is_array)
{
    struct binding *b;
    b = find_binding(name, is_array);
    if (b != NULL)
        return b;
    if (nglobals >= globals_cap) {
        globals_cap = globals_cap > 0
            ? globals_cap * 2 : 32;
        globals = xrealloc(globals,
            sizeof(struct binding) *
            (size_t)globals_cap);
    }
    b = globals + nglobals;
    nglobals++;
    binding_init(b, name, is_array);
    return b;
}

/* 配列を index まで伸ばす (未設定は0) */
static void
array_ensure(struct binding *b, int index)
{
    int i;
    if (index < b->arr_len)
        return;
    if (index >= b->arr_cap) {
        int cap;
        cap = b->arr_cap > 0 ? b->arr_cap : 16;
        while (cap <= index)
            cap = cap * 2;
        b->arr = xrealloc(b->arr,
            sizeof(struct value) * (size_t)cap);
        b->arr_cap = cap;
    }
    for (i = b->arr_len; i <= index; i++) {
        value_init(b->arr + i);
        value_set_long(b->arr + i, 0);
    }
    b->arr_len = index + 1;
}

static struct func *
find_func(char *name)
{
    struct func *f;
    for (f = funcs; f != NULL; f = f->next) {
        if (strcmp(f->name, name) == 0)
            return f;
    }
    return NULL;
}

static void
free_node(struct node *n);

static void
free_params(struct param *params, int n)
{
    int i;
    for (i = 0; i < n; i++)
        free(params[i].name);
    free(params);
}

static void
free_func(struct func *f)
{
    free(f->name);
    free_params(f->params, f->nparams);
    free_params(f->autos, f->nautos);
    free_node(f->body);
    free(f);
}

/* 関数を登録する。再定義は置き換える。 */
static void
register_func(struct func *f)
{
    struct func **pp;
    pp = &funcs;
    while (*pp != NULL) {
        if (strcmp((*pp)->name, f->name) == 0) {
            struct func *old;
            old = *pp;
            *pp = old->next;
            free_func(old);
            break;
        }
        pp = &(*pp)->next;
    }
    f->next = funcs;
    funcs = f;
}

/* ---- 字句解析 ----
 * POSIX Lexical Conventions。識別子は
 * 小文字1文字が POSIX の範囲だが、多文字も
 * 受ける (拡張。自前判断)。数字は 0-9 と
 * A-F (ibase に従って変換)。コメントは
 * POSIX のブロックコメントと、拡張の # 行末まで。
 * 行継続は \ の直後の改行。 */

static int
src_getc(void)
{
    int c;
    if (src.has_pushback) {
        src.has_pushback = 0;
        return src.pushback;
    }
    if (src.is_stdin)
        c = getchar();
    else if (src.pos < src.len)
        c = (unsigned char)src.text[src.pos++];
    else
        c = -1;
    if (c == '\n')
        src.line++;
    if (c < 0)
        src_at_eof = 1;
    return c;
}

static void
src_ungetc(int c)
{
    src.pushback = c;
    src.has_pushback = 1;
    if (c == '\n')
        src.line--;
}

static int
is_digit_char(int c)
{
    return (c >= '0' && c <= '9') ||
        (c >= 'A' && c <= 'F');
}

static int
is_ident_start(int c)
{
    return (c >= 'a' && c <= 'z') || c == '_';
}

static int
is_ident_char(int c)
{
    return is_ident_start(c) ||
        (c >= '0' && c <= '9');
}

static int
keyword_code(char *word)
{
    if (strcmp(word, "define") == 0)
        return KW_DEFINE;
    if (strcmp(word, "auto") == 0)
        return KW_AUTO;
    if (strcmp(word, "if") == 0)
        return KW_IF;
    if (strcmp(word, "else") == 0)
        return KW_ELSE;
    if (strcmp(word, "while") == 0)
        return KW_WHILE;
    if (strcmp(word, "for") == 0)
        return KW_FOR;
    if (strcmp(word, "break") == 0)
        return KW_BREAK;
    if (strcmp(word, "continue") == 0)
        return KW_CONTINUE;
    if (strcmp(word, "return") == 0)
        return KW_RETURN;
    if (strcmp(word, "quit") == 0)
        return KW_QUIT;
    if (strcmp(word, "length") == 0)
        return KW_LENGTH;
    if (strcmp(word, "sqrt") == 0)
        return KW_SQRT;
    if (strcmp(word, "scale") == 0)
        return KW_SCALE;
    if (strcmp(word, "ibase") == 0)
        return KW_IBASE;
    if (strcmp(word, "obase") == 0)
        return KW_OBASE;
    if (strcmp(word, "print") == 0)
        return KW_PRINT;
    if (strcmp(word, "last") == 0)
        return KW_LAST;
    return 0;
}

struct buf {
    char *text;
    int len;
    int cap;
};

static void
buf_putc(struct buf *b, int c)
{
    char *text;
    if (b->len + 2 >= b->cap) {
        b->cap = b->cap > 0 ? b->cap * 2 : 64;
        b->text = xrealloc(b->text,
            (size_t)b->cap);
    }
    text = b->text;
    text[b->len] = (char)c;
    b->len = b->len + 1;
    text[b->len] = 0;
}

static int
lex_error(int line, char *msg)
{
    if (!parse_failed)
        error_at(line, msg);
    parse_failed = 1;
    tok.kind = TOK_EOF;
    tok.op = 0;
    tok.line = line;
    tok.text = NULL;
    tok_valid = 1;
    return -1;
}

/* 空白・行継続・コメントを読み飛ばし、
 * 次の意味のある文字を返す。改行は
 * トークンとして残すため返し、# コメントは
 * 改行の手前で止める。-2 は字句エラー。 */
static int
skip_space(int *line_out)
{
    int c;
    for (;;) {
        *line_out = src.line;
        c = src_getc();
        if (c == ' ' || c == '\t' || c == '\r')
            continue;
        if (c == '\\') {
            int d;
            d = src_getc();
            if (d == '\n')
                continue;
            src_ungetc(d);
            return c;
        }
        if (c == '#') {
            for (;;) {
                c = src_getc();
                if (c < 0 || c == '\n')
                    break;
            }
            if (c == '\n')
                src_ungetc(c);
            continue;
        }
        if (c == '/') {
            int d;
            d = src_getc();
            if (d != '*') {
                src_ungetc(d);
                return c;
            }
            for (;;) {
                c = src_getc();
                if (c < 0) {
                    lex_error(*line_out,
                        "unterminated comment");
                    return -2;
                }
                if (c == '*') {
                    d = src_getc();
                    if (d == '/')
                        break;
                    src_ungetc(d);
                }
            }
            continue;
        }
        return c;
    }
}

static int
lex_string(int line)
{
    struct buf b;
    int c;
    b.text = NULL;
    b.len = 0;
    b.cap = 0;
    for (;;) {
        c = src_getc();
        if (c < 0 || c == '\n') {
            free(b.text);
            return lex_error(line,
                "unterminated string");
        }
        if (c == '"')
            break;
        if (c == '\\') {
            c = src_getc();
            if (c == '\n')
                continue;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c == 'a') c = '\a';
            else if (c == 'b') c = '\b';
            else if (c == 'f') c = '\f';
            else if (c == 'v') c = '\v';
            else if (c < 0) {
                free(b.text);
                return lex_error(line,
                    "unterminated string");
            }
            /* それ以外は文字そのもの */
        }
        if (b.len > BC_MAX_DIGITS) {
            free(b.text);
            return lex_error(line, "string too long");
        }
        buf_putc(&b, c);
    }
    if (b.text == NULL)
        b.text = xstrdup("");
    tok.kind = TOK_STRING;
    tok.op = 0;
    tok.line = line;
    tok.text = b.text;
    tok_valid = 1;
    return 0;
}

static int
lex_number(int first, int line)
{
    struct buf b;
    int c;
    int seen_dot;
    b.text = NULL;
    b.len = 0;
    b.cap = 0;
    seen_dot = 0;
    c = first;
    for (;;) {
        if (c == '.')
            seen_dot = 1;
        buf_putc(&b, c);
        if (b.len > BC_MAX_DIGITS + 2) {
            free(b.text);
            return lex_error(line, "number too long");
        }
        c = src_getc();
        if (is_digit_char(c))
            continue;
        if (c == '.' && !seen_dot)
            continue;
        src_ungetc(c);
        break;
    }
    tok.kind = TOK_NUMBER;
    tok.op = 0;
    tok.line = line;
    tok.text = b.text;
    tok_valid = 1;
    return 0;
}

static int
lex_ident(int first, int line)
{
    struct buf b;
    int c;
    int i;
    b.text = NULL;
    b.len = 0;
    b.cap = 0;
    c = first;
    while (is_ident_char(c)) {
        buf_putc(&b, c);
        if (b.len > BC_MAX_NAME) {
            free(b.text);
            return lex_error(line, "name too long");
        }
        c = src_getc();
    }
    src_ungetc(c);
    i = keyword_code(b.text);
    if (i != 0) {
        free(b.text);
        tok.kind = TOK_KEYWORD;
        tok.op = i;
        tok.line = line;
        tok.text = NULL;
        tok_valid = 1;
        return 0;
    }
    tok.kind = TOK_IDENT;
    tok.op = 0;
    tok.line = line;
    tok.text = b.text;
    tok_valid = 1;
    return 0;
}

static void
set_symbol(int op, int line)
{
    tok.kind = TOK_SYMBOL;
    tok.op = op;
    tok.line = line;
    tok.text = NULL;
    tok_valid = 1;
}

/* 次のトークンを tok へ読む。
 * 呼び手は古い tok.text を解放済みであること。 */
static void
next_token(void)
{
    int line;
    int c;
    int d;
    tok.text = NULL;
    tok_valid = 0;
    if (parse_failed) {
        tok.kind = TOK_EOF;
        tok.op = 0;
        tok.line = src.line;
        tok_valid = 1;
        return;
    }
    c = skip_space(&line);
    if (c == -2)
        return;
    if (c < 0) {
        tok.kind = TOK_EOF;
        tok.op = 0;
        tok.line = line;
        tok_valid = 1;
        return;
    }
    if (c == '\n') {
        tok.kind = TOK_NEWLINE;
        tok.op = 0;
        tok.line = line;
        tok_valid = 1;
        return;
    }
    if (c == '"') {
        lex_string(line);
        return;
    }
    if (is_digit_char(c)) {
        lex_number(c, line);
        return;
    }
    if (c == '.') {
        d = src_getc();
        if (is_digit_char(d)) {
            src_ungetc(d);
            lex_number(c, line);
            return;
        }
        src_ungetc(d);
        set_symbol('.', line);
        return;
    }
    if (is_ident_start(c)) {
        lex_ident(c, line);
        return;
    }
    /* 記号 */
    d = src_getc();
    if (c == '<' && d == '=') {
        set_symbol(SY_LE, line); return;
    }
    if (c == '>' && d == '=') {
        set_symbol(SY_GE, line); return;
    }
    if (c == '=' && d == '=') {
        set_symbol(SY_EQ, line); return;
    }
    if (c == '!' && d == '=') {
        set_symbol(SY_NE, line); return;
    }
    if (c == '&' && d == '&') {
        set_symbol(SY_AND, line); return;
    }
    if (c == '|' && d == '|') {
        set_symbol(SY_OR, line); return;
    }
    if (c == '+' && d == '+') {
        set_symbol(SY_INC, line); return;
    }
    if (c == '-' && d == '-') {
        set_symbol(SY_DEC, line); return;
    }
    if (d == '=' &&
        (c == '+' || c == '-' || c == '*' ||
         c == '/' || c == '%' || c == '^')) {
        int op;
        op = c == '+' ? SY_ADD_ASSIGN :
            c == '-' ? SY_SUB_ASSIGN :
            c == '*' ? SY_MUL_ASSIGN :
            c == '/' ? SY_DIV_ASSIGN :
            c == '%' ? SY_MOD_ASSIGN :
            SY_POW_ASSIGN;
        set_symbol(op, line);
        return;
    }
    src_ungetc(d);
    if (strchr("+-*/%^(){}[],;<>!=.", c) != NULL) {
        set_symbol(c, line);
        return;
    }
    lex_error(line, "invalid character");
}

/* ---- 構文解析 ----
 * 手書き再帰下降。優先順位は低い方から
 * 代入 (右結合)、||、&&、比較、加減、乗除剰余、
 * べき乗 (右結合)、単項、後置。
 * 単項マイナスはべき乗より強く結び付くため
 * -2^2 は (-2)^2 である (bc の慣習)。 */

static void
advance(void)
{
    free(tok.text);
    tok.text = NULL;
    next_token();
}

static int
is_symbol(int op)
{
    return tok_valid && tok.kind == TOK_SYMBOL &&
        tok.op == op;
}

static int
is_keyword(int code)
{
    return tok_valid && tok.kind == TOK_KEYWORD &&
        tok.op == code;
}

static int
is_separator(void)
{
    return tok_valid &&
        (tok.kind == TOK_NEWLINE ||
         is_symbol(';'));
}

static void
skip_separators(void)
{
    while (!parse_failed && is_separator())
        advance();
}

static void
skip_newlines(void)
{
    while (!parse_failed &&
        tok.kind == TOK_NEWLINE)
        advance();
}

static struct node *
parse_fail(int line, char *msg)
{
    if (!parse_failed)
        error_at(line, msg);
    parse_failed = 1;
    return NULL;
}

static struct node *
new_node(int kind, int line)
{
    struct node *n;
    node_count++;
    if (node_count > BC_MAX_NODES) {
        parse_fail(line, "program too large");
        return NULL;
    }
    n = xmalloc(sizeof(struct node));
    n->kind = kind;
    n->op = 0;
    n->line = line;
    n->depth = 1;
    n->name = NULL;
    n->text = NULL;
    value_init(&n->num);
    n->a = NULL;
    n->b = NULL;
    n->c = NULL;
    n->d = NULL;
    n->next = NULL;
    return n;
}

static void
free_node(struct node *n)
{
    /* next の列は反復で解放する (文の数が
     * 多い関数本体で再帰を深くしないため) */
    while (n != NULL) {
        struct node *next;
        next = n->next;
        free_node(n->a);
        free_node(n->b);
        free_node(n->c);
        free_node(n->d);
        free(n->name);
        free(n->text);
        value_clear(&n->num);
        free(n);
        n = next;
    }
}

static struct node *
node1(int kind, int op, int line,
    struct node *a)
{
    struct node *n;
    n = new_node(kind, line);
    if (n == NULL) {
        free_node(a);
        return NULL;
    }
    n->op = op;
    n->a = a;
    if (a != NULL)
        n->depth = a->depth + 1;
    if (n->depth > BC_MAX_DEPTH) {
        free_node(n);
        return parse_fail(line,
            "expression too deep");
    }
    return n;
}

static struct node *
node2(int kind, int op, int line,
    struct node *a, struct node *b)
{
    struct node *n;
    int d;
    n = new_node(kind, line);
    if (n == NULL) {
        free_node(a);
        free_node(b);
        return NULL;
    }
    n->op = op;
    n->a = a;
    n->b = b;
    d = 0;
    if (a != NULL && a->depth > d)
        d = a->depth;
    if (b != NULL && b->depth > d)
        d = b->depth;
    n->depth = d + 1;
    if (n->depth > BC_MAX_DEPTH) {
        free_node(n);
        return parse_fail(line,
            "expression too deep");
    }
    return n;
}

static int
is_target(struct node *n)
{
    return n != NULL &&
        (n->kind == ND_VAR ||
         n->kind == ND_ELEM ||
         n->kind == ND_REGISTER);
}

static struct node *parse_expr(void);
static struct node *parse_statement(void);

/* 呼び出しの引数列。'(' は消費済み。
 * 引数は式か配列参照 a[]。 */
static struct node *
parse_args(void)
{
    struct node *head;
    struct node **tail;
    head = NULL;
    tail = &head;
    skip_newlines();
    if (is_symbol(')')) {
        advance();
        return head;
    }
    for (;;) {
        struct node *arg;
        arg = parse_expr();
        if (arg == NULL) {
            free_node(head);
            return NULL;
        }
        *tail = arg;
        tail = &arg->next;
        skip_newlines();
        if (is_symbol(',')) {
            advance();
            skip_newlines();
            continue;
        }
        if (is_symbol(')')) {
            advance();
            return head;
        }
        free_node(head);
        return parse_fail(tok.line,
            "expected ',' or ')' in call");
    }
}

static struct node *
parse_primary(void)
{
    struct node *n;
    int line;
    line = tok.line;
    if (parse_failed)
        return NULL;
    if (tok.kind == TOK_NUMBER) {
        char *text;
        text = tok.text;
        tok.text = NULL;
        advance();
        n = new_node(ND_NUMBER, line);
        if (n == NULL) {
            free(text);
            return NULL;
        }
        if (parse_number(text, &n->num,
            line) != 0) {
            free(text);
            free_node(n);
            parse_failed = 1;
            return NULL;
        }
        free(text);
        return n;
    }
    if (is_symbol('(')) {
        advance();
        skip_newlines();
        n = parse_expr();
        if (n == NULL)
            return NULL;
        skip_newlines();
        if (!is_symbol(')')) {
            free_node(n);
            return parse_fail(tok.line,
                "expected ')'");
        }
        advance();
        return n;
    }
    if (is_symbol('.')) {
        advance();
        return new_node(ND_LAST, line);
    }
    if (is_keyword(KW_LAST)) {
        advance();
        return new_node(ND_LAST, line);
    }
    if (is_keyword(KW_SCALE) ||
        is_keyword(KW_IBASE) ||
        is_keyword(KW_OBASE)) {
        int code;
        code = tok.op;
        advance();
        if (code == KW_SCALE && is_symbol('(')) {
            struct node *arg;
            advance();
            skip_newlines();
            arg = parse_expr();
            if (arg == NULL)
                return NULL;
            skip_newlines();
            if (!is_symbol(')')) {
                free_node(arg);
                return parse_fail(tok.line,
                    "expected ')'");
            }
            advance();
            return node1(ND_BUILTIN, KW_SCALE,
                line, arg);
        }
        n = new_node(ND_REGISTER, line);
        if (n != NULL)
            n->op = code;
        return n;
    }
    if (is_keyword(KW_LENGTH) ||
        is_keyword(KW_SQRT)) {
        int code;
        struct node *arg;
        code = tok.op;
        advance();
        if (!is_symbol('('))
            return parse_fail(line,
                "expected '(' after builtin");
        advance();
        skip_newlines();
        arg = parse_expr();
        if (arg == NULL)
            return NULL;
        skip_newlines();
        if (!is_symbol(')')) {
            free_node(arg);
            return parse_fail(tok.line,
                "expected ')'");
        }
        advance();
        return node1(ND_BUILTIN, code, line, arg);
    }
    if (tok.kind == TOK_IDENT) {
        char *name;
        name = tok.text;
        tok.text = NULL;
        advance();
        if (is_symbol('(')) {
            struct node *args;
            advance();
            args = parse_args();
            if (parse_failed) {
                free(name);
                free_node(args);
                return NULL;
            }
            n = node1(ND_CALL, 0, line, args);
            if (n == NULL) {
                free(name);
                return NULL;
            }
            n->name = name;
            return n;
        }
        if (is_symbol('[')) {
            advance();
            skip_newlines();
            if (is_symbol(']')) {
                advance();
                n = new_node(ND_ARRAYREF, line);
                if (n == NULL) {
                    free(name);
                    return NULL;
                }
                n->name = name;
                return n;
            }
            {
                struct node *index;
                index = parse_expr();
                if (index == NULL) {
                    free(name);
                    return NULL;
                }
                skip_newlines();
                if (!is_symbol(']')) {
                    free(name);
                    free_node(index);
                    return parse_fail(tok.line,
                        "expected ']'");
                }
                advance();
                n = node1(ND_ELEM, 0, line, index);
                if (n == NULL) {
                    free(name);
                    return NULL;
                }
                n->name = name;
                return n;
            }
        }
        n = new_node(ND_VAR, line);
        if (n == NULL) {
            free(name);
            return NULL;
        }
        n->name = name;
        return n;
    }
    return parse_fail(line, "expected expression");
}

static struct node *
parse_postfix(void)
{
    struct node *n;
    n = parse_primary();
    if (n == NULL)
        return NULL;
    if (is_symbol(SY_INC) || is_symbol(SY_DEC)) {
        int op;
        int line;
        op = tok.op;
        line = tok.line;
        if (!is_target(n)) {
            free_node(n);
            return parse_fail(line,
                "increment target expected");
        }
        advance();
        return node1(ND_POSTINC, op, line, n);
    }
    return n;
}

static struct node *
parse_unary(void)
{
    int line;
    line = tok.line;
    if (is_symbol('-') || is_symbol('!') ||
        is_symbol('+')) {
        int op;
        struct node *a;
        op = tok.op;
        advance();
        skip_newlines();
        if (++parse_depth > BC_MAX_DEPTH) {
            parse_depth--;
            return parse_fail(line,
                "expression too deep");
        }
        a = parse_unary();
        parse_depth--;
        if (a == NULL)
            return NULL;
        if (op == '+')
            return a;
        return node1(ND_UNARY, op, line, a);
    }
    if (is_symbol(SY_INC) || is_symbol(SY_DEC)) {
        int op;
        struct node *a;
        op = tok.op;
        advance();
        a = parse_postfix();
        if (a == NULL)
            return NULL;
        if (!is_target(a)) {
            free_node(a);
            return parse_fail(line,
                "increment target expected");
        }
        return node1(ND_PREINC, op, line, a);
    }
    return parse_postfix();
}

static struct node *
parse_power(void)
{
    struct node *left;
    left = parse_unary();
    if (left == NULL)
        return NULL;
    if (is_symbol('^')) {
        int line;
        struct node *right;
        line = tok.line;
        advance();
        skip_newlines();
        if (++parse_depth > BC_MAX_DEPTH) {
            parse_depth--;
            free_node(left);
            return parse_fail(line,
                "expression too deep");
        }
        right = parse_power();
        parse_depth--;
        if (right == NULL) {
            free_node(left);
            return NULL;
        }
        return node2(ND_BINARY, '^', line,
            left, right);
    }
    return left;
}

static int
level_op(int level, int op)
{
    if (level == 0)
        return op == SY_OR;
    if (level == 1)
        return op == SY_AND;
    if (level == 2)
        return op == '<' || op == '>' ||
            op == SY_LE || op == SY_GE ||
            op == SY_EQ || op == SY_NE;
    if (level == 3)
        return op == '+' || op == '-';
    return op == '*' || op == '/' || op == '%';
}

static struct node *
parse_level(int level)
{
    struct node *left;
    if (level >= 5)
        return parse_power();
    left = parse_level(level + 1);
    if (left == NULL)
        return NULL;
    while (tok.kind == TOK_SYMBOL &&
        level_op(level, tok.op)) {
        int op;
        int line;
        struct node *right;
        op = tok.op;
        line = tok.line;
        advance();
        skip_newlines();
        right = parse_level(level + 1);
        if (right == NULL) {
            free_node(left);
            return NULL;
        }
        left = node2(ND_BINARY, op, line,
            left, right);
        if (left == NULL)
            return NULL;
    }
    return left;
}

static int
is_assign_op(int op)
{
    return op == '=' ||
        op == SY_ADD_ASSIGN ||
        op == SY_SUB_ASSIGN ||
        op == SY_MUL_ASSIGN ||
        op == SY_DIV_ASSIGN ||
        op == SY_MOD_ASSIGN ||
        op == SY_POW_ASSIGN;
}

static struct node *
parse_expr(void)
{
    struct node *left;
    left = parse_level(0);
    if (left == NULL)
        return NULL;
    if (tok.kind == TOK_SYMBOL &&
        is_assign_op(tok.op)) {
        int op;
        int line;
        struct node *right;
        op = tok.op;
        line = tok.line;
        if (!is_target(left)) {
            free_node(left);
            return parse_fail(line,
                "assignment target expected");
        }
        advance();
        skip_newlines();
        if (++parse_depth > BC_MAX_DEPTH) {
            parse_depth--;
            free_node(left);
            return parse_fail(line,
                "expression too deep");
        }
        right = parse_expr();
        parse_depth--;
        if (right == NULL) {
            free_node(left);
            return NULL;
        }
        return node2(ND_ASSIGN, op, line,
            left, right);
    }
    return left;
}

/* 文の列。'}' か EOF の手前で止まる。
 * 区切りは呼び手が消費する形にそろえる。 */
static struct node *
parse_statement_list(void)
{
    struct node *head;
    struct node **tail;
    head = NULL;
    tail = &head;
    for (;;) {
        struct node *stmt;
        skip_separators();
        if (parse_failed ||
            tok.kind == TOK_EOF ||
            is_symbol('}'))
            break;
        stmt = parse_statement();
        if (stmt == NULL) {
            free_node(head);
            return NULL;
        }
        *tail = stmt;
        tail = &stmt->next;
        if (!is_separator() &&
            !is_symbol('}') &&
            tok.kind != TOK_EOF) {
            free_node(head);
            return parse_fail(tok.line,
                "expected separator");
        }
    }
    if (parse_failed) {
        free_node(head);
        return NULL;
    }
    return head;
}

static struct node *
parse_block(void)
{
    int line;
    struct node *body;
    struct node *n;
    line = tok.line;
    advance();
    body = parse_statement_list();
    if (parse_failed)
        return NULL;
    if (!is_symbol('}')) {
        free_node(body);
        return parse_fail(tok.line,
            "expected '}'");
    }
    advance();
    n = node1(ND_BLOCK, 0, line, body);
    return n;
}

/* if / while / for の本体。改行の後の文も
 * 本体として読む (自前判断)。空文も受ける。 */
static struct node *
parse_body(void)
{
    skip_newlines();
    if (is_symbol(';')) {
        struct node *n;
        n = new_node(ND_EMPTY, tok.line);
        advance();
        return n;
    }
    return parse_statement();
}

static int
expect_symbol(int op, char *msg)
{
    if (!is_symbol(op)) {
        parse_fail(tok.line, msg);
        return -1;
    }
    advance();
    return 0;
}

static struct node *
parse_condition(void)
{
    struct node *cond;
    if (expect_symbol('(', "expected '('") != 0)
        return NULL;
    skip_newlines();
    cond = parse_expr();
    if (cond == NULL)
        return NULL;
    skip_newlines();
    if (expect_symbol(')', "expected ')'") != 0) {
        free_node(cond);
        return NULL;
    }
    return cond;
}

static struct node *
parse_if(void)
{
    int line;
    struct node *cond;
    struct node *then_part;
    struct node *else_part;
    struct node *n;
    line = tok.line;
    advance();
    cond = parse_condition();
    if (cond == NULL)
        return NULL;
    then_part = parse_body();
    if (then_part == NULL) {
        free_node(cond);
        return NULL;
    }
    else_part = NULL;
    if (is_keyword(KW_ELSE)) {
        advance();
        else_part = parse_body();
        if (else_part == NULL) {
            free_node(cond);
            free_node(then_part);
            return NULL;
        }
    }
    n = node2(ND_IF, 0, line, cond, then_part);
    if (n == NULL) {
        free_node(else_part);
        return NULL;
    }
    n->c = else_part;
    return n;
}

static struct node *
parse_while(void)
{
    int line;
    struct node *cond;
    struct node *body;
    line = tok.line;
    advance();
    cond = parse_condition();
    if (cond == NULL)
        return NULL;
    parse_loop_depth++;
    body = parse_body();
    parse_loop_depth--;
    if (body == NULL) {
        free_node(cond);
        return NULL;
    }
    return node2(ND_WHILE, 0, line, cond, body);
}

static struct node *
parse_for(void)
{
    int line;
    struct node *init;
    struct node *cond;
    struct node *incr;
    struct node *body;
    struct node *n;
    line = tok.line;
    advance();
    init = NULL;
    cond = NULL;
    incr = NULL;
    if (expect_symbol('(', "expected '('") != 0)
        return NULL;
    skip_newlines();
    if (!is_symbol(';')) {
        init = parse_expr();
        if (init == NULL)
            return NULL;
        skip_newlines();
    }
    if (expect_symbol(';',
        "expected ';' in for") != 0)
        goto fail;
    skip_newlines();
    if (!is_symbol(';')) {
        cond = parse_expr();
        if (cond == NULL)
            goto fail;
        skip_newlines();
    }
    if (expect_symbol(';',
        "expected ';' in for") != 0)
        goto fail;
    skip_newlines();
    if (!is_symbol(')')) {
        incr = parse_expr();
        if (incr == NULL)
            goto fail;
        skip_newlines();
    }
    if (expect_symbol(')', "expected ')'") != 0)
        goto fail;
    parse_loop_depth++;
    body = parse_body();
    parse_loop_depth--;
    if (body == NULL)
        goto fail;
    n = node2(ND_FOR, 0, line, init, cond);
    if (n == NULL) {
        free_node(incr);
        free_node(body);
        return NULL;
    }
    n->c = incr;
    /* ND_FOR は a=init b=cond c=incr d=本体 */
    n->d = body;
    return n;
fail:
    free_node(init);
    free_node(cond);
    free_node(incr);
    return NULL;
}

/* print 文 (拡張。自前判断)。
 * 項目は文字列か式で、改行は付けない。 */
static struct node *
parse_print(void)
{
    int line;
    struct node *head;
    struct node **tail;
    struct node *n;
    line = tok.line;
    advance();
    head = NULL;
    tail = &head;
    for (;;) {
        struct node *item;
        if (tok.kind == TOK_STRING) {
            item = new_node(ND_STRING, tok.line);
            if (item == NULL) {
                free_node(head);
                return NULL;
            }
            item->text = tok.text;
            tok.text = NULL;
            advance();
        } else {
            item = parse_expr();
            if (item == NULL) {
                free_node(head);
                return NULL;
            }
        }
        *tail = item;
        tail = &item->next;
        if (is_symbol(',')) {
            advance();
            skip_newlines();
            continue;
        }
        break;
    }
    n = node1(ND_PRINT_STMT, 0, line, head);
    return n;
}

static struct node *
parse_statement(void)
{
    int line;
    struct node *n;
    line = tok.line;
    if (parse_failed)
        return NULL;
    if (++parse_depth > BC_MAX_DEPTH) {
        parse_depth--;
        return parse_fail(line,
            "statement too deep");
    }
    n = NULL;
    if (is_symbol('{'))
        n = parse_block();
    else if (is_keyword(KW_IF))
        n = parse_if();
    else if (is_keyword(KW_WHILE))
        n = parse_while();
    else if (is_keyword(KW_FOR))
        n = parse_for();
    else if (is_keyword(KW_BREAK)) {
        advance();
        if (parse_loop_depth <= 0)
            n = parse_fail(line,
                "break outside loop");
        else
            n = new_node(ND_BREAK, line);
    } else if (is_keyword(KW_CONTINUE)) {
        advance();
        if (parse_loop_depth <= 0)
            n = parse_fail(line,
                "continue outside loop");
        else
            n = new_node(ND_CONTINUE, line);
    } else if (is_keyword(KW_QUIT)) {
        advance();
        n = new_node(ND_QUIT, line);
    } else if (is_keyword(KW_RETURN)) {
        advance();
        if (!parse_in_function) {
            n = parse_fail(line,
                "return outside function");
        } else if (is_separator() ||
            is_symbol('}') ||
            tok.kind == TOK_EOF) {
            n = new_node(ND_RETURN, line);
        } else {
            struct node *expr;
            expr = parse_expr();
            if (expr != NULL)
                n = node1(ND_RETURN, 0,
                    line, expr);
        }
    } else if (is_keyword(KW_PRINT)) {
        n = parse_print();
    } else if (tok.kind == TOK_STRING) {
        n = new_node(ND_STRING_STMT, line);
        if (n != NULL) {
            n->text = tok.text;
            tok.text = NULL;
        }
        advance();
    } else if (is_keyword(KW_DEFINE) ||
        is_keyword(KW_AUTO) ||
        is_keyword(KW_ELSE)) {
        n = parse_fail(line,
            "unexpected keyword");
    } else {
        struct node *expr;
        expr = parse_expr();
        if (expr != NULL) {
            /* 代入文は表示しない (POSIX)。
             * それ以外の式文は値を表示する。 */
            n = node1(ND_EXPR_STMT,
                expr->kind == ND_ASSIGN ? 0 : 1,
                line, expr);
        }
    }
    parse_depth--;
    return n;
}

/* パラメータ / auto の列。
 * 終端記号 (')' か区切り) の手前で止まる。 */
static int
parse_param_list(struct param **out, int *nout,
    int in_parens)
{
    struct param *list;
    int n;
    int cap;
    list = NULL;
    n = 0;
    cap = 0;
    *out = NULL;
    *nout = 0;
    if (in_parens)
        skip_newlines();
    if (in_parens && is_symbol(')'))
        return 0;
    if (!in_parens && is_separator())
        return 0;
    for (;;) {
        char *name;
        int is_array;
        if (tok.kind != TOK_IDENT) {
            parse_fail(tok.line,
                "name expected");
            goto fail;
        }
        name = tok.text;
        tok.text = NULL;
        advance();
        is_array = 0;
        if (is_symbol('[')) {
            advance();
            if (expect_symbol(']',
                "expected ']'") != 0) {
                free(name);
                goto fail;
            }
            is_array = 1;
        }
        if (n >= cap) {
            cap = cap > 0 ? cap * 2 : 8;
            list = xrealloc(list,
                sizeof(struct param) *
                (size_t)cap);
        }
        list[n].name = name;
        list[n].is_array = is_array;
        n++;
        if (in_parens)
            skip_newlines();
        if (is_symbol(',')) {
            advance();
            skip_newlines();
            continue;
        }
        break;
    }
    *out = list;
    *nout = n;
    return 0;
fail:
    free_params(list, n);
    return -1;
}

static int
params_have_dup(struct param *a, int na,
    struct param *b, int nb)
{
    int i;
    int j;
    for (i = 0; i < na; i++) {
        for (j = 0; j < nb; j++) {
            if (a == b && i == j)
                continue;
            if (a[i].is_array == b[j].is_array &&
                strcmp(a[i].name, b[j].name) == 0)
                return 1;
        }
    }
    return 0;
}

/* define name(params) { auto ...; 本体 }
 * POSIX Grammar。最上位でのみ受ける。 */
static struct func *
parse_define(void)
{
    int line;
    struct func *f;
    struct node *body;
    int saved_loop;
    int saved_in_function;
    line = tok.line;
    advance();
    if (tok.kind != TOK_IDENT) {
        parse_fail(tok.line,
            "function name expected");
        return NULL;
    }
    f = xmalloc(sizeof(struct func));
    f->name = tok.text;
    tok.text = NULL;
    f->params = NULL;
    f->nparams = 0;
    f->autos = NULL;
    f->nautos = 0;
    f->body = NULL;
    f->next = NULL;
    advance();
    if (expect_symbol('(', "expected '('") != 0)
        goto fail;
    if (parse_param_list(&f->params,
        &f->nparams, 1) != 0)
        goto fail;
    if (expect_symbol(')', "expected ')'") != 0)
        goto fail;
    skip_newlines();
    if (expect_symbol('{', "expected '{'") != 0)
        goto fail;
    skip_separators();
    if (is_keyword(KW_AUTO)) {
        advance();
        if (parse_param_list(&f->autos,
            &f->nautos, 0) != 0)
            goto fail;
        if (!is_separator() && !is_symbol('}')) {
            parse_fail(tok.line,
                "expected separator after auto");
            goto fail;
        }
    }
    if (params_have_dup(f->params, f->nparams,
        f->params, f->nparams) ||
        params_have_dup(f->autos, f->nautos,
        f->autos, f->nautos) ||
        params_have_dup(f->params, f->nparams,
        f->autos, f->nautos)) {
        parse_fail(line,
            "duplicate parameter or auto name");
        goto fail;
    }
    saved_loop = parse_loop_depth;
    saved_in_function = parse_in_function;
    parse_loop_depth = 0;
    parse_in_function = 1;
    body = parse_statement_list();
    parse_loop_depth = saved_loop;
    parse_in_function = saved_in_function;
    if (parse_failed) {
        free_node(body);
        goto fail;
    }
    if (!is_symbol('}')) {
        free_node(body);
        parse_fail(tok.line, "expected '}'");
        goto fail;
    }
    advance();
    f->body = node1(ND_BLOCK, 0, line, body);
    if (f->body == NULL)
        goto fail;
    return f;
fail:
    free_func(f);
    return NULL;
}

/* ---- 実行器 ---- */

static int eval_node(struct node *n,
    struct value *out);
static int exec_node(struct node *n);

static long
register_value(int code)
{
    if (code == KW_SCALE)
        return scale_reg;
    if (code == KW_IBASE)
        return ibase_reg;
    return obase_reg;
}

/* レジスタへ設定する。値は整数部へ切り捨て、
 * 範囲は dc と揃える (自前判断)。
 * 失敗したらレジスタは変えない。 */
static int
set_register(int code, struct value *v, int line)
{
    long n;
    if (value_to_long(v, &n) != BN_OK)
        return fail_at(line, "value out of range");
    if (code == KW_SCALE) {
        if (n < 0 || n > BC_MAX_SCALE)
            return fail_at(line,
                "scale out of range");
        scale_reg = (int)n;
    } else if (code == KW_IBASE) {
        if (n < 2 || n > 16)
            return fail_at(line,
                "ibase must be between 2 and 16");
        ibase_reg = (int)n;
    } else {
        if (n < 2 || n > 99)
            return fail_at(line,
                "obase must be between 2 and 99");
        obase_reg = (int)n;
    }
    return 0;
}

/* 添字を評価する。整数部へ切り捨て、
 * 範囲は dc と揃える。 */
static int
eval_index(struct node *n, int *out)
{
    struct value v;
    long index;
    value_init(&v);
    if (eval_node(n->a, &v) != 0)
        return -1;
    if (value_to_long(&v, &index) != BN_OK ||
        index < 0 || index > BC_MAX_ARRAY) {
        value_clear(&v);
        return fail_at(n->line,
            "array index out of range");
    }
    value_clear(&v);
    *out = (int)index;
    return 0;
}

/* 代入先を読む。index は ND_ELEM のときだけ
 * 意味を持ち、呼び手が評価済みであること。
 * out は初期化済みで空。 */
static int
read_target(struct node *n, int index,
    struct value *out)
{
    struct binding *b;
    if (n->kind == ND_REGISTER) {
        value_set_long(out,
            register_value(n->op));
        return 0;
    }
    if (n->kind == ND_VAR) {
        b = find_binding(n->name, 0);
        if (b == NULL) {
            value_set_long(out, 0);
            return 0;
        }
        value_copy(out, &b->val);
        return 0;
    }
    /* ND_ELEM */
    b = find_binding(n->name, 1);
    if (b == NULL || index >= b->arr_len) {
        value_set_long(out, 0);
        return 0;
    }
    value_copy(out, b->arr + index);
    return 0;
}

/* 代入先へ書く。v の所有権を取る。
 * 束縛はここで引き直す (右辺の評価で
 * 大域の表が伸びても壊れないため)。 */
static int
store_target(struct node *n, int index,
    struct value *v)
{
    struct binding *b;
    if (n->kind == ND_REGISTER) {
        int r;
        r = set_register(n->op, v, n->line);
        value_clear(v);
        return r;
    }
    if (n->kind == ND_VAR) {
        b = ensure_binding(n->name, 0);
        value_clear(&b->val);
        value_init(&b->val);
        value_move(&b->val, v);
        return 0;
    }
    b = ensure_binding(n->name, 1);
    array_ensure(b, index);
    value_clear(b->arr + index);
    value_init(b->arr + index);
    value_move(b->arr + index, v);
    return 0;
}

static int
assign_binary_op(int op)
{
    if (op == SY_ADD_ASSIGN) return '+';
    if (op == SY_SUB_ASSIGN) return '-';
    if (op == SY_MUL_ASSIGN) return '*';
    if (op == SY_DIV_ASSIGN) return '/';
    if (op == SY_MOD_ASSIGN) return '%';
    return '^';
}

/* 代入式。添字は一度だけ評価する。
 * 式の値は代入した値 (レジスタでは
 * 切り捨て前の値)。out は空で初期化済み。 */
static int
eval_assign(struct node *n, struct value *out)
{
    int index;
    struct value rhs;
    struct value result;
    index = 0;
    if (n->a->kind == ND_ELEM &&
        eval_index(n->a, &index) != 0)
        return -1;
    value_init(&result);
    if (n->op == '=') {
        value_init(&rhs);
        if (eval_node(n->b, &rhs) != 0)
            return -1;
        value_move(&result, &rhs);
    } else {
        struct value old;
        int op;
        op = assign_binary_op(n->op);
        value_init(&old);
        read_target(n->a, index, &old);
        value_init(&rhs);
        if (eval_node(n->b, &rhs) != 0) {
            value_clear(&old);
            return -1;
        }
        if (op == '^') {
            if (apply_pow(&result, &old,
                &rhs, n->line) != 0) {
                value_clear(&old);
                value_clear(&rhs);
                return -1;
            }
        } else if (apply_binary(op, &result,
            &old, &rhs, n->line) != 0) {
            value_clear(&old);
            value_clear(&rhs);
            return -1;
        }
        value_clear(&old);
        value_clear(&rhs);
    }
    value_copy(out, &result);
    if (store_target(n->a, index, &result) != 0) {
        value_clear(out);
        value_init(out);
        return -1;
    }
    return 0;
}

static int
eval_incdec(struct node *n, struct value *out,
    int is_pre)
{
    int index;
    struct value old;
    struct value one;
    struct value result;
    index = 0;
    if (n->a->kind == ND_ELEM &&
        eval_index(n->a, &index) != 0)
        return -1;
    value_init(&old);
    read_target(n->a, index, &old);
    value_init(&one);
    value_set_long(&one, 1);
    value_init(&result);
    if (apply_binary(
        n->op == SY_INC ? '+' : '-',
        &result, &old, &one, n->line) != 0) {
        value_clear(&old);
        value_clear(&one);
        return -1;
    }
    value_clear(&one);
    if (is_pre)
        value_copy(out, &result);
    else
        value_copy(out, &old);
    value_clear(&old);
    if (store_target(n->a, index, &result) != 0) {
        value_clear(out);
        value_init(out);
        return -1;
    }
    return 0;
}

/* 配列束縛の中身を複写する。
 * dst は binding_init 済みであること。 */
static void
binding_copy_array(struct binding *dst,
    struct binding *src)
{
    int i;
    if (src == NULL)
        return;
    if (src->arr_len > 0) {
        array_ensure(dst, src->arr_len - 1);
        for (i = 0; i < src->arr_len; i++) {
            value_clear(dst->arr + i);
            value_init(dst->arr + i);
            value_copy(dst->arr + i,
                src->arr + i);
        }
    }
}

static void
free_frame(struct frame *f)
{
    int i;
    for (i = 0; i < f->nbinds; i++)
        binding_clear(f->binds + i);
    free(f->binds);
    free(f);
}

/* 関数呼び出し。配列引数は複写で渡す
 * (POSIX の値渡し)。out は空で初期化済み。 */
static int
eval_call(struct node *n, struct value *out)
{
    struct func *f;
    struct node *arg;
    struct value *argv;
    struct binding *arrv;
    int argc;
    int i;
    f = find_func(n->name);
    if (f == NULL)
        return fail_at(n->line,
            "undefined function");
    argc = 0;
    for (arg = n->a; arg != NULL; arg = arg->next)
        argc++;
    if (argc != f->nparams)
        return fail_at(n->line,
            "wrong number of arguments");
    if (call_depth >= BC_MAX_DEPTH)
        return fail_at(n->line,
            "function call too deep");
    argv = NULL;
    arrv = NULL;
    if (argc > 0) {
        argv = xmalloc(sizeof(struct value) *
            (size_t)argc);
        arrv = xmalloc(sizeof(struct binding) *
            (size_t)argc);
        for (i = 0; i < argc; i++) {
            value_init(argv + i);
            arrv[i].name = NULL;
            arrv[i].is_array = 0;
            value_init(&arrv[i].val);
            arrv[i].arr = NULL;
            arrv[i].arr_len = 0;
            arrv[i].arr_cap = 0;
        }
    }
    i = 0;
    for (arg = n->a; arg != NULL;
        arg = arg->next) {
        if (f->params[i].is_array) {
            struct binding *src;
            if (arg->kind != ND_ARRAYREF)
                goto arg_error;
            binding_init(arrv + i,
                f->params[i].name, 1);
            src = find_binding(arg->name, 1);
            binding_copy_array(arrv + i, src);
        } else {
            if (arg->kind == ND_ARRAYREF)
                goto arg_error;
            if (eval_node(arg, argv + i) != 0)
                goto eval_error;
        }
        i++;
    }
    {
        struct frame *frame;
        int flow;
        int nb;
        nb = f->nparams + f->nautos;
        frame = xmalloc(sizeof(struct frame));
        frame->binds = NULL;
        frame->nbinds = nb;
        frame->prev = current_frame;
        if (nb > 0)
            frame->binds = xmalloc(
                sizeof(struct binding) *
                (size_t)nb);
        for (i = 0; i < f->nparams; i++) {
            if (f->params[i].is_array) {
                /* arrv の所有権を移す */
                frame->binds[i].name = arrv[i].name;
                frame->binds[i].is_array = 1;
                value_init(&frame->binds[i].val);
                value_move(&frame->binds[i].val,
                    &arrv[i].val);
                frame->binds[i].arr = arrv[i].arr;
                frame->binds[i].arr_len =
                    arrv[i].arr_len;
                frame->binds[i].arr_cap =
                    arrv[i].arr_cap;
                arrv[i].name = NULL;
                value_init(&arrv[i].val);
                arrv[i].arr = NULL;
                arrv[i].arr_len = 0;
                arrv[i].arr_cap = 0;
            } else {
                binding_init(frame->binds + i,
                    f->params[i].name, 0);
                value_clear(&frame->binds[i].val);
                value_init(&frame->binds[i].val);
                value_move(&frame->binds[i].val,
                    argv + i);
            }
        }
        for (i = 0; i < f->nautos; i++)
            binding_init(
                frame->binds + f->nparams + i,
                f->autos[i].name,
                f->autos[i].is_array);
        free(argv);
        free(arrv);
        current_frame = frame;
        call_depth++;
        flow = exec_node(f->body);
        call_depth--;
        current_frame = frame->prev;
        free_frame(frame);
        if (flow == FLOW_RETURN) {
            value_move(out, &return_value);
            return 0;
        }
        if (flow == FLOW_QUIT) {
            value_set_long(out, 0);
            return 0;
        }
        if (flow != FLOW_NORMAL)
            return -1;
        value_set_long(out, 0);
        return 0;
    }
arg_error:
    fail_at(n->line, "array argument expected");
eval_error:
    for (i = 0; i < argc; i++) {
        value_clear(argv + i);
        if (arrv[i].name != NULL)
            binding_clear(arrv + i);
    }
    free(argv);
    free(arrv);
    return -1;
}

static int
eval_binary(struct node *n, struct value *out)
{
    struct value a;
    struct value b;
    int r;
    value_init(&a);
    if (eval_node(n->a, &a) != 0)
        return -1;
    if (n->op == SY_AND || n->op == SY_OR) {
        int truth;
        truth = !dec_is_zero(&a.num);
        value_clear(&a);
        if ((n->op == SY_AND && !truth) ||
            (n->op == SY_OR && truth)) {
            value_set_long(out, truth);
            return 0;
        }
        value_init(&b);
        if (eval_node(n->b, &b) != 0)
            return -1;
        truth = !dec_is_zero(&b.num);
        value_clear(&b);
        value_set_long(out, truth);
        return 0;
    }
    value_init(&b);
    if (eval_node(n->b, &b) != 0) {
        value_clear(&a);
        return -1;
    }
    if (n->op == '<' || n->op == '>' ||
        n->op == SY_LE || n->op == SY_GE ||
        n->op == SY_EQ || n->op == SY_NE) {
        int cmp;
        int truth;
        cmp = dec_cmp(&a.num, &b.num);
        value_clear(&a);
        value_clear(&b);
        if (n->op == '<') truth = cmp < 0;
        else if (n->op == '>') truth = cmp > 0;
        else if (n->op == SY_LE) truth = cmp <= 0;
        else if (n->op == SY_GE) truth = cmp >= 0;
        else if (n->op == SY_EQ) truth = cmp == 0;
        else truth = cmp != 0;
        value_set_long(out, truth);
        return 0;
    }
    if (n->op == '^')
        r = apply_pow(out, &a, &b, n->line);
    else
        r = apply_binary(n->op, out, &a, &b,
            n->line);
    value_clear(&a);
    value_clear(&b);
    return r;
}

static int
eval_builtin(struct node *n, struct value *out)
{
    struct value a;
    if (n->op == KW_LENGTH &&
        n->a->kind == ND_ARRAYREF) {
        struct binding *b;
        b = find_binding(n->a->name, 1);
        value_set_long(out,
            b != NULL ? b->arr_len : 0);
        return 0;
    }
    value_init(&a);
    if (eval_node(n->a, &a) != 0)
        return -1;
    if (n->op == KW_LENGTH) {
        long len;
        len = dec_length(&a.num);
        value_clear(&a);
        value_set_long(out, len);
        return 0;
    }
    if (n->op == KW_SCALE) {
        long sc;
        sc = a.num.scale;
        value_clear(&a);
        value_set_long(out, sc);
        return 0;
    }
    {
        int r;
        r = apply_sqrt(out, &a, n->line);
        value_clear(&a);
        return r;
    }
}

/* 式を評価する。out は空で初期化済み。
 * 成功で0、失敗で-1 (out は空に戻る)。 */
static int
eval_node(struct node *n, struct value *out)
{
    if (quit_flag) {
        value_set_long(out, 0);
        return 0;
    }
    if (n->kind == ND_NUMBER) {
        value_copy(out, &n->num);
        return 0;
    }
    if (n->kind == ND_VAR ||
        n->kind == ND_REGISTER) {
        return read_target(n, 0, out);
    }
    if (n->kind == ND_ELEM) {
        int index;
        if (eval_index(n, &index) != 0)
            return -1;
        return read_target(n, index, out);
    }
    if (n->kind == ND_LAST) {
        value_copy(out, &last_value);
        return 0;
    }
    if (n->kind == ND_ARRAYREF)
        return fail_at(n->line,
            "array used as a value");
    if (n->kind == ND_CALL)
        return eval_call(n, out);
    if (n->kind == ND_BUILTIN)
        return eval_builtin(n, out);
    if (n->kind == ND_ASSIGN)
        return eval_assign(n, out);
    if (n->kind == ND_PREINC)
        return eval_incdec(n, out, 1);
    if (n->kind == ND_POSTINC)
        return eval_incdec(n, out, 0);
    if (n->kind == ND_UNARY) {
        struct value a;
        value_init(&a);
        if (eval_node(n->a, &a) != 0)
            return -1;
        if (n->op == '!') {
            int truth;
            truth = dec_is_zero(&a.num);
            value_clear(&a);
            value_set_long(out, truth);
            return 0;
        }
        value_alloc(out, a.num.v.len + 4);
        dec_neg(&out->num, &a.num, NULL);
        value_clear(&a);
        return 0;
    }
    if (n->kind == ND_BINARY)
        return eval_binary(n, out);
    return fail_at(n->line, "bad expression");
}

static int
exec_expr_discard(struct node *n)
{
    struct value v;
    if (n == NULL)
        return FLOW_NORMAL;
    value_init(&v);
    if (eval_node(n, &v) != 0)
        return FLOW_ERROR;
    value_clear(&v);
    if (quit_flag)
        return FLOW_QUIT;
    return FLOW_NORMAL;
}

static int
exec_condition(struct node *n, int *truth)
{
    struct value v;
    value_init(&v);
    if (eval_node(n, &v) != 0)
        return FLOW_ERROR;
    *truth = !dec_is_zero(&v.num);
    value_clear(&v);
    if (quit_flag)
        return FLOW_QUIT;
    return FLOW_NORMAL;
}

/* 文を実行する。流れの種別を返す。 */
static int
exec_node(struct node *n)
{
    if (n == NULL)
        return FLOW_NORMAL;
    if (quit_flag)
        return FLOW_QUIT;
    if (n->kind == ND_EMPTY)
        return FLOW_NORMAL;
    if (n->kind == ND_BLOCK) {
        struct node *stmt;
        for (stmt = n->a; stmt != NULL;
            stmt = stmt->next) {
            int flow;
            flow = exec_node(stmt);
            if (flow != FLOW_NORMAL)
                return flow;
        }
        return FLOW_NORMAL;
    }
    if (n->kind == ND_EXPR_STMT) {
        struct value v;
        value_init(&v);
        if (eval_node(n->a, &v) != 0)
            return FLOW_ERROR;
        if (quit_flag) {
            value_clear(&v);
            return FLOW_QUIT;
        }
        if (n->op) {
            print_value(&v);
            putchar('\n');
            fflush(stdout);
            value_clear(&last_value);
            value_init(&last_value);
            value_copy(&last_value, &v);
        }
        value_clear(&v);
        return FLOW_NORMAL;
    }
    if (n->kind == ND_STRING_STMT) {
        fputs(n->text, stdout);
        fflush(stdout);
        return FLOW_NORMAL;
    }
    if (n->kind == ND_PRINT_STMT) {
        struct node *item;
        for (item = n->a; item != NULL;
            item = item->next) {
            if (item->kind == ND_STRING) {
                fputs(item->text, stdout);
            } else {
                struct value v;
                value_init(&v);
                if (eval_node(item, &v) != 0)
                    return FLOW_ERROR;
                print_value(&v);
                value_clear(&last_value);
                value_init(&last_value);
                value_copy(&last_value, &v);
                value_clear(&v);
                if (quit_flag)
                    return FLOW_QUIT;
            }
        }
        fflush(stdout);
        return FLOW_NORMAL;
    }
    if (n->kind == ND_IF) {
        int truth;
        int flow;
        flow = exec_condition(n->a, &truth);
        if (flow != FLOW_NORMAL)
            return flow;
        if (truth)
            return exec_node(n->b);
        if (n->c != NULL)
            return exec_node(n->c);
        return FLOW_NORMAL;
    }
    if (n->kind == ND_WHILE) {
        for (;;) {
            int truth;
            int flow;
            flow = exec_condition(n->a, &truth);
            if (flow != FLOW_NORMAL)
                return flow;
            if (!truth)
                return FLOW_NORMAL;
            flow = exec_node(n->b);
            if (flow == FLOW_BREAK)
                return FLOW_NORMAL;
            if (flow != FLOW_NORMAL &&
                flow != FLOW_CONTINUE)
                return flow;
        }
    }
    if (n->kind == ND_FOR) {
        int flow;
        flow = exec_expr_discard(n->a);
        if (flow != FLOW_NORMAL)
            return flow;
        for (;;) {
            if (n->b != NULL) {
                int truth;
                flow = exec_condition(n->b,
                    &truth);
                if (flow != FLOW_NORMAL)
                    return flow;
                if (!truth)
                    return FLOW_NORMAL;
            }
            flow = exec_node(n->d);
            if (flow == FLOW_BREAK)
                return FLOW_NORMAL;
            if (flow != FLOW_NORMAL &&
                flow != FLOW_CONTINUE)
                return flow;
            flow = exec_expr_discard(n->c);
            if (flow != FLOW_NORMAL)
                return flow;
        }
    }
    if (n->kind == ND_BREAK)
        return FLOW_BREAK;
    if (n->kind == ND_CONTINUE)
        return FLOW_CONTINUE;
    if (n->kind == ND_QUIT) {
        quit_flag = 1;
        return FLOW_QUIT;
    }
    if (n->kind == ND_RETURN) {
        value_clear(&return_value);
        value_init(&return_value);
        if (n->a == NULL) {
            value_set_long(&return_value, 0);
            return FLOW_RETURN;
        }
        if (eval_node(n->a,
            &return_value) != 0)
            return FLOW_ERROR;
        if (quit_flag)
            return FLOW_QUIT;
        return FLOW_RETURN;
    }
    error_at(n->line, "bad statement");
    return FLOW_ERROR;
}

/* ---- -l 数学ライブラリ ----
 * bc 言語で書いた級数展開 (POSIX -l の
 * s/c/a/l/e。j は段1では入れない。
 * doc/bignum-inventory.md の推奨どおり
 * 後段候補とし、man bc に明記する)。
 * 正本は userland/own/bc/bc.library で、
 * KosabaOS 同梱時は /usr/share/bc.library
 * 等へ置ける。コマンドは同じ本文を埋め込んで
 * 読むため、ファイルが無くても -l が使える
 * (自前判断)。両者が同じことは
 * test/bc-host.py が確かめる。
 * 各関数は scale レジスタを保存・復元し、
 * 結果の scale は呼び出し時の scale になる。
 * 内部では余分な桁 (guard) を持って計算し、
 * 最後に切り捨てる。 */
/* BC_LIBRARY_BEGIN */
static char *bc_library =
    "/* bc.library -- bc -l math library\n"
    " *\n"
    " * POSIX bc -l functions s/c/a/l/e, written in\n"
    " * bc itself from textbook series expansions.\n"
    " * j (Bessel) is not included in stage 1;\n"
    " * see man bc.  Each function saves and restores\n"
    " * the scale register, computes with guard\n"
    " * digits, and returns a value whose scale is\n"
    " * the scale at call time.  This file is the\n"
    " * canonical copy; the bc command embeds the\n"
    " * same text so -l works without the file.\n"
    " * It may also be installed as\n"
    " * /usr/share/bc.library and loaded by hand.\n"
    " */\n"
    "\n"
    "define e(x) {\n"
    "    auto o, t, a, b, n, q\n"
    "    o = scale\n"
    "    t = o + 15\n"
    "    if (t > 100000) t = 100000\n"
    "    scale = t\n"
    "    if (x < 0) {\n"
    "        a = e(-x)\n"
    "        scale = o\n"
    "        return (1 / a)\n"
    "    }\n"
    "    q = 1 / 10 ^ (o + 12)\n"
    "    a = 1\n"
    "    b = 1\n"
    "    n = 1\n"
    "    while (1) {\n"
    "        b = b * x / n\n"
    "        a = a + b\n"
    "        n = n + 1\n"
    "        if (b < q || b == 0) break\n"
    "    }\n"
    "    scale = o\n"
    "    return (a / 1)\n"
    "}\n"
    "\n"
    "define l(x) {\n"
    "    auto o, t, v, n, z, a, b, c, d, f, g, q\n"
    "    if (x <= 0) {\n"
    "        \"l: argument must be positive\\n\"\n"
    "        return (1 / 0)\n"
    "    }\n"
    "    o = scale\n"
    "    t = o + 25\n"
    "    if (t > 100000) t = 100000\n"
    "    scale = t\n"
    "    q = 1 / 10 ^ (o + 12)\n"
    "    v = x\n"
    "    n = 0\n"
    "    while (v > 1.5 || v < .66666666666666666666) {\n"
    "        v = sqrt(v)\n"
    "        n = n + 1\n"
    "    }\n"
    "    z = (v - 1) / (v + 1)\n"
    "    a = z\n"
    "    b = z\n"
    "    c = z * z\n"
    "    d = 1\n"
    "    while (1) {\n"
    "        b = b * c\n"
    "        d = d + 2\n"
    "        f = b / d\n"
    "        a = a + f\n"
    "        g = f\n"
    "        if (g < 0) g = -g\n"
    "        if (g < q || f == 0) break\n"
    "    }\n"
    "    a = a * 2\n"
    "    while (n > 0) {\n"
    "        a = a * 2\n"
    "        n = n - 1\n"
    "    }\n"
    "    scale = o\n"
    "    return (a / 1)\n"
    "}\n"
    "\n"
    "define a(x) {\n"
    "    auto o, t, v, n, a, b, c, d, f, g, h, q\n"
    "    o = scale\n"
    "    t = o + 20\n"
    "    if (t > 100000) t = 100000\n"
    "    scale = t\n"
    "    q = 1 / 10 ^ (o + 12)\n"
    "    v = x\n"
    "    n = 0\n"
    "    while (v > .2 || v < -.2) {\n"
    "        v = v / (1 + sqrt(1 + v * v))\n"
    "        n = n + 1\n"
    "    }\n"
    "    a = v\n"
    "    b = v\n"
    "    c = v * v\n"
    "    d = 1\n"
    "    g = -1\n"
    "    while (1) {\n"
    "        b = b * c\n"
    "        d = d + 2\n"
    "        f = b / d\n"
    "        a = a + g * f\n"
    "        h = f\n"
    "        if (h < 0) h = -h\n"
    "        if (h < q || f == 0) break\n"
    "        g = -g\n"
    "    }\n"
    "    while (n > 0) {\n"
    "        a = a * 2\n"
    "        n = n - 1\n"
    "    }\n"
    "    scale = o\n"
    "    return (a / 1)\n"
    "}\n"
    "\n"
    "define s(x) {\n"
    "    auto o, t, p, v, k, r, a, b, c, n, f, g, q\n"
    "    if (length(x) + scale + 20 > 100000) {\n"
    "        \"s: argument too large\\n\"\n"
    "        return (1 / 0)\n"
    "    }\n"
    "    o = scale\n"
    "    t = o + 20 + length(x)\n"
    "    scale = t\n"
    "    q = 1 / 10 ^ (o + 12)\n"
    "    p = 4 * a(1)\n"
    "    v = x\n"
    "    scale = 0\n"
    "    k = v / (2 * p)\n"
    "    scale = t\n"
    "    r = v - k * 2 * p\n"
    "    if (r > p) r = r - 2 * p\n"
    "    if (r < -p) r = r + 2 * p\n"
    "    a = r\n"
    "    b = r\n"
    "    c = r * r\n"
    "    n = 1\n"
    "    g = -1\n"
    "    while (1) {\n"
    "        b = b * c / ((n + 1) * (n + 2))\n"
    "        n = n + 2\n"
    "        a = a + g * b\n"
    "        f = b\n"
    "        if (f < 0) f = -f\n"
    "        if (f < q || b == 0) break\n"
    "        g = -g\n"
    "    }\n"
    "    scale = o\n"
    "    return (a / 1)\n"
    "}\n"
    "\n"
    "define c(x) {\n"
    "    auto o, t, p, v, k, r, a, b, c, n, f, g, q\n"
    "    if (length(x) + scale + 20 > 100000) {\n"
    "        \"c: argument too large\\n\"\n"
    "        return (1 / 0)\n"
    "    }\n"
    "    o = scale\n"
    "    t = o + 20 + length(x)\n"
    "    scale = t\n"
    "    q = 1 / 10 ^ (o + 12)\n"
    "    p = 4 * a(1)\n"
    "    v = x\n"
    "    scale = 0\n"
    "    k = v / (2 * p)\n"
    "    scale = t\n"
    "    r = v - k * 2 * p\n"
    "    if (r > p) r = r - 2 * p\n"
    "    if (r < -p) r = r + 2 * p\n"
    "    a = 1\n"
    "    b = 1\n"
    "    c = r * r\n"
    "    n = 0\n"
    "    g = -1\n"
    "    while (1) {\n"
    "        b = b * c / ((n + 1) * (n + 2))\n"
    "        n = n + 2\n"
    "        a = a + g * b\n"
    "        f = b\n"
    "        if (f < 0) f = -f\n"
    "        if (f < q || b == 0) break\n"
    "        g = -g\n"
    "    }\n"
    "    scale = o\n"
    "    return (a / 1)\n"
    "}\n";
/* BC_LIBRARY_END */

/* ---- 入力源の実行 ----
 * 最上位の文は1つずつ解析してすぐ実行する。
 * エラー時の扱い (自前判断。dc と揃える):
 * 標準入力では行の残りを読み飛ばして続け、
 * ファイルと -e とライブラリではその入力を
 * 中止して次の入力へ進む。終了状態は
 * status に残る。quit は全体を止める。 */

static void
recover_stdin(void)
{
    int c;
    parse_failed = 0;
    if (tok.kind == TOK_NEWLINE) {
        advance();
        return;
    }
    if (tok.kind == TOK_EOF && src_at_eof)
        return;
    free(tok.text);
    tok.text = NULL;
    tok_valid = 0;
    for (;;) {
        c = src_getc();
        if (c < 0 || c == '\n')
            break;
    }
    next_token();
}

static void
run_source(char *text, int is_stdin, char *name)
{
    src.text = text;
    src.pos = 0;
    src.len = text != NULL ? (int)strlen(text) : 0;
    src.is_stdin = is_stdin;
    src.name = name;
    src.line = 1;
    src.pushback = 0;
    src.has_pushback = 0;
    src_at_eof = 0;
    tok.text = NULL;
    tok_valid = 0;
    parse_failed = 0;
    next_token();
    for (;;) {
        if (quit_flag)
            break;
        if (parse_failed) {
            if (is_stdin && !src_at_eof) {
                recover_stdin();
                continue;
            }
            break;
        }
        skip_separators();
        if (parse_failed)
            continue;
        if (tok.kind == TOK_EOF)
            break;
        node_count = 0;
        parse_depth = 0;
        parse_loop_depth = 0;
        parse_in_function = 0;
        if (is_keyword(KW_DEFINE)) {
            struct func *f;
            f = parse_define();
            if (f != NULL &&
                !is_separator() &&
                tok.kind != TOK_EOF) {
                parse_fail(tok.line,
                    "expected separator");
            }
            if (parse_failed || f == NULL) {
                if (f != NULL)
                    free_func(f);
                if (is_stdin && !src_at_eof) {
                    recover_stdin();
                    continue;
                }
                break;
            }
            register_func(f);
            continue;
        }
        {
            struct node *stmt;
            int flow;
            stmt = parse_statement();
            if (stmt != NULL &&
                !is_separator() &&
                tok.kind != TOK_EOF) {
                parse_fail(tok.line,
                    "expected separator");
            }
            if (parse_failed || stmt == NULL) {
                free_node(stmt);
                if (is_stdin && !src_at_eof) {
                    recover_stdin();
                    continue;
                }
                break;
            }
            flow = exec_node(stmt);
            free_node(stmt);
            if (flow == FLOW_QUIT)
                break;
            if (flow != FLOW_NORMAL) {
                if (is_stdin && !src_at_eof) {
                    recover_stdin();
                    continue;
                }
                break;
            }
        }
    }
    free(tok.text);
    tok.text = NULL;
    tok_valid = 0;
}

static char *
read_file(char *path)
{
    FILE *fp;
    char *buf;
    int len;
    int cap;
    int c;
    fp = fopen(path, "rb");
    if (fp == NULL)
        return NULL;
    cap = 4096;
    len = 0;
    buf = xmalloc((size_t)cap);
    while ((c = fgetc(fp)) >= 0) {
        if (len + 2 >= cap) {
            cap = cap * 2;
            buf = xrealloc(buf, (size_t)cap);
        }
        buf[len++] = (char)c;
    }
    fclose(fp);
    buf[len] = 0;
    return buf;
}

static void
usage(void)
{
    fprintf(stderr,
        "usage: %s [-l] [-e expression] "
        "[file ...]\n", prog);
    exit(1);
}

#define ITEM_EXPR 0
#define ITEM_FILE 1
#define ITEM_STDIN 2

struct item {
    int kind;
    char *text;
};

int
main(int argc, char **argv)
{
    struct item *items;
    int nitems;
    int cap;
    int i;
    int have_file;
    int have_stdin;
    int have_expr;
    int use_library;
    int end_options;
    prog = argc > 0 ? argv[0] : "bc";
    status = 0;
    quit_flag = 0;
    ibase_reg = 10;
    obase_reg = 10;
    scale_reg = 0;
    value_init(&last_value);
    value_set_long(&last_value, 0);
    value_init(&return_value);
    value_set_long(&return_value, 0);
    items = NULL;
    nitems = 0;
    cap = 0;
    have_file = 0;
    have_stdin = 0;
    have_expr = 0;
    use_library = 0;
    end_options = 0;
    for (i = 1; i < argc; i++) {
        struct item it;
        it.kind = ITEM_FILE;
        it.text = NULL;
        if (!end_options &&
            strcmp(argv[i], "--") == 0) {
            end_options = 1;
            continue;
        }
        if (!end_options &&
            strcmp(argv[i], "-l") == 0) {
            use_library = 1;
            continue;
        }
        if (!end_options &&
            strcmp(argv[i], "-e") == 0) {
            if (i + 1 >= argc)
                usage();
            it.kind = ITEM_EXPR;
            it.text = argv[++i];
            have_expr = 1;
        } else if (!end_options &&
            (strcmp(argv[i], "-h") == 0 ||
             strcmp(argv[i], "--help") == 0)) {
            printf(
                "usage: %s [-l] [-e expression] "
                "[file ...]\n", prog);
            return 0;
        } else if (!end_options &&
            argv[i][0] == '-' && argv[i][1] != 0 &&
            strcmp(argv[i], "-") != 0) {
            usage();
        } else if (strcmp(argv[i], "-") == 0) {
            it.kind = ITEM_STDIN;
            have_stdin = 1;
        } else {
            it.kind = ITEM_FILE;
            it.text = argv[i];
            have_file = 1;
        }
        if (nitems >= cap) {
            cap = cap > 0 ? cap * 2 : 8;
            items = xrealloc(items,
                sizeof(struct item) * (size_t)cap);
        }
        items[nitems].kind = it.kind;
        items[nitems].text = it.text;
        nitems++;
    }
    if (use_library) {
        /* POSIX -l: scale の既定値は20 */
        scale_reg = 20;
        run_source(bc_library, 0, "<library>");
    }
    if (nitems == 0) {
        if (!quit_flag)
            run_source(NULL, 1, "<stdin>");
        return status;
    }
    for (i = 0; i < nitems && !quit_flag; i++) {
        if (items[i].kind == ITEM_EXPR) {
            run_source(items[i].text, 0,
                "<expression>");
        } else if (items[i].kind == ITEM_STDIN) {
            run_source(NULL, 1, "<stdin>");
        } else {
            char *text;
            text = read_file(items[i].text);
            if (text == NULL) {
                fprintf(stderr, "%s: %s: "
                    "cannot open\n",
                    prog, items[i].text);
                status = 1;
                continue;
            }
            run_source(text, 0, items[i].text);
            free(text);
        }
    }
    /* ファイルの後は標準入力へ続く (POSIX)。
     * -e だけの場合は続かない (拡張、dc と
     * 揃える)。 */
    if (have_file && !have_stdin && !have_expr &&
        !quit_flag)
        run_source(NULL, 1, "<stdin>");
    free(items);
    return status;
}
