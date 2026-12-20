/* dc.c -- 逆ポーランド式の多倍長電卓 (自作、段0)
 *
 * 主成果物は libc の核 (bignum.h / decnum.h、
 * man bignum / decnum) で、このコマンドは核の
 * 利用者であり副産物。薄く保ち、厚い機能は
 * 自作で追いかけない。bc は段1で、同じ
 * 10進小数層の利用者として足す。
 *
 * 名前は素の dc を使う。名前の約束 (素の名前=
 * 本物の移植) の例外で、理由は言語互換で
 * 相互運用できる自作であること。fgrep、gzip、
 * diff、patch、tar の前例に倣う。
 *
 * 参照仕様: 演算の scale 規則は POSIX bc
 * ユーティリティ仕様 Operations (decnum.h)。
 * dc 自体は POSIX に無く、コマンドの範囲は
 * BSD 系 dc の man の基本範囲を参照した。
 * クリーンルームで自作し、既存 dc の実装
 * ソースは参照していない。シェルコマンド実行
 * (!) は入れない。割り切りと上限は man dc。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <decnum.h>

/* 暴走計算への上限 (自前判断。man dc) */
#define DC_MAX_DIGITS 1000000
#define DC_MAX_SCALE 100000
#define DC_MAX_STACK 10000
#define DC_MAX_DEPTH 1000
#define DC_MAX_ARRAY 10000
#define DC_MAX_EXPONENT 1000000

#define VAL_NUMBER 0
#define VAL_STRING 1

struct value {
    int kind;
    struct decnum num;
    char *str;
};

struct reglevel {
    struct value val;
    struct value *array;
    int array_len;
    int array_cap;
};

struct reg {
    struct reglevel *levels;
    int depth;
    int cap;
};

struct source {
    char *text;
    int pos;
    int len;
    int is_stdin;
    int unread[4];
    int nunread;
};

static char *prog;
static int status;
static int done;
static int ibase_reg;
static int obase_reg;
static int scale_reg;
static struct value *stack;
static int stack_depth;
static int stack_cap;
static struct reg regs[256];
static struct source *sources;
static int source_depth;
static int source_cap;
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

static int
error(char *msg)
{
    fprintf(stderr, "%s: %s\n", prog, msg);
    status = 1;
    return 1;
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

static void
value_init(struct value *v)
{
    v->kind = VAL_NUMBER;
    dec_init(&v->num, NULL, 0, 0);
    v->str = NULL;
}

static void
value_clear(struct value *v)
{
    free(v->num.v.limb);
    free(v->str);
    value_init(v);
}

/* dst は初期化済みで空であること。
 * src は空になる。 */
static void
value_move(struct value *dst, struct value *src)
{
    dst->kind = src->kind;
    dst->num.v.sign = src->num.v.sign;
    dst->num.v.len = src->num.v.len;
    dst->num.v.cap = src->num.v.cap;
    dst->num.v.limb = src->num.v.limb;
    dst->num.scale = src->num.scale;
    dst->str = src->str;
    value_init(src);
}

static void
value_alloc_number(struct value *v, int cap)
{
    if (cap < 16)
        cap = 16;
    v->kind = VAL_NUMBER;
    dec_init(&v->num,
        xmalloc(sizeof(uint32_t) * (size_t)cap),
        cap, 0);
    v->str = NULL;
}

static void
value_grow_number(struct value *v, int cap)
{
    if (cap <= v->num.v.cap)
        return;
    v->num.v.limb = xrealloc(v->num.v.limb,
        sizeof(uint32_t) * (size_t)cap);
    v->num.v.cap = cap;
}

static void
value_copy(struct value *dst, struct value *src)
{
    value_init(dst);
    dst->kind = src->kind;
    if (src->kind == VAL_STRING) {
        dst->str = xstrdup(src->str);
    } else {
        value_alloc_number(dst, src->num.v.len + 4);
        dec_copy(&dst->num, &src->num, NULL);
    }
}

static void
value_set_long(struct value *v, long n)
{
    value_init(v);
    value_alloc_number(v, 16);
    dec_set_long(&v->num, n, NULL);
}

static void
value_set_string(struct value *v, char *s)
{
    value_init(v);
    v->kind = VAL_STRING;
    v->str = xstrdup(s);
}

/* v の所有権をスタックへ移す */
static int
push_move(struct value *v)
{
    if (stack_depth >= DC_MAX_STACK) {
        value_clear(v);
        return error("stack too deep");
    }
    if (stack_depth >= stack_cap) {
        stack_cap = stack_cap > 0
            ? stack_cap * 2 : 64;
        stack = xrealloc(stack,
            sizeof(struct value) *
            (size_t)stack_cap);
    }
    value_init(&stack[stack_depth]);
    value_move(&stack[stack_depth], v);
    stack_depth++;
    return 0;
}

static int
push_long(long n)
{
    struct value v;
    value_set_long(&v, n);
    return push_move(&v);
}

/* 成功で0。out へ所有権を移す */
static int
pop_move(struct value *out)
{
    if (stack_depth <= 0)
        return error("stack empty");
    stack_depth--;
    value_init(out);
    value_move(out, &stack[stack_depth]);
    return 0;
}

/* 入力源のスタック。text の所有権を移す。
 * is_stdin の場合は text は NULL。 */
static int
push_source(char *text, int is_stdin)
{
    struct source *src;
    if (source_depth >= DC_MAX_DEPTH) {
        free(text);
        return error("recursion too deep");
    }
    if (source_depth >= source_cap) {
        source_cap = source_cap > 0
            ? source_cap * 2 : 16;
        sources = xrealloc(sources,
            sizeof(struct source) *
            (size_t)source_cap);
    }
    src = &sources[source_depth++];
    src->text = text;
    src->pos = 0;
    src->len = text != NULL ? (int)strlen(text) : 0;
    src->is_stdin = is_stdin;
    src->nunread = 0;
    return 0;
}

static void
pop_source(void)
{
    if (source_depth <= 0)
        return;
    source_depth--;
    free(sources[source_depth].text);
    sources[source_depth].text = NULL;
}

static int
get_char(void)
{
    struct source *src;
    if (source_depth <= 0)
        return -1;
    src = &sources[source_depth - 1];
    if (src->nunread > 0)
        return src->unread[--src->nunread];
    if (src->is_stdin)
        return getchar();
    if (src->pos >= src->len)
        return -1;
    return (unsigned char)src->text[src->pos++];
}

static void
unread_char(int c)
{
    struct source *src;
    if (source_depth <= 0)
        return;
    src = &sources[source_depth - 1];
    if (src->nunread < 4)
        src->unread[src->nunread++] = c;
}

static int
peek_char(void)
{
    int c;
    c = get_char();
    unread_char(c);
    return c;
}

static void
skip_line(void)
{
    int c;
    for (;;) {
        c = get_char();
        if (c < 0 || c == '\n') {
            if (c == '\n')
                unread_char(c);
            return;
        }
    }
}

static struct reglevel *
reg_top(int name)
{
    struct reg *r;
    r = &regs[name & 255];
    if (r->depth == 0) {
        r->cap = 4;
        r->levels = xmalloc(
            sizeof(struct reglevel) * 4);
        r->depth = 1;
        value_set_long(&r->levels->val, 0);
        r->levels[0].array = NULL;
        r->levels[0].array_len = 0;
        r->levels[0].array_cap = 0;
    }
    return r->levels + (r->depth - 1);
}

static void
reglevel_clear(struct reglevel *lv)
{
    int i;
    value_clear(&lv->val);
    for (i = 0; i < lv->array_len; i++)
        value_clear(lv->array + i);
    free(lv->array);
    lv->array = NULL;
    lv->array_len = 0;
    lv->array_cap = 0;
}

/* 次の1文字をレジスタ名として読む。
 * 空白も名前になりうる。失敗で -1。 */
static int
read_register(void)
{
    int c;
    c = get_char();
    if (c < 0) {
        error("register name expected");
        return -1;
    }
    return c & 255;
}

/* 値を実行する。文字列ならマクロとして
 * 入力源へ積み、数ならスタックへ戻す。
 * v の所有権を取る。 */
static int
execute_value(struct value *v)
{
    if (v->kind == VAL_STRING) {
        char *text;
        text = v->str;
        v->str = NULL;
        value_clear(v);
        return push_source(text, 0);
    }
    return push_move(v);
}

static int
execute_register(int name)
{
    struct value v;
    value_copy(&v, &reg_top(name)->val);
    return execute_value(&v);
}

static void
print_number(struct decnum *num)
{
    char *buf;
    int cap;
    int need;
    int r;
    int tries;
    cap = (bn_digits10(&num->v) + num->scale + 2) *
        4 + 16;
    buf = xmalloc((size_t)cap);
    ensure_work(cap + num->v.len * 2 + 64);
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        r = dec_format(num, buf, cap, obase_reg,
            work, work_cap, &need);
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

static void
print_value(struct value *v, int newline)
{
    if (v->kind == VAL_STRING)
        fputs(v->str, stdout);
    else
        print_number(&v->num);
    if (newline)
        putchar('\n');
    fflush(stdout);
}

/* 結果の大きさの上限確認 */
static int
check_result(struct value *v)
{
    if (bn_digits10(&v->num.v) > DC_MAX_DIGITS ||
        v->num.scale > DC_MAX_SCALE) {
        value_clear(v);
        return error("result too large");
    }
    return 0;
}

/* 10進小数層の演算を、容量不足で伸ばしながら
 * 再試行する。op は演算子の文字。 */
static int
apply_binary(int op, struct value *dst,
    struct value *a, struct value *b)
{
    int tries;
    int r;
    int need;
    value_init(dst);
    value_alloc_number(dst,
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
            return error("result too large");
        }
        value_grow_number(dst, need + 16);
        ensure_work(need + 16);
    }
    if (r == BN_DIV_ZERO) {
        value_clear(dst);
        return error(op == '%'
            ? "remainder by zero"
            : "divide by zero");
    }
    if (r != BN_OK) {
        value_clear(dst);
        return error("arithmetic error");
    }
    return check_result(dst);
}

/* 二項演算。スタックの上から b、次が a で
 * a op b を計算する。 */
static int
do_binary(int op)
{
    struct value a;
    struct value b;
    struct value dst;
    int r;
    if (pop_move(&b) != 0)
        return 1;
    if (pop_move(&a) != 0) {
        value_clear(&b);
        return 1;
    }
    if (a.kind != VAL_NUMBER ||
        b.kind != VAL_NUMBER) {
        value_clear(&a);
        value_clear(&b);
        return error("number expected");
    }
    if (op == '~') {
        struct value q;
        struct value rem;
        int tries;
        int need;
        value_init(&q);
        value_init(&rem);
        value_alloc_number(&q,
            a.num.v.len + scale_reg / 9 + 16);
        value_alloc_number(&rem,
            a.num.v.len + scale_reg / 9 + 16);
        ensure_work(a.num.v.len + b.num.v.len +
            scale_reg / 9 + 256);
        r = BN_CAPACITY;
        for (tries = 0; tries < 20; tries++) {
            need = 0;
            r = dec_divmod(&q.num, &rem.num,
                &a.num, &b.num, scale_reg,
                work, work_cap, &need);
            if (r != BN_CAPACITY)
                break;
            if (need > 4000000)
                break;
            value_grow_number(&q, need + 16);
            value_grow_number(&rem, need + 16);
            ensure_work(need + 16);
        }
        value_clear(&a);
        value_clear(&b);
        if (r == BN_DIV_ZERO) {
            value_clear(&q);
            value_clear(&rem);
            return error("divide by zero");
        }
        if (r != BN_OK) {
            value_clear(&q);
            value_clear(&rem);
            return error("result too large");
        }
        if (check_result(&q) != 0) {
            value_clear(&rem);
            return 1;
        }
        if (check_result(&rem) != 0)
            return 1;
        if (push_move(&q) != 0) {
            value_clear(&rem);
            return 1;
        }
        return push_move(&rem);
    }
    r = apply_binary(op, &dst, &a, &b);
    value_clear(&a);
    value_clear(&b);
    if (r != 0)
        return 1;
    return push_move(&dst);
}

static int
do_pow(void)
{
    struct value a;
    struct value b;
    struct value dst;
    long exp;
    long eabs;
    int tries;
    int r;
    int need;
    if (pop_move(&b) != 0)
        return 1;
    if (pop_move(&a) != 0) {
        value_clear(&b);
        return 1;
    }
    if (a.kind != VAL_NUMBER ||
        b.kind != VAL_NUMBER) {
        value_clear(&a);
        value_clear(&b);
        return error("number expected");
    }
    ensure_work(b.num.v.len + 64);
    /* 指数の小数部は切り捨てる (BSD dc の man) */
    r = dec_to_long(&b.num, &exp, work, work_cap,
        &need);
    if (r != BN_OK ||
        exp > DC_MAX_EXPONENT ||
        exp < -DC_MAX_EXPONENT) {
        value_clear(&a);
        value_clear(&b);
        return error("exponent too large");
    }
    eabs = exp < 0 ? -exp : exp;
    if (eabs > 0 && a.num.v.len > 1 &&
        eabs > DC_MAX_DIGITS /
            bn_digits10(&a.num.v)) {
        value_clear(&a);
        value_clear(&b);
        return error("result too large");
    }
    value_init(&dst);
    value_alloc_number(&dst, 64);
    ensure_work(1024);
    r = BN_CAPACITY;
    for (tries = 0; tries < 30; tries++) {
        need = 0;
        r = dec_pow(&dst.num, &a.num, exp,
            scale_reg, work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow_number(&dst, need + 16);
        ensure_work(need + 16);
    }
    value_clear(&a);
    value_clear(&b);
    if (r == BN_DIV_ZERO) {
        value_clear(&dst);
        return error("divide by zero");
    }
    if (r != BN_OK) {
        value_clear(&dst);
        return error("result too large");
    }
    if (check_result(&dst) != 0)
        return 1;
    return push_move(&dst);
}

static int
do_sqrt(void)
{
    struct value a;
    struct value dst;
    int tries;
    int r;
    int need;
    if (pop_move(&a) != 0)
        return 1;
    if (a.kind != VAL_NUMBER) {
        value_clear(&a);
        return error("number expected");
    }
    value_init(&dst);
    value_alloc_number(&dst,
        a.num.v.len + scale_reg / 9 + 16);
    ensure_work(a.num.v.len + scale_reg / 9 + 256);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        r = dec_sqrt(&dst.num, &a.num, scale_reg,
            work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow_number(&dst, need + 16);
        ensure_work(need + 16);
    }
    value_clear(&a);
    if (r == BN_NEGATIVE) {
        value_clear(&dst);
        return error(
            "square root of negative number");
    }
    if (r != BN_OK) {
        value_clear(&dst);
        return error("result too large");
    }
    if (check_result(&dst) != 0)
        return 1;
    return push_move(&dst);
}

/* 条件実行。最初に取り出した値 (スタックの
 * 最上位) と次の値を比べる (BSD dc の man:
 * 0 1>a は実行し、1 0>a は実行しない)。
 * rel は '>' '<' '=' か、否定形では
 * 'G' (!>) 'L' (!<) 'N' (!=) を渡す。
 * >xe y の else 形も受ける。 */
static int
do_compare(int rel)
{
    struct value a;
    struct value b;
    int name;
    int else_name;
    int c;
    int truth;
    int cmp;
    name = read_register();
    if (name < 0)
        return 1;
    else_name = -1;
    c = get_char();
    if (c == 'e') {
        c = get_char();
        if (c < 0) {
            unread_char('e');
        } else {
            else_name = c & 255;
        }
    } else {
        unread_char(c);
    }
    if (pop_move(&b) != 0)
        return 1;
    if (pop_move(&a) != 0) {
        value_clear(&b);
        return 1;
    }
    if (a.kind != VAL_NUMBER ||
        b.kind != VAL_NUMBER) {
        value_clear(&a);
        value_clear(&b);
        return error("number expected");
    }
    cmp = dec_cmp(&b.num, &a.num);
    value_clear(&a);
    value_clear(&b);
    if (rel == '>')
        truth = cmp > 0;
    else if (rel == '<')
        truth = cmp < 0;
    else if (rel == '=')
        truth = cmp == 0;
    else if (rel == 'G')
        truth = cmp <= 0;
    else if (rel == 'L')
        truth = cmp >= 0;
    else
        truth = cmp != 0;
    if (truth)
        return execute_register(name);
    if (else_name >= 0)
        return execute_register(else_name);
    return 0;
}

static int
do_register(int op)
{
    struct value v;
    struct reg *r;
    struct reglevel *top;
    int name;
    name = read_register();
    if (name < 0)
        return 1;
    r = &regs[name];
    top = reg_top(name);
    if (op == 'l') {
        value_copy(&v, &top->val);
        return push_move(&v);
    }
    if (op == 'L') {
        if (r->depth <= 1)
            return error(
                "stack register is empty");
        value_init(&v);
        value_move(&v, &top->val);
        reglevel_clear(top);
        r->depth--;
        return push_move(&v);
    }
    if (pop_move(&v) != 0)
        return 1;
    if (op == 's') {
        value_clear(&top->val);
        value_move(&top->val, &v);
        return 0;
    }
    /* S: レジスタのスタックへ積む */
    if (r->depth >= DC_MAX_STACK) {
        value_clear(&v);
        return error("stack too deep");
    }
    if (r->depth >= r->cap) {
        r->cap = r->cap * 2;
        r->levels = xrealloc(r->levels,
            sizeof(struct reglevel) *
            (size_t)r->cap);
    }
    top = r->levels + r->depth;
    r->depth++;
    value_init(&top->val);
    value_move(&top->val, &v);
    top->array = NULL;
    top->array_len = 0;
    top->array_cap = 0;
    return 0;
}

static int
pop_index(long *out)
{
    struct value v;
    int need;
    int r;
    if (pop_move(&v) != 0)
        return 1;
    if (v.kind != VAL_NUMBER) {
        value_clear(&v);
        return error("number expected");
    }
    ensure_work(v.num.v.len + 64);
    r = dec_to_long(&v.num, out, work, work_cap,
        &need);
    value_clear(&v);
    if (r != BN_OK || *out < 0 ||
        *out > DC_MAX_ARRAY)
        return error("array index out of range");
    return 0;
}

static int
do_array(int op)
{
    struct reglevel *top;
    struct value v;
    long index;
    int name;
    int i;
    name = read_register();
    if (name < 0)
        return 1;
    top = reg_top(name);
    if (pop_index(&index) != 0)
        return 1;
    if (op == ';') {
        if (index < top->array_len)
            value_copy(&v, top->array + index);
        else
            value_set_long(&v, 0);
        return push_move(&v);
    }
    if (pop_move(&v) != 0)
        return 1;
    if (index >= top->array_cap) {
        int cap;
        cap = top->array_cap > 0
            ? top->array_cap : 16;
        while (cap <= index)
            cap = cap * 2;
        top->array = xrealloc(top->array,
            sizeof(struct value) * (size_t)cap);
        top->array_cap = cap;
    }
    for (i = top->array_len; i <= index; i++)
        value_set_long(top->array + i, 0);
    if (index >= top->array_len)
        top->array_len = (int)index + 1;
    value_clear(top->array + index);
    value_move(top->array + index, &v);
    return 0;
}

static int
do_param(int op)
{
    struct value v;
    long n;
    int need;
    int r;
    if (pop_move(&v) != 0)
        return 1;
    if (v.kind != VAL_NUMBER) {
        value_clear(&v);
        return error("number expected");
    }
    ensure_work(v.num.v.len + 64);
    r = dec_to_long(&v.num, &n, work, work_cap,
        &need);
    value_clear(&v);
    if (r != BN_OK)
        return error("value out of range");
    if (op == 'i') {
        if (n < 2 || n > 16)
            return error(
                "input base must be between 2 and 16");
        ibase_reg = (int)n;
    } else if (op == 'o') {
        if (n < 2 || n > 99)
            return error(
                "output base must be between 2 and 99");
        obase_reg = (int)n;
    } else {
        if (n < 0 || n > DC_MAX_SCALE)
            return error("scale out of range");
        scale_reg = (int)n;
    }
    return 0;
}

static int
is_digit_char(int c)
{
    return (c >= '0' && c <= '9') ||
        (c >= 'A' && c <= 'F');
}

/* 数を読む。first は最初の文字 (_ か数字か .)。
 * トークンを集めて dec_parse へ渡す。 */
static int
do_number(int first)
{
    char *tok;
    int len;
    int cap;
    int c;
    int seen_dot;
    struct value v;
    int tries;
    int r;
    int need;
    int used;
    cap = 64;
    len = 0;
    tok = xmalloc((size_t)cap);
    seen_dot = 0;
    c = first;
    for (;;) {
        if (len + 2 >= cap) {
            cap = cap * 2;
            tok = xrealloc(tok, (size_t)cap);
        }
        tok[len++] = (char)c;
        if (c == '.')
            seen_dot = 1;
        if (len > DC_MAX_DIGITS + 2) {
            free(tok);
            return error("number too long");
        }
        c = get_char();
        if (is_digit_char(c))
            continue;
        if (c == '.' && !seen_dot)
            continue;
        unread_char(c);
        break;
    }
    tok[len] = 0;
    value_init(&v);
    value_alloc_number(&v, len / 4 + 16);
    ensure_work(len + 256);
    r = BN_CAPACITY;
    for (tries = 0; tries < 20; tries++) {
        need = 0;
        used = 0;
        r = dec_parse(&v.num, tok, ibase_reg,
            &used, work, work_cap, &need);
        if (r != BN_CAPACITY)
            break;
        if (need > 4000000)
            break;
        value_grow_number(&v, need + 16);
        ensure_work(need + 16);
    }
    free(tok);
    if (r != BN_OK) {
        value_clear(&v);
        return error("bad number");
    }
    if (check_result(&v) != 0)
        return 1;
    return push_move(&v);
}

/* [ ... ] 文字列を読む。括弧は釣り合いを取り、
 * バックスラッシュは次の文字をそのまま入れる。 */
static int
do_string(void)
{
    char *buf;
    int len;
    int cap;
    int depth;
    int c;
    struct value v;
    cap = 64;
    len = 0;
    depth = 1;
    buf = xmalloc((size_t)cap);
    for (;;) {
        c = get_char();
        if (c < 0) {
            free(buf);
            return error("unterminated string");
        }
        if (c == '\\') {
            c = get_char();
            if (c < 0) {
                free(buf);
                return error("unterminated string");
            }
        } else if (c == '[') {
            depth++;
        } else if (c == ']') {
            depth--;
            if (depth == 0)
                break;
        }
        if (len + 2 >= cap) {
            cap = cap * 2;
            buf = xrealloc(buf, (size_t)cap);
        }
        buf[len++] = (char)c;
        if (len > DC_MAX_DIGITS) {
            free(buf);
            return error("string too long");
        }
    }
    buf[len] = 0;
    value_init(&v);
    v.kind = VAL_STRING;
    v.str = buf;
    return push_move(&v);
}

static int
do_print_pop(int op)
{
    struct value v;
    if (pop_move(&v) != 0)
        return 1;
    if (op == 'n') {
        print_value(&v, 0);
        value_clear(&v);
        return 0;
    }
    /* P: 文字列はそのまま、数は256進の
     * バイト列として出す (BSD dc の man) */
    if (v.kind == VAL_STRING) {
        fputs(v.str, stdout);
        fflush(stdout);
        value_clear(&v);
        return 0;
    }
    {
        struct value t;
        unsigned char *bytes;
        int n;
        int cap;
        int i;
        value_init(&t);
        value_alloc_number(&t, v.num.v.len + 4);
        ensure_work(v.num.v.len + 64);
        dec_rescale(&t.num, &v.num, 0, work,
            work_cap, NULL);
        if (t.num.v.sign < 0)
            t.num.v.sign = 1;
        cap = bn_digits10(&t.num.v) + 2;
        bytes = xmalloc((size_t)cap);
        n = 0;
        while (t.num.v.len > 0) {
            long rem;
            bn_divmod_small(&t.num.v, &t.num.v,
                256, &rem, NULL);
            bytes[n++] = (unsigned char)rem;
        }
        for (i = n - 1; i >= 0; i--)
            putchar(bytes[i]);
        fflush(stdout);
        free(bytes);
        value_clear(&t);
    }
    value_clear(&v);
    return 0;
}

/* a: 数は整数部 mod 256 の1文字文字列へ、
 * 文字列は先頭の1文字へ (BSD dc の man) */
static int
do_ascii(void)
{
    struct value v;
    struct value dst;
    char buf[2];
    if (pop_move(&v) != 0)
        return 1;
    buf[0] = 0;
    buf[1] = 0;
    if (v.kind == VAL_STRING) {
        buf[0] = v.str[0];
    } else {
        struct value t;
        long rem;
        value_init(&t);
        value_alloc_number(&t, v.num.v.len + 4);
        ensure_work(v.num.v.len + 64);
        dec_rescale(&t.num, &v.num, 0, work,
            work_cap, NULL);
        bn_divmod_small(NULL, &t.num.v, 256,
            &rem, NULL);
        if (rem < 0)
            rem = -rem;
        buf[0] = (char)rem;
        value_clear(&t);
    }
    value_clear(&v);
    value_set_string(&dst, buf);
    return push_move(&dst);
}

static int
do_quit(int op)
{
    long n;
    int i;
    if (op == 'q') {
        n = 2;
    } else {
        struct value v;
        int need;
        int r;
        if (pop_move(&v) != 0)
            return 1;
        if (v.kind != VAL_NUMBER) {
            value_clear(&v);
            return error("number expected");
        }
        ensure_work(v.num.v.len + 64);
        r = dec_to_long(&v.num, &n, work,
            work_cap, &need);
        value_clear(&v);
        if (r != BN_OK || n < 1)
            return error(
                "Q requires a number >= 1");
    }
    if (n >= source_depth) {
        done = 1;
        return 0;
    }
    for (i = 0; i < n; i++)
        pop_source();
    return 0;
}

/* ?: 標準入力から1行読んで実行する */
static int
do_read_line(void)
{
    char *buf;
    int len;
    int cap;
    int c;
    cap = 128;
    len = 0;
    buf = xmalloc((size_t)cap);
    for (;;) {
        if (source_depth > 0 &&
            sources[source_depth - 1].is_stdin)
            c = get_char();
        else
            c = getchar();
        if (c < 0 || c == '\n')
            break;
        if (len + 2 >= cap) {
            cap = cap * 2;
            buf = xrealloc(buf, (size_t)cap);
        }
        buf[len++] = (char)c;
    }
    buf[len] = 0;
    return push_source(buf, 0);
}

static int
do_stack_op(int op)
{
    struct value v;
    int i;
    if (op == 'c') {
        while (stack_depth > 0) {
            stack_depth--;
            value_clear(&stack[stack_depth]);
        }
        return 0;
    }
    if (op == 'd') {
        if (stack_depth <= 0)
            return error("stack empty");
        value_copy(&v, &stack[stack_depth - 1]);
        return push_move(&v);
    }
    if (op == 'r') {
        struct value t;
        if (stack_depth < 2)
            return error("stack empty");
        value_init(&t);
        value_move(&t, &stack[stack_depth - 1]);
        value_move(&stack[stack_depth - 1],
            &stack[stack_depth - 2]);
        value_move(&stack[stack_depth - 2], &t);
        return 0;
    }
    if (op == 'R') {
        if (pop_move(&v) != 0)
            return 1;
        value_clear(&v);
        return 0;
    }
    if (op == 'f') {
        for (i = stack_depth - 1; i >= 0; i--)
            print_value(&stack[i], 1);
        return 0;
    }
    if (op == 'p') {
        if (stack_depth <= 0)
            return error("stack empty");
        print_value(&stack[stack_depth - 1], 1);
        return 0;
    }
    if (op == 'z')
        return push_long(stack_depth);
    /* Z / X */
    if (pop_move(&v) != 0)
        return 1;
    if (op == 'Z') {
        long n;
        n = v.kind == VAL_STRING
            ? (long)strlen(v.str)
            : dec_length(&v.num);
        value_clear(&v);
        return push_long(n);
    }
    {
        long n;
        n = v.kind == VAL_STRING ? 0 : v.num.scale;
        value_clear(&v);
        return push_long(n);
    }
}

/* G / N / ( / { は BSD 系 dc の拡張 */
static int
do_extension(int op)
{
    struct value a;
    struct value b;
    int cmp;
    if (op == 'N') {
        if (pop_move(&a) != 0)
            return 1;
        if (a.kind != VAL_NUMBER) {
            value_clear(&a);
            return error("number expected");
        }
        cmp = a.num.v.len == 0 ? 1 : 0;
        value_clear(&a);
        return push_long(cmp);
    }
    if (pop_move(&b) != 0)
        return 1;
    if (pop_move(&a) != 0) {
        value_clear(&b);
        return 1;
    }
    if (a.kind != VAL_NUMBER ||
        b.kind != VAL_NUMBER) {
        value_clear(&a);
        value_clear(&b);
        return error("number expected");
    }
    cmp = dec_cmp(&b.num, &a.num);
    value_clear(&a);
    value_clear(&b);
    if (op == 'G')
        return push_long(cmp == 0 ? 1 : 0);
    if (op == '(')
        return push_long(cmp < 0 ? 1 : 0);
    return push_long(cmp <= 0 ? 1 : 0);
}

static int
dispatch(int c)
{
    if (c == ' ' || c == '\t' || c == '\n' ||
        c == '\r')
        return 0;
    if (is_digit_char(c))
        return do_number(c);
    if (c == '.') {
        int next;
        next = peek_char();
        if (is_digit_char(next))
            return do_number(c);
        return error("undefined operation");
    }
    if (c == '_') {
        int next;
        next = peek_char();
        if (is_digit_char(next) || next == '.')
            return do_number(c);
        return error("undefined operation");
    }
    if (c == '[')
        return do_string();
    if (c == '#') {
        skip_line();
        return 0;
    }
    if (c == '+' || c == '-' || c == '*' ||
        c == '/' || c == '%' || c == '~')
        return do_binary(c);
    if (c == '^')
        return do_pow();
    if (c == 'v')
        return do_sqrt();
    if (c == '>' || c == '<' || c == '=')
        return do_compare(c);
    if (c == '!') {
        int next;
        next = get_char();
        if (next == '>')
            return do_compare('G');
        if (next == '<')
            return do_compare('L');
        if (next == '=')
            return do_compare('N');
        /* シェルコマンド実行は入れない */
        skip_line();
        return error(
            "shell execution is not supported");
    }
    if (c == 's' || c == 'l' || c == 'S' ||
        c == 'L')
        return do_register(c);
    if (c == ':' || c == ';')
        return do_array(c);
    if (c == 'i' || c == 'o' || c == 'k')
        return do_param(c);
    if (c == 'I')
        return push_long(ibase_reg);
    if (c == 'O')
        return push_long(obase_reg);
    if (c == 'K')
        return push_long(scale_reg);
    if (c == 'c' || c == 'd' || c == 'r' ||
        c == 'R' || c == 'f' || c == 'p' ||
        c == 'z' || c == 'Z' || c == 'X')
        return do_stack_op(c);
    if (c == 'n' || c == 'P')
        return do_print_pop(c);
    if (c == 'a')
        return do_ascii();
    if (c == 'x') {
        struct value v;
        if (pop_move(&v) != 0)
            return 1;
        return execute_value(&v);
    }
    if (c == '?')
        return do_read_line();
    if (c == 'q' || c == 'Q')
        return do_quit(c);
    if (c == 'G' || c == 'N' || c == '(' ||
        c == '{')
        return do_extension(c);
    return error("undefined operation");
}

/* 入力源が尽きるか、エラーで巻き戻すまで実行。
 * エラー時はマクロの入力源を捨て、最上位が
 * 標準入力なら行の残りを読み飛ばして続ける。
 * 最上位が文字列 (-e / ファイル) ならそれを
 * 中止する。終了状態は status に残る。 */
static void
execute(void)
{
    int c;
    int r;
    while (source_depth > 0 && !done) {
        c = get_char();
        if (c < 0) {
            pop_source();
            continue;
        }
        r = dispatch(c);
        if (r != 0) {
            while (source_depth > 1)
                pop_source();
            if (source_depth == 1) {
                if (sources[0].is_stdin)
                    skip_line();
                else
                    pop_source();
            }
            if (source_depth == 0)
                return;
        }
    }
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
        "usage: %s [-e expression] [file ...]\n",
        prog);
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
    prog = argc > 0 ? argv[0] : "dc";
    status = 0;
    done = 0;
    ibase_reg = 10;
    obase_reg = 10;
    scale_reg = 0;
    items = NULL;
    nitems = 0;
    cap = 0;
    have_file = 0;
    have_stdin = 0;
    for (i = 1; i < argc; i++) {
        struct item it;
        if (strcmp(argv[i], "-e") == 0) {
            if (i + 1 >= argc)
                usage();
            it.kind = ITEM_EXPR;
            it.text = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 ||
            strcmp(argv[i], "--help") == 0) {
            printf(
                "usage: %s [-e expression] "
                "[file ...]\n", prog);
            return 0;
        } else if (argv[i][0] == '-' &&
            argv[i][1] != 0 &&
            strcmp(argv[i], "-") != 0) {
            usage();
            it.kind = ITEM_EXPR;
            it.text = NULL;
        } else if (strcmp(argv[i], "-") == 0) {
            it.kind = ITEM_STDIN;
            it.text = NULL;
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
    if (nitems == 0) {
        push_source(NULL, 1);
        execute();
        return status;
    }
    for (i = 0; i < nitems && !done; i++) {
        if (items[i].kind == ITEM_EXPR) {
            push_source(xstrdup(items[i].text), 0);
            execute();
        } else if (items[i].kind == ITEM_STDIN) {
            push_source(NULL, 1);
            execute();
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
            push_source(text, 0);
            execute();
        }
    }
    /* ファイルの後は標準入力へ続く (BSD dc の man) */
    if (have_file && !have_stdin && !done) {
        push_source(NULL, 1);
        execute();
    }
    free(items);
    return status;
}
