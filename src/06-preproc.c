#include "iwac.h"

/* ================================================================
 * 前処理 (v13 で #define、v18 で条件付きコンパイル、
 * プリプロセッサ段0で式の #if / #elif / #undef / 名前63文字、
 * 段1で文字列化 # と連結 ##、段2で可変長マクロと
 * __VA_OPT__、段3でコマンドラインの -D / -U)
 *
 * 行頭 (空白の後ろでもよい) の指令行を読み取り、マクロを
 * 展開した新しいソースを作る。parse は展開後のソース
 * だけを見る。設計は doc/preproc-design.md、基準は
 * C17 6.10 系 (条件付き取り込み 6.10.1、マクロ置換
 * 6.10.3、文字列化 6.10.3.2、連結 6.10.3.3、
 * 再走査 6.10.3.4、#undef 6.10.3.5)。可変長マクロも
 * C17 6.10.3。__VA_OPT__ だけは C23 6.10.3 系の
 * 機能を個別判断で入れた (参照は一律 C17 が原則で、
 * 空の可変長部分のコンマの手当てとして先取り)。
 * 空の可変長部分そのものも C17 では実引数が要る形
 * だが、gcc と C23 に合わせて許す。GNU 拡張の
 * , ## __VA_ARGS__ (空なら直前のコンマも消す) も
 * 移植で出る形なので受ける。名前付き可変長
 * (gcc 拡張) は対象外。
 *   - 置き換えは単語 (識別子) 単位。文字列・文字・
 *     コメントの中は置き換えない (C と同じ)
 *   - コメントは空白1つと同じ扱い (C17 5.1.1.2
 *     翻訳フェーズ3、BDB 段6)。複数行にまたがる
 *     ブロックコメントの中の改行は指令行の終わり
 *     にならず、閉じた行の残りも同じ指令に属する。
 *     #define 本体ではコメントを空白1つに置き換え、
 *     // コメントは本体に入らない。文字列・文字
 *     リテラルの中のコメントの始まりは数えない。
 *     閉じていないブロックコメントはエラー
 *   - 実引数は事前に展開し、置き換えた結果も再走査する
 *     (関数マクロ。自己参照は印で止める)。ただし
 *     文字列化 # と連結 ## の相手は展開前の実引数
 *     (raw) を使う (C17 6.10.3.1) ので、実引数は
 *     raw と展開済みの2組を持つ (段1)
 *   - 同じ定義の再定義は許し、違う定義はエラー。
 *     define は生きている利用者マクロで最大256個
 *     (プロファイルによる)、名前は63文字まで
 *     (C17 5.2.4.1)、置き換えは511文字まで
 *   - # で始まる行は #define / #undef / #if / #ifdef /
 *     #ifndef / #elif / #else / #endif / #include だけ。
 *     それ以外は有効な範囲ではエラー、無効な範囲では
 *     読み飛ばす
 * 条件付きコンパイル:
 *   - 入れ子は32段まで。無効になった範囲の行は出力
 *     されず、その中の #define / #undef / #include も
 *     効かない。無効範囲の #if / #elif の式は評価しない
 *   - #if / #elif の式は defined の置き換え → マクロ
 *     展開 → 残った識別子は0 → 整数の定数式の順で
 *     評価する (下の評価器)
 *   - 定義済みマクロ: __IWAC__ は常に、__KOSABA__ は
 *     --kosaba のときに、どちらも 1。#undef もできる
 *   - -D名前 / -D名前=値 / -U名前 (段3): 定義済み
 *     マクロの後、ソースの前に、書いた順に効かせる。
 *     値なしは 1、関数マクロ形式 -D'F(x)=...' も受ける
 *     (gcc 互換)。再定義は、コマンドライン側が絡む
 *     場合だけ警告して置き換える (gcc 互換)。ソース
 *     の中だけの違う定義の再定義は従来どおりエラー
 * #include (v51、設計は doc/include.md):
 *   - 行ループが #include に当たったら、ファイルを
 *     読んで同じ行ループを再帰で回し、出力をその場へ
 *     差し込む。#define の表は大域に1つなので境界を
 *     越えて共有され、#ifndef の guard がそのまま効く
 *   - 解決: "..." は取り込む側のファイルのディレクトリ
 *     を先に探し、無ければカレント。<...> はカレントと
 *     -I の経路。入れ子は深さ8まで
 *   - ファイルの中で条件の対応が閉じていない、
 *     ブロックコメントが閉じていない場合はエラー
 * なお iwac 自身のソースのプリプロセッサ行は
 * #include "iwac.h" と guard のみで、これは移植コードを
 * 受けるための機能 (doc/preproc-design.md の位置づけ)。
 * ================================================================ */

static char *def_names;    /* cap_defs 行 x 64 (平らに確保、v65。
                            * 名前は63文字まで。C17 5.2.4.1 の
                            * 翻訳限界に合わせた。段0) */
static int *def_name_len;
static char *def_text;     /* cap_defs 行 x 512 (平らに確保、v65) */
static int *def_text_len;
static int *def_nparams;   /* -1 = オブジェクト形式、0 以上 = 関数マクロの引数数。
                            * 可変長では __VA_ARGS__ の枠も含めた数 (段2) */
static int *def_variadic;  /* 1 = 可変長マクロ。最後の引数枠が
                            * __VA_ARGS__ (段2、C17 6.10.3) */
static char *def_params;   /* cap_defs 行 x 8 引数 x 64 */
static int *def_param_len; /* cap_defs 行 x 8 */
static int *def_expanding; /* 再走査中の印 (自己参照を止める) */
static int *def_alive;     /* 0 = #undef 済み、1 = 利用者、
                            * 2 = 定義済みマクロ (段0)、
                            * 3 = コマンドライン -D (段3) */
static char *macro_args;     /* 展開済み実引数。深さ16 x 引数8 x 512 */
static int *macro_arg_len;   /* 深さ16 x 引数8 */
static char *macro_raw;      /* 展開前 (raw) 実引数。文字列化と
                              * 連結の相手はこちら (段1)。
                              * 深さ16 x 引数8 x 512 */
static int *macro_raw_len;   /* 深さ16 x 引数8 */
static char *macro_sub;      /* 深さ16 x 4096 */
int ndef;       /* 使った枠の数 (死んだ枠を含む) */
int ndef_base;  /* 定義済みマクロの分 */
int ndef_user;  /* 生きている利用者マクロの数 (上限と
                 * --stats の defs はこの数。段0。
                 * コマンドライン -D の分も数える) */
static int def_cmd_mode;  /* 1 = コマンドライン -D を
                           * 登録中 (段3)。再定義を
                           * 警告して置き換える側になる */

char *exp_buf;  /* cap_src バイト (v65) */
static char *inc_arena;  /* cap_inc バイト (v65)。宣言は
                         * 確保関数より前に要るのでここに置く */
int exp_len;
static int exp_failed;

/* 「#define は N 個までです」の文面 (上限は実行時なので
 * 確保時に cap から組み立てる) */
static char def_big_msg[64];

/* 前処理層の表の確保 (v65)。main の setup_tables から。
 * exp_buf は解析まで生きるので常駐側として先に確保し
 * (alloc_preproc_perm)、そこから上を一時領域とする
 * (tmp_mark)。#define の表と取り込みの置き場は
 * 前処理だけのものなので一時側 */
int alloc_preproc_perm(void) {
    exp_buf = xalloc(cap_src);
    if (!exp_buf)
        return 0;
    return 1;
}

int alloc_preproc_tables(void) {
    tmp_mark = xalloc_mark();
    def_names = xalloc((long)cap_defs * 64);
    def_name_len = (int *)xalloc((long)cap_defs * 4);
    def_text = xalloc((long)cap_defs * 512);
    def_text_len = (int *)xalloc((long)cap_defs * 4);
    def_nparams = (int *)xalloc((long)cap_defs * 4);
    def_variadic = (int *)xalloc((long)cap_defs * 4);
    def_params = xalloc((long)cap_defs * 8 * 64);
    def_param_len = (int *)xalloc((long)cap_defs * 8 * 4);
    def_expanding = (int *)xalloc((long)cap_defs * 4);
    def_alive = (int *)xalloc((long)cap_defs * 4);
    inc_arena = xalloc(cap_inc);
    macro_args = xalloc(16 * 8 * 512);
    macro_arg_len = (int *)xalloc(16 * 8 * 4);
    macro_raw = xalloc(16 * 8 * 512);
    macro_raw_len = (int *)xalloc(16 * 8 * 4);
    macro_sub = xalloc(16 * 4096);
    if (!def_names || !def_name_len || !def_text ||
        !def_text_len || !def_nparams || !def_variadic ||
        !def_params ||
        !def_param_len || !def_expanding || !def_alive ||
        !inc_arena ||
        !macro_args || !macro_arg_len ||
        !macro_raw || !macro_raw_len || !macro_sub)
        return 0;
    int n = cap_defs - 2;
    int i = 0;
    char *pre = "#define は";
    while (pre[i] != '\0') {
        def_big_msg[i] = pre[i];
        i++;
    }
    char dig[8];
    int nd = 0;
    if (n == 0)
        dig[nd++] = '0';
    while (n > 0) {
        dig[nd++] = (char)('0' + n % 10);
        n = n / 10;
    }
    while (nd > 0) {
        nd--;
        def_big_msg[i] = dig[nd];
        i++;
    }
    char *tail = "個までです";
    int j = 0;
    while (tail[j] != '\0') {
        def_big_msg[i] = tail[j];
        i++;
        j++;
    }
    def_big_msg[i] = '\0';
    return 1;
}

/* 名前 (場所と長さで渡す) の define があればその番号、
 * 無ければ -1。#undef 済みの枠は飛ばす (段0) */
static int find_define(char *name, int len) {
    for (int i = 0; i < ndef; i++) {
        if (!def_alive[i] || def_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && def_names[i * 64 + j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* 置き換えの字句の並びが同じか (C17 6.10.3 の再定義の
 * 「同じ定義」の判定)。字句ごとに切り、空白の有無や
 * 並びの違いは数えない。文字列・文字リテラルの中は
 * そのまま比べる。コメントは空白として扱う */
static char def_same_a[1024];
static char def_same_b[1024];
static int def_normalize(char *src, int len, char *out) {
    int i = 0;
    int n = 0;
    while (i < len) {
        char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            i++;
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/'))
                i++;
            i += 2;
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '/')
            break;
        if (n > 0)
            out[n++] = ' ';
        if (c == '"' || c == '\'') {
            out[n++] = c;
            i++;
            while (i < len && src[i] != c) {
                if (src[i] == '\\' && i + 1 < len)
                    out[n++] = src[i++];
                out[n++] = src[i++];
            }
            if (i < len)
                out[n++] = src[i++];
            continue;
        }
        if (is_ident_char(c) || c == '.') {
            while (i < len && (is_ident_char(src[i]) || src[i] == '.'))
                out[n++] = src[i++];
            continue;
        }
        /* 演算子は長い方から切る (++ と + + を分けるため) */
        if (i + 2 < len &&
            ((c == '<' && src[i + 1] == '<' && src[i + 2] == '=') ||
             (c == '>' && src[i + 1] == '>' && src[i + 2] == '=') ||
             (c == '.' && src[i + 1] == '.' && src[i + 2] == '.'))) {
            out[n++] = src[i++];
            out[n++] = src[i++];
            out[n++] = src[i++];
            continue;
        }
        if (i + 1 < len) {
            char d = src[i + 1];
            if ((c == '+' && (d == '+' || d == '=')) ||
                (c == '-' && (d == '-' || d == '=' || d == '>')) ||
                (c == '*' && d == '=') || (c == '/' && d == '=') ||
                (c == '%' && d == '=') || (c == '&' && (d == '&' || d == '=')) ||
                (c == '|' && (d == '|' || d == '=')) ||
                (c == '^' && d == '=') ||
                (c == '<' && (d == '<' || d == '=')) ||
                (c == '>' && (d == '>' || d == '=')) ||
                (c == '=' && d == '=') || (c == '!' && d == '=') ||
                (c == '#' && d == '#')) {
                out[n++] = src[i++];
                out[n++] = src[i++];
                continue;
            }
        }
        out[n++] = src[i++];
    }
    out[n] = '\0';
    return n;
}

static int def_text_same(int d, char *text, int tlen) {
    int na = def_normalize(def_text + d * 512, def_text_len[d],
                           def_same_a);
    int nb = def_normalize(text, tlen, def_same_b);
    if (na != nb)
        return 0;
    for (int k = 0; k < na; k++)
        if (def_same_a[k] != def_same_b[k])
            return 0;
    return 1;
}

/* 空白とコメントを読み飛ばす。コメントは空白1つと
 * 同じ扱い (翻訳フェーズ3)。本体・raw 実引数の走査で
 * 共通に使う (段1) */
static int pp_skip_ws(char *src, int len, int i) {
    for (;;) {
        while (i < len && (src[i] == ' ' || src[i] == '\t' ||
                           src[i] == '\r' || src[i] == '\n'))
            i++;
        if (i + 1 < len && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/'))
                i++;
            if (i + 1 < len)
                i += 2;
            else
                i = len;
            continue;
        }
        if (i + 1 < len && src[i] == '/' && src[i + 1] == '/') {
            while (i < len && src[i] != '\n')
                i++;
            continue;
        }
        return i;
    }
}

/* 本体の単語が kw と同じか (場所と長さで見る) */
static int pp_word_eq(char *text, int s, int len, char *kw) {
    int k = 0;
    while (kw[k] != '\0') {
        if (k >= len || text[s + k] != kw[k])
            return 0;
        k++;
    }
    return k == len;
}

/* text の '(' の位置から対応する ')' の位置を返す。
 * 文字列・文字・コメントの中の括弧は数えない。
 * 対応が無ければ -1 (__VA_OPT__ の範囲取り、段2) */
static int pp_match_paren(char *text, int len, int i) {
    int depth = 0;
    while (i < len) {
        char c = text[i];
        if (c == '"' || c == '\'') {
            i++;
            while (i < len && text[i] != c) {
                if (text[i] == '\\' && i + 1 < len)
                    i++;
                i++;
            }
            if (i < len)
                i++;
            continue;
        }
        if (c == '/' && i + 1 < len && text[i + 1] == '*') {
            i = pp_skip_ws(text, len, i);
            continue;
        }
        if (c == '(')
            depth++;
        else if (c == ')') {
            depth--;
            if (depth == 0)
                return i;
        }
        i++;
    }
    return -1;
}

/* 置き換え本体の検査 (段1・段2、C17 6.10.3.2 /
 * 6.10.3.3、可変長は 6.10.3、__VA_OPT__ は
 * C23 6.10.3 系): ## は本体の先頭・末尾に置けず、
 * 関数マクロの # の後ろは引数名でなければならない。
 * __VA_ARGS__ と __VA_OPT__ は可変長マクロの本体
 * だけに書け、__VA_OPT__ は ( ... ) を伴い、
 * その中には入れ子にできない。オブジェクト形式の
 * # は文字列化ではないので検査しない。文字列・
 * 文字・コメントの中の # は数えない。
 * start..end は本体全体か __VA_OPT__ の中身 */
static int def_body_check_range(char *text, int start, int end,
                                int nparams, char *pnames,
                                int *plens, int variadic,
                                int in_va_opt) {
    int i = start;
    int seen = 0;       /* 字句を1つでも見たか */
    int last_paste = 0; /* 直前の字句が ## か */
    int pending = 0;    /* # の後ろの引数名を待っているか */
    for (;;) {
        i = pp_skip_ws(text, end, i);
        if (i >= end)
            break;
        int kind = 0;  /* 0 その他、1 識別子、2 #、3 ## */
        int s = i;
        char c = text[i];
        if (c == '#' && i + 1 < end && text[i + 1] == '#') {
            kind = 3;
            i += 2;
        } else if (c == '#') {
            kind = 2;
            i++;
        } else if (c == '"' || c == '\'') {
            i++;
            while (i < end && text[i] != c) {
                if (text[i] == '\\' && i + 1 < end)
                    i++;
                i++;
            }
            if (i < end)
                i++;
        } else if (is_ident_start(c)) {
            kind = 1;
            while (i < end && is_ident_char(text[i]))
                i++;
        } else {
            i++;
        }
        if (pending) {
            int ok = 0;
            if (kind == 1) {
                for (int k = 0; k < nparams && !ok; k++) {
                    if (plens[k] != i - s)
                        continue;
                    int j = 0;
                    while (j < i - s && pnames[k * 64 + j] == text[s + j])
                        j++;
                    if (j == i - s)
                        ok = 1;
                }
            }
            if (!ok) {
                errmsg = "#define の # の後ろには引数名が必要です";
                return 0;
            }
            pending = 0;
            seen = 1;
            last_paste = 0;
            continue;
        }
        if (kind == 3) {
            if (!seen || last_paste) {
                errmsg = "#define の ## は置き換えの先頭・末尾・連続では書けません";
                return 0;
            }
            last_paste = 1;
            continue;
        }
        if (kind == 1 &&
            pp_word_eq(text, s, i - s, "__VA_ARGS__") &&
            !variadic) {
            errmsg = "__VA_ARGS__ は可変長マクロの本体だけに書けます";
            return 0;
        }
        if (kind == 1 &&
            pp_word_eq(text, s, i - s, "__VA_OPT__")) {
            if (!variadic || in_va_opt) {
                errmsg = "__VA_OPT__ は可変長マクロの本体だけに書けます";
                return 0;
            }
            int j = pp_skip_ws(text, end, i);
            if (j >= end || text[j] != '(') {
                errmsg = "__VA_OPT__ の後ろには ( ... ) が必要です";
                return 0;
            }
            int close = pp_match_paren(text, end, j);
            if (close < 0) {
                errmsg = "__VA_OPT__ の ( が閉じていません";
                return 0;
            }
            if (!def_body_check_range(text, j + 1, close,
                                      nparams, pnames, plens,
                                      variadic, 1))
                return 0;
            i = close + 1;
            seen = 1;
            last_paste = 0;
            continue;
        }
        if (kind == 2 && nparams >= 0)
            pending = 1;
        seen = 1;
        last_paste = 0;
    }
    if (pending) {
        errmsg = "#define の # の後ろには引数名が必要です";
        return 0;
    }
    if (last_paste) {
        errmsg = "#define の ## は置き換えの先頭・末尾・連続では書けません";
        return 0;
    }
    return 1;
}

static int def_body_check(char *text, int tlen, int nparams,
                          char *pnames, int *plens,
                          int variadic) {
    return def_body_check_range(text, 0, tlen, nparams,
                                pnames, plens, variadic, 0);
}

/* define を1つ登録する。nparams は -1 がオブジェクト
 * 形式、0 以上が関数マクロの引数数 (可変長では
 * __VA_ARGS__ の枠を含む)。variadic は可変長かどうか。
 * pnames は
 * 8 行 x 64 の平らな並び、plens は各引数名の長さ。
 * 重なり・上限・長さのエラーは errmsg を置いて 0 を返す。
 * 同じ定義の再定義はそのまま 1 (複数ファイルの連結で
 * 同じヘッダが何度も入るため)。違う定義の再定義は
 * エラー (段0の決定。gcc は警告して置き換えるが、
 * 黙って意味が変わる形は取らない)。ただしコマンド
 * ライン -D が絡む再定義だけは gcc に寄せて警告して
 * 置き換える (段3): -D 同士、-D が定義済みマクロを
 * 上書き、ソースの #define が -D を上書き、の3形。
 * ビルド側の指定をソースが上書きする移植コードの
 * 形を受けるためで、警告は出す */
static int add_define(char *name, int nlen, char *text, int tlen,
                      int nparams, char *pnames, int *plens,
                      int variadic) {
    if (nlen > 63) {
        errmsg = "#define の名前が長すぎます";
        return 0;
    }
    if (tlen > 511) {
        errmsg = "#define の置き換えが長すぎます";
        return 0;
    }
    if (!def_body_check(text, tlen, nparams, pnames, plens,
                        variadic))
        return 0;
    int dup = find_define(name, nlen);
    if (dup >= 0) {
        int same = def_nparams[dup] == nparams &&
                   def_variadic[dup] == variadic &&
                   def_text_same(dup, text, tlen);
        if (same && nparams > 0) {
            for (int k = 0; k < nparams && same; k++) {
                if (def_param_len[dup * 8 + k] != plens[k]) {
                    same = 0;
                    break;
                }
                for (int m = 0; m < plens[k]; m++)
                    if (def_params[(dup * 8 + k) * 64 + m] !=
                        pnames[k * 64 + m])
                        same = 0;
            }
        }
        if (same)
            return 1;
        if (def_cmd_mode || def_alive[dup] == 3) {
            /* コマンドライン -D が絡む再定義 (段3):
             * gcc 互換で警告して置き換える */
            warn_msg("マクロの再定義を受けました (前の定義を置き換えます)");
            for (int k = 0; k < tlen; k++)
                def_text[dup * 512 + k] = text[k];
            def_text_len[dup] = tlen;
            def_nparams[dup] = nparams;
            def_variadic[dup] = variadic;
            for (int k = 0; k < nparams; k++) {
                for (int m = 0; m < plens[k]; m++)
                    def_params[(dup * 8 + k) * 64 + m] =
                        pnames[k * 64 + m];
                def_param_len[dup * 8 + k] = plens[k];
            }
            def_expanding[dup] = 0;
            if (def_alive[dup] == 2)
                ndef_user++;
            def_alive[dup] = def_cmd_mode ? 3 : 1;
            return 1;
        }
        errmsg = "#define の名前が重なっています";
        return 0;
    }
    if (ndef_user >= cap_defs - 2) {
        errmsg = def_big_msg;
        return 0;
    }
    /* #undef で空いた枠があれば再利用する (段0)。
     * define / undef を繰り返しても枠が尽きない */
    int d = -1;
    for (int i = 0; i < ndef; i++)
        if (!def_alive[i]) {
            d = i;
            break;
        }
    if (d < 0) {
        if (ndef >= cap_defs) {
            errmsg = def_big_msg;
            return 0;
        }
        d = ndef++;
    }
    for (int k = 0; k < nlen; k++)
        def_names[d * 64 + k] = name[k];
    def_name_len[d] = nlen;
    for (int k = 0; k < tlen; k++)
        def_text[d * 512 + k] = text[k];
    def_text_len[d] = tlen;
    def_nparams[d] = nparams;
    def_variadic[d] = variadic;
    for (int k = 0; k < nparams; k++) {
        for (int m = 0; m < plens[k]; m++)
            def_params[(d * 8 + k) * 64 + m] = pnames[k * 64 + m];
        def_param_len[d * 8 + k] = plens[k];
    }
    def_expanding[d] = 0;
    def_alive[d] = def_cmd_mode ? 3 : 1;
    ndef_user++;
    return 1;
}

/* #undef (C17 6.10.3.5、段0)。定義されていない名前は
 * 何もしない。定義済みマクロも取り消せる (標準どおり。
 * 段0の決定) */
static void undef_define(char *name, int len) {
    int d = find_define(name, len);
    if (d < 0)
        return;
    if (def_alive[d] == 1 || def_alive[d] == 3)
        ndef_user--;
    def_alive[d] = 0;
    def_expanding[d] = 0;
}

/* src の位置 p の単語が kw (長さ kwlen) と同じか。
 * 後ろに識別子の文字が続いていたら別の単語として扱う */
static int kw_eq(char *src, int p, char *kw, int kwlen) {
    for (int k = 0; k < kwlen; k++)
        if (src[p + k] != kw[k])
            return 0;
    return !is_ident_char(src[p + kwlen]);
}

/* 条件付きコンパイル (v18) の状態。段ごとに「いまの枝が
 * 有効か」「有効な枝が既に来たか」「#else を見たか」を持つ */
static int cond_on[32];
static int cond_taken[32];
static int cond_else[32];
static char pp_pnames[8 * 64];  /* #define の引数名の一時置き */
static int pp_plens_dummy[8];
static int cond_parent[32];  /* 親の範囲が有効か (段0。
                              * #elif の評価可否に使う) */
static int cond_n;

/* 全段を通して、いま有効な範囲の中にいるか */
static int cond_active(void) {
    return cond_n == 0 || cond_on[cond_n - 1];
}

/* 展開先へ1文字書く (あふれたら印だけ付ける) */
static void exp_ch(char c) {
    if (exp_len >= cap_src - 1) {
        exp_failed = 1;
        return;
    }
    exp_buf[exp_len++] = c;
}

static void exp_str(char *s, int len) {
    for (int i = 0; i < len; i++)
        exp_ch(s[i]);
}

/* #include (v51) の置き場と作業領域。置き場は入れ子の
 * 深さぶん重ねて使い (inc_used が積み位置)、兄弟の
 * 取り込みは同じ場所を使い回す */
static int inc_used;
static char inc_path[256];
static char inc_cand[512];

static int expand_text(char *src, char *dir, int depth);

/* inc_cand へ dir + inc_path をつないで入れる。
 * dir の末尾に '/' が無ければ足す */
static void join_inc(char *dir) {
    int k = 0;
    while (dir[k] != '\0' && k < 500) {
        inc_cand[k] = dir[k];
        k++;
    }
    if (k > 0 && inc_cand[k - 1] != '/' && k < 510) {
        inc_cand[k] = '/';
        k++;
    }
    int m = 0;
    while (inc_path[m] != '\0' && k < 510) {
        inc_cand[k] = inc_path[m];
        k++;
        m++;
    }
    inc_cand[k] = '\0';
}

/* #include の実処理: inc_path のファイルを読んで、
 * その場へ展開する。dir は取り込む側のファイルの
 * ディレクトリ (末尾に '/' を含む。無ければ空)。
 * angled は <...> の形だったか。探す順は、
 * "..." なら取り込む側のディレクトリ、カレント
 * ディレクトリ、-I で足した経路 (libc 段1) の順。
 * 成功したら 1 */
static int do_include(char *dir, int depth, int angled) {
    if (depth >= 8) {
        errmsg = "#include の入れ子が深すぎます";
        return 0;
    }
    int mark = inc_used;
    int cap = cap_inc - mark;
    int len = -1;
    char *used_path = inc_path;
    if (!angled && dir[0] != '\0') {
        /* "..." は取り込む側のディレクトリを先に探す */
        join_inc(dir);
        len = load_include(inc_cand, inc_arena + mark, cap);
        if (len >= 0)
            used_path = inc_cand;
    }
    if (len == -2) {
        errmsg = "#include のファイルが大きすぎます";
        return 0;
    }
    if (len < 0) {
        len = load_include(inc_path, inc_arena + mark, cap);
        if (len == -2) {
            errmsg = "#include のファイルが大きすぎます";
            return 0;
        }
        if (len >= 0)
            used_path = inc_path;
    }
    if (len < 0) {
        /* -I の経路を順に探す */
        int d;
        for (d = 0; d < inc_ndirs && len < 0; d++) {
            join_inc(inc_dirs[d]);
            len = load_include(inc_cand, inc_arena + mark, cap);
            if (len == -2) {
                errmsg = "#include のファイルが大きすぎます";
                return 0;
            }
            if (len >= 0)
                used_path = inc_cand;
        }
        if (len < 0) {
            errmsg = "#include のファイルが開けません";
            return 0;
        }
    }
    /* 取り込めたパスのディレクトリを子の基準にする */
    char child_dir[512];
    int last = -1;
    int k = 0;
    while (used_path[k] != '\0') {
        if (used_path[k] == '/')
            last = k;
        k++;
    }
    if (last < 0) {
        child_dir[0] = '\0';
    } else {
        int m = 0;
        while (m <= last && m < 511) {
            child_dir[m] = used_path[m];
            m++;
        }
        child_dir[m] = '\0';
    }
    inc_used = mark + len + 1;
    int ok = expand_text(inc_arena + mark, child_dir, depth + 1);
    inc_used = mark;
    return ok;
}

/* 関数マクロの展開 (設計は doc/function-macros.md)。
 * 実引数は置き換え前に展開し、結果も再走査する。
 * 深さごとに作業領域を持つ (入れ子で上書きしない)。
 * 文字列化 # と連結 ## (段1、C17 6.10.3.2 / 6.10.3.3)
 * の相手は展開前の実引数 (raw) を使う (6.10.3.1)。
 * 通常の引数出現には展開済みを使う */

static int expand_fragment(char *src, int len, int depth);

/* 置き換え結果の組み立て先。組み立て中は再帰しない
 * (再走査は組み立てが終わってから) ので、大域に1組
 * 持てば足りる。書き足すたびに上限を見る (段1。
 * 文字列化で結果が伸びる分も含める) */
static char *sub_out;
static int sub_len;
static int sub_failed;

static void sub_ch(char c) {
    if (sub_len >= 4095) {
        sub_failed = 1;
        return;
    }
    sub_out[sub_len++] = c;
}

static void sub_str(char *src, int len) {
    for (int k = 0; k < len; k++)
        sub_ch(src[k]);
}

/* 本体の単語が引数名ならその番号、無ければ -1 */
static int param_index(int d, int nargs, char *body, int s, int wlen) {
    for (int k = 0; k < nargs; k++) {
        if (def_param_len[d * 8 + k] != wlen)
            continue;
        int j = 0;
        while (j < wlen &&
               def_params[(d * 8 + k) * 64 + j] == body[s + j])
            j++;
        if (j == wlen)
            return k;
    }
    return -1;
}

/* raw 実引数を、連結の相手として組み立て先へ書く
 * (C17 6.10.3.3)。前後の空白・コメントは落とし、
 * 中のコメントは空白1つに畳む。字句が何も無ければ
 * placemarker 相当で何も書かず 0 を返す */
static int sub_raw(int depth, int pi) {
    char *raw = macro_raw + (depth * 8 + pi) * 512;
    int len = macro_raw_len[depth * 8 + pi];
    int i = 0;
    int started = 0;
    int pending = 0;
    while (i < len) {
        int j = pp_skip_ws(raw, len, i);
        if (j > i) {
            if (started)
                pending = 1;
            i = j;
            continue;
        }
        if (pending) {
            sub_ch(' ');
            pending = 0;
        }
        char c = raw[i];
        if (c == '"' || c == '\'') {
            sub_ch(c);
            i++;
            while (i < len && raw[i] != c) {
                if (raw[i] == '\\' && i + 1 < len)
                    sub_ch(raw[i++]);
                sub_ch(raw[i++]);
            }
            if (i < len)
                sub_ch(raw[i++]);
        } else {
            sub_ch(c);
            i++;
        }
        started = 1;
    }
    return started;
}

/* raw 実引数を文字列化して書く (C17 6.10.3.2)。
 * 前後の空白は落とし、中の空白・コメントの並びは
 * 空白1つに畳み、" と \ はエスケープする。文字列・
 * 文字リテラルの中の空白はそのまま残す */
static void sub_stringize(int depth, int pi) {
    char *raw = macro_raw + (depth * 8 + pi) * 512;
    int len = macro_raw_len[depth * 8 + pi];
    int i = 0;
    int started = 0;
    int pending = 0;
    sub_ch('"');
    while (i < len) {
        int j = pp_skip_ws(raw, len, i);
        if (j > i) {
            if (started)
                pending = 1;
            i = j;
            continue;
        }
        if (pending) {
            sub_ch(' ');
            pending = 0;
        }
        char c = raw[i];
        if (c == '"' || c == '\'') {
            /* リテラルは中身ごと、" と \ を逃がして書く。
             * 中の空白は畳まない */
            if (c == '"')
                sub_ch('\\');
            sub_ch(c);
            i++;
            while (i < len && raw[i] != c) {
                if (raw[i] == '"' || raw[i] == '\\')
                    sub_ch('\\');
                sub_ch(raw[i]);
                if (raw[i] == '\\' && i + 1 < len) {
                    i++;
                    if (raw[i] == '"' || raw[i] == '\\')
                        sub_ch('\\');
                    sub_ch(raw[i]);
                }
                i++;
            }
            if (i < len) {
                if (c == '"')
                    sub_ch('\\');
                sub_ch(c);
                i++;
            }
        } else {
            if (c == '\\')
                sub_ch('\\');
            sub_ch(c);
            i++;
        }
        started = 1;
    }
    sub_ch('"');
}

/* 置き換え結果の組み立ての状態。__VA_OPT__ の中身は
 * 同じ組み立て先へ再帰で書くので、大域に持つ (段2) */
static int sub_paste_next;  /* 直前が ## で、次の字句を貼る */
static int sub_left_empty;  /* ## の左の引数が空 (placemarker) */
static int sub_last_comma;  /* 直前の字句が本体の , か */
static int sub_paste_comma; /* ## の直前が本体の , だったか
                             * (GNU の , ## __VA_ARGS__ 用) */
static int sub_va_empty;    /* 可変長部分が空か */
static int sub_va_index;    /* __VA_ARGS__ の枠 (-1 = 無し) */

static int expand_body(int d, int nargs, int depth,
                       char *body, int start, int end) {
    int i = start;
    while (i < end) {
        char c = body[i];
        int j = pp_skip_ws(body, end, i);
        if (j > i) {
            /* 空白・コメントは空白1つ。## の直後は落とす */
            if (!sub_paste_next)
                sub_ch(' ');
            i = j;
            continue;
        }
        if (c == '#' && i + 1 < end && body[i + 1] == '#') {
            /* 連結 (6.10.3.3): 左の字句の後ろの空白を
             * 落として右の字句を貼る。左が空引数なら、
             * その前の区切りは残す (placemarker) */
            if (!sub_left_empty) {
                while (sub_len > 0 && sub_out[sub_len - 1] == ' ')
                    sub_len--;
            }
            sub_paste_comma = sub_last_comma;
            sub_paste_next = 1;
            sub_left_empty = 0;
            sub_last_comma = 0;
            i += 2;
            continue;
        }
        if (c == '#' && def_nparams[d] >= 0) {
            /* 文字列化 (6.10.3.2)。相手が引数名なのは
             * 登録時に検査済み (__VA_ARGS__ も含む) */
            i = pp_skip_ws(body, end, i + 1);
            int s = i;
            while (i < end && is_ident_char(body[i]))
                i++;
            int pi = param_index(d, nargs, body, s, i - s);
            sub_stringize(depth, pi);
            sub_paste_next = 0;
            sub_left_empty = 0;
            sub_last_comma = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            sub_ch(c);
            i++;
            while (i < end && body[i] != c) {
                if (body[i] == '\\' && i + 1 < end)
                    sub_ch(body[i++]);
                sub_ch(body[i++]);
            }
            if (i < end)
                sub_ch(body[i++]);
            sub_paste_next = 0;
            sub_left_empty = 0;
            sub_last_comma = 0;
            continue;
        }
        if (is_ident_start(c)) {
            int s = i;
            while (i < end && is_ident_char(body[i]))
                i++;
            if (def_variadic[d] &&
                pp_word_eq(body, s, i - s, "__VA_OPT__")) {
                /* __VA_OPT__( ... ) (C23 6.10.3 系、段2):
                 * 可変長部分が空でないときだけ中身を
                 * 置き換える。形は登録時に検査済み */
                int open = pp_skip_ws(body, end, i);
                int close = pp_match_paren(body, end, open);
                int before = sub_len;
                if (!sub_va_empty) {
                    if (!expand_body(d, nargs, depth, body,
                                     open + 1, close))
                        return 0;
                }
                /* 中身が字句を出さなかったら placemarker
                 * 相当。その前の区切りは残す */
                int produced = 0;
                for (int k = before; k < sub_len; k++)
                    if (sub_out[k] != ' ')
                        produced = 1;
                if (!produced) {
                    sub_left_empty = 1;
                    sub_last_comma = 0;
                }
                sub_paste_next = 0;
                i = close + 1;
                continue;
            }
            int pi = param_index(d, nargs, body, s, i - s);
            if (pi >= 0) {
                /* ## の両側の引数は raw、それ以外は
                 * 展開済み (6.10.3.1)。__VA_ARGS__ も同じ */
                int k = pp_skip_ws(body, end, i);
                int adjacent = sub_paste_next ||
                    (k + 1 < end && body[k] == '#' &&
                     body[k + 1] == '#');
                if (adjacent) {
                    int written = sub_raw(depth, pi);
                    sub_left_empty = !written;
                    if (!written && sub_paste_next &&
                        sub_paste_comma &&
                        pi == sub_va_index) {
                        /* GNU 拡張 , ## __VA_ARGS__:
                         * 可変長部分が空なら直前の
                         * コンマも消す (段2) */
                        while (sub_len > 0 &&
                               sub_out[sub_len - 1] == ' ')
                            sub_len--;
                        if (sub_len > 0 &&
                            sub_out[sub_len - 1] == ',')
                            sub_len--;
                    }
                } else {
                    sub_str(macro_args + (depth * 8 + pi) * 512,
                            macro_arg_len[depth * 8 + pi]);
                    sub_left_empty = 0;
                }
            } else {
                sub_str(body + s, i - s);
                sub_left_empty = 0;
            }
            sub_paste_next = 0;
            sub_last_comma = 0;
            continue;
        }
        sub_ch(c);
        i++;
        sub_last_comma = c == ',';
        sub_paste_next = 0;
        sub_left_empty = 0;
    }
    return 1;
}

/* 置き換え結果を組み立てて再走査する (C17 6.10.3.4)。
 * 評価の順序は標準どおり: # と ## の相手は raw、
 * 通常の引数出現は展開済み、連結の結果は再走査で
 * マクロになれば展開される */
static int expand_macro(int d, int nargs, int depth) {
    if (depth >= 16) {
        errmsg = "マクロの入れ子が深すぎます";
        return 0;
    }
    char *body = def_text + d * 512;
    int blen = def_text_len[d];
    sub_out = macro_sub + depth * 4096;
    sub_len = 0;
    sub_failed = 0;
    sub_paste_next = 0;
    sub_left_empty = 0;
    sub_last_comma = 0;
    sub_paste_comma = 0;
    sub_va_index = def_variadic[d] ? def_nparams[d] - 1 : -1;
    sub_va_empty = 1;
    if (sub_va_index >= 0) {
        char *raw = macro_raw + (depth * 8 + sub_va_index) * 512;
        int rlen = macro_raw_len[depth * 8 + sub_va_index];
        sub_va_empty = pp_skip_ws(raw, rlen, 0) >= rlen;
    }
    if (!expand_body(d, nargs, depth, body, 0, blen))
        return 0;
    if (sub_failed) {
        errmsg = "マクロの展開結果が長すぎます";
        return 0;
    }
    def_expanding[d] = 1;
    int ok = expand_fragment(sub_out, sub_len, depth + 1);
    def_expanding[d] = 0;
    return ok;
}

/* テキスト断片を走査して exp_buf へ書く。マクロは
 * 展開し、文字列・文字・コメントの中は守る。
 * 指令行は扱わない (断片は指令を含まない前提) */
static int expand_fragment(char *src, int len, int depth) {
    int i = 0;
    while (i < len) {
        char c = src[i];
        if (c == '"' || c == '\'') {
            exp_ch(c);
            i++;
            while (i < len && src[i] != c) {
                if (src[i] == '\\' && i + 1 < len)
                    exp_ch(src[i++]);
                exp_ch(src[i++]);
            }
            if (i < len)
                exp_ch(src[i++]);
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '/') {
            while (i < len && src[i] != '\n')
                exp_ch(src[i++]);
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '*') {
            exp_ch('/');
            exp_ch('*');
            i += 2;
            while (i < len &&
                   !(src[i] == '*' && i + 1 < len && src[i + 1] == '/'))
                exp_ch(src[i++]);
            if (i < len) {
                exp_ch('*');
                exp_ch('/');
                i += 2;
            }
            continue;
        }
        if (is_ident_start(c)) {
            int s = i;
            while (i < len && is_ident_char(src[i]))
                i++;
            int wlen = i - s;
            int d = find_define(src + s, wlen);
            if (d < 0 || def_expanding[d]) {
                exp_str(src + s, wlen);
                continue;
            }
            if (def_nparams[d] < 0) {
                if (!expand_macro(d, 0, depth))
                    return 0;
                continue;
            }
            /* 関数マクロ: 後ろの空白とコメントの先が
             * ( なら呼び出し (コメントは空白1つ) */
            int j = pp_skip_ws(src, len, i);
            if (j >= len || src[j] != '(') {
                exp_str(src + s, wlen);
                continue;
            }
            if (depth >= 16) {
                errmsg = "マクロの入れ子が深すぎます";
                return 0;
            }
            j++;
            int nargs = 0;
            /* 可変長 (段2、C17 6.10.3): 固定引数の分だけ
             * コンマで切り分け、残りはコンマごと
             * __VA_ARGS__ の実引数にする */
            int variadic = def_variadic[d];
            int fixed = variadic ? def_nparams[d] - 1
                                 : def_nparams[d];
            int pdepth = 0;
            int astart = j;
            int closed = 0;
            while (j < len) {
                char ch = src[j];
                if (ch == '/' && j + 1 < len &&
                    (src[j + 1] == '*' || src[j + 1] == '/')) {
                    /* コメントの中の括弧とコンマは
                     * 数えない (段6) */
                    j = pp_skip_ws(src, len, j);
                    continue;
                }
                if (ch == '"' || ch == '\'') {
                    j++;
                    while (j < len && src[j] != ch) {
                        if (src[j] == '\\' && j + 1 < len)
                            j++;
                        j++;
                    }
                    if (j < len)
                        j++;
                    continue;
                }
                if (ch == '(' || ch == '[' || ch == '{')
                    pdepth++;
                else if (ch == ')' || ch == ']' || ch == '}') {
                    if (pdepth == 0 && ch == ')') {
                        closed = 1;
                        break;
                    }
                    pdepth--;
                } else if (ch == ',' && pdepth == 0 &&
                           (!variadic || nargs < fixed)) {
                    if (nargs >= 8) {
                        errmsg = "マクロの実引数が多すぎます";
                        return 0;
                    }
                    int alen = j - astart;
                    if (alen > 511) {
                        errmsg = "マクロの実引数が長すぎます";
                        return 0;
                    }
                    for (int k = 0; k < alen; k++)
                        macro_raw[(depth * 8 + nargs) * 512 + k] = src[astart + k];
                    macro_raw_len[depth * 8 + nargs] = alen;
                    nargs++;
                    astart = j + 1;
                }
                j++;
            }
            if (!closed) {
                errmsg = "マクロの呼び出しが閉じていません";
                return 0;
            }
            /* 最後の実引数 (空の呼び出しは引数0個)。
             * 可変長では、固定引数がそろっていれば
             * 残り全体が __VA_ARGS__ で、固定引数の
             * 最後で終わっていれば可変長部分は空
             * (空を許すのは gcc / C23 の形。段2の決定) */
            int last_len = j - astart;
            int only_space = 1;
            for (int k = 0; k < last_len; k++) {
                char ch = src[astart + k];
                if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r')
                    only_space = 0;
            }
            if (!(nargs == 0 && only_space && def_nparams[d] == 0)) {
                if (nargs >= 8) {
                    errmsg = "マクロの実引数が多すぎます";
                    return 0;
                }
                if (last_len > 511) {
                    errmsg = "マクロの実引数が長すぎます";
                    return 0;
                }
                for (int k = 0; k < last_len; k++)
                    macro_raw[(depth * 8 + nargs) * 512 + k] = src[astart + k];
                macro_raw_len[depth * 8 + nargs] = last_len;
                nargs++;
            }
            if (variadic && nargs == fixed) {
                /* 固定引数だけで終わった: 可変長部分は空 */
                macro_raw_len[depth * 8 + nargs] = 0;
                nargs++;
            }
            if (nargs != def_nparams[d]) {
                errmsg = "マクロの実引数の数が合いません";
                return 0;
            }
            i = j + 1;
            /* 実引数を先に展開する: exp_buf へ書いて
             * 取り戻す形 (展開結果を展開済みの置き場へ。
             * raw は文字列化・連結用にそのまま残す、段1) */
            for (int k = 0; k < nargs; k++) {
                int mark = exp_len;
                int rlen = macro_raw_len[depth * 8 + k];
                if (!expand_fragment(
                        macro_raw + (depth * 8 + k) * 512,
                        rlen, depth + 1))
                    return 0;
                int elen = exp_len - mark;
                if (elen > 511) {
                    errmsg = "マクロの実引数が長すぎます";
                    return 0;
                }
                for (int m = 0; m < elen; m++)
                    macro_args[(depth * 8 + k) * 512 + m] = exp_buf[mark + m];
                macro_arg_len[depth * 8 + k] = elen;
                exp_len = mark;
            }
            if (!expand_macro(d, nargs, depth))
                return 0;
            continue;
        }
        exp_ch(c);
        i++;
    }
    return 1;
}

/* ================================================================
 * #if / #elif の式の評価 (段0、C17 6.10.1)
 *
 * 順序は標準どおり: defined の置き換え → マクロ展開 →
 * 残った識別子は 0 → 整数の定数式として評価。
 * 演算は 64 ビット。符号付き/なしの混在は intmax_t /
 * uintmax_t の規則に寄せ、片方が unsigned なら
 * unsigned で比べる。あふれは回して警告しない
 * (段0の決定)。2進リテラル (0b) は C23 の形だが
 * 移植で出るので受ける (段0の決定)。
 * && / || / ?: の評価されない側では 0 除算を
 * エラーにしない (式の読み取りはする)。
 * ================================================================ */

static char pp_line[4096];   /* 指令行の残り (行継続を畳んだ形) */
static int pp_line_len;
static int pp_line_end;      /* src 上の行末の位置 */
static char pp_stage[4096];  /* defined 置き換え後 */
static char pp_final[4096];  /* マクロ展開後 */
static char *pp_s;
static int pp_i;
static int pp_len;
static int pp_err;
static int pp_uns;           /* 直前に読んだ値が unsigned か */

/* 指令行の残りを pp_line へ集める。行継続 (\\ + 改行) は
 * 空白1つに畳む。ブロックコメントの中の改行は行の
 * 終わりではない。// コメントの中の行継続はコメントを
 * 続ける (翻訳フェーズ2の行のつなぎが先) */
static int pp_collect(char *src, int j) {
    int i = j;
    int n = 0;
    int state = 0;  /* 0 通常、1 ブロックコメント、2 行コメント、
                     * 3 文字列、4 文字リテラル */
    while (src[i] != '\0') {
        char c = src[i];
        if (c == '\\' && src[i + 1] == '\n') {
            if (state == 0 || state == 1) {
                if (n >= 4095) {
                    errmsg = "#if の式が長すぎます";
                    return 0;
                }
                pp_line[n++] = ' ';
            }
            i += 2;
            continue;
        }
        if (c == '\n' && state != 1)
            break;
        if (n >= 4095) {
            errmsg = "#if の式が長すぎます";
            return 0;
        }
        if (state == 0) {
            if (c == '/' && src[i + 1] == '*')
                state = 1;
            else if (c == '/' && src[i + 1] == '/')
                state = 2;
            else if (c == '"')
                state = 3;
            else if (c == '\'')
                state = 4;
            pp_line[n++] = c;
            i++;
        } else if (state == 1) {
            if (c == '*' && src[i + 1] == '/') {
                pp_line[n++] = c;
                i++;
                pp_line[n++] = src[i];
                i++;
                state = 0;
            } else {
                pp_line[n++] = c == '\n' ? ' ' : c;
                i++;
            }
        } else if (state == 2) {
            pp_line[n++] = c;
            i++;
        } else {
            int q = state == 3 ? '"' : '\'';
            pp_line[n++] = c;
            i++;
            if (c == '\\' && src[i] != '\0' && src[i] != '\n') {
                pp_line[n++] = src[i];
                i++;
            } else if (c == q) {
                state = 0;
            }
        }
    }
    if (state == 1) {
        errmsg = "ブロックコメントが閉じていません";
        return 0;
    }
    pp_line[n] = '\0';
    pp_line_len = n;
    pp_line_end = i;
    return 1;
}

/* pp_line からコメントを落とし、defined 名前 /
 * defined(名前) を 1 / 0 に置き換えて pp_stage へ。
 * defined の相手はマクロ展開しない (C17 6.10.1) */
static int pp_defined_pass(void) {
    int i = 0;
    int n = 0;
    while (i < pp_line_len) {
        char c = pp_line[i];
        if (c == '"' || c == '\'') {
            pp_stage[n++] = c;
            i++;
            while (i < pp_line_len && pp_line[i] != c) {
                if (pp_line[i] == '\\' && i + 1 < pp_line_len)
                    pp_stage[n++] = pp_line[i++];
                pp_stage[n++] = pp_line[i++];
            }
            if (i < pp_line_len)
                pp_stage[n++] = pp_line[i++];
            continue;
        }
        if (c == '/' && i + 1 < pp_line_len && pp_line[i + 1] == '/')
            break;
        if (c == '/' && i + 1 < pp_line_len && pp_line[i + 1] == '*') {
            i += 2;
            while (i + 1 < pp_line_len &&
                   !(pp_line[i] == '*' && pp_line[i + 1] == '/'))
                i++;
            i += 2;
            pp_stage[n++] = ' ';
            continue;
        }
        if (is_ident_start(c)) {
            int s = i;
            while (i < pp_line_len && is_ident_char(pp_line[i]))
                i++;
            int wlen = i - s;
            if (wlen == 7 && kw_eq(pp_line, s, "defined", 7)) {
                while (i < pp_line_len &&
                       (pp_line[i] == ' ' || pp_line[i] == '\t'))
                    i++;
                int paren = 0;
                if (i < pp_line_len && pp_line[i] == '(') {
                    paren = 1;
                    i++;
                    while (i < pp_line_len &&
                           (pp_line[i] == ' ' || pp_line[i] == '\t'))
                        i++;
                }
                if (i >= pp_line_len || !is_ident_start(pp_line[i])) {
                    errmsg = "defined には名前が必要です";
                    return 0;
                }
                int ns = i;
                while (i < pp_line_len && is_ident_char(pp_line[i]))
                    i++;
                int on = find_define(pp_line + ns, i - ns) >= 0;
                while (i < pp_line_len &&
                       (pp_line[i] == ' ' || pp_line[i] == '\t'))
                    i++;
                if (paren) {
                    if (i >= pp_line_len || pp_line[i] != ')') {
                        errmsg = "defined(名前) の ) がありません";
                        return 0;
                    }
                    i++;
                }
                pp_stage[n++] = ' ';
                pp_stage[n++] = on ? '1' : '0';
                pp_stage[n++] = ' ';
                continue;
            }
            for (int k = s; k < i; k++)
                pp_stage[n++] = pp_line[k];
            continue;
        }
        pp_stage[n++] = c;
        i++;
    }
    pp_stage[n] = '\0';
    return 1;
}

static void pp_skip(void) {
    for (;;) {
        while (pp_i < pp_len &&
               (pp_s[pp_i] == ' ' || pp_s[pp_i] == '\t' ||
                pp_s[pp_i] == '\r' || pp_s[pp_i] == '\n'))
            pp_i++;
        if (pp_i + 1 < pp_len && pp_s[pp_i] == '/' &&
            pp_s[pp_i + 1] == '*') {
            pp_i += 2;
            while (pp_i + 1 < pp_len &&
                   !(pp_s[pp_i] == '*' && pp_s[pp_i + 1] == '/'))
                pp_i++;
            pp_i += 2;
            continue;
        }
        if (pp_i + 1 < pp_len && pp_s[pp_i] == '/' &&
            pp_s[pp_i + 1] == '/') {
            while (pp_i < pp_len && pp_s[pp_i] != '\n')
                pp_i++;
            continue;
        }
        break;
    }
}

static int pp_peek(void) {
    pp_skip();
    if (pp_i >= pp_len)
        return 0;
    return pp_s[pp_i];
}

/* 2文字の演算子があれば食べて 1 */
static int pp_op2(char a, char b) {
    pp_skip();
    if (pp_i + 1 < pp_len && pp_s[pp_i] == a && pp_s[pp_i + 1] == b) {
        pp_i += 2;
        return 1;
    }
    return 0;
}

static long pp_parse_cond(int eval);

/* 整数リテラル (10進・8進・16進・2進、u/l 接尾辞) と
 * 文字定数。あふれは 64 ビットで回す */
static long pp_number(void) {
    unsigned long v = 0;
    int uns = 0;
    if (pp_s[pp_i] == '\'') {
        pp_i++;
        if (pp_i >= pp_len || pp_s[pp_i] == '\'') {
            pp_err = 1;
            return 0;
        }
        while (pp_i < pp_len && pp_s[pp_i] != '\'') {
            long ch;
            if (pp_s[pp_i] == '\\') {
                pp_i++;
                if (pp_i >= pp_len) {
                    pp_err = 1;
                    return 0;
                }
                char e = pp_s[pp_i];
                if (e == 'n') { ch = 10; pp_i++; }
                else if (e == 't') { ch = 9; pp_i++; }
                else if (e == 'r') { ch = 13; pp_i++; }
                else if (e == 'a') { ch = 7; pp_i++; }
                else if (e == 'b') { ch = 8; pp_i++; }
                else if (e == 'f') { ch = 12; pp_i++; }
                else if (e == 'v') { ch = 11; pp_i++; }
                else if (e == 'x') {
                    pp_i++;
                    ch = 0;
                    int any = 0;
                    while (pp_i < pp_len) {
                        char h = pp_s[pp_i];
                        int d;
                        if (h >= '0' && h <= '9') d = h - '0';
                        else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
                        else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
                        else break;
                        ch = ch * 16 + d;
                        any = 1;
                        pp_i++;
                    }
                    if (!any)
                        pp_err = 1;
                } else if (e >= '0' && e <= '7') {
                    ch = 0;
                    int cnt = 0;
                    while (cnt < 3 && pp_i < pp_len &&
                           pp_s[pp_i] >= '0' && pp_s[pp_i] <= '7') {
                        ch = ch * 8 + (pp_s[pp_i] - '0');
                        pp_i++;
                        cnt++;
                    }
                } else {
                    ch = e;
                    pp_i++;
                }
            } else {
                ch = (unsigned char)pp_s[pp_i];
                pp_i++;
            }
            v = (v << 8) + (unsigned long)ch;
        }
        if (pp_i >= pp_len) {
            pp_err = 1;
            return 0;
        }
        pp_i++;
        pp_uns = 0;
        return (long)v;
    }
    if (pp_s[pp_i] == '0' && pp_i + 1 < pp_len &&
        (pp_s[pp_i + 1] == 'x' || pp_s[pp_i + 1] == 'X')) {
        pp_i += 2;
        int any = 0;
        while (pp_i < pp_len) {
            char h = pp_s[pp_i];
            int d;
            if (h >= '0' && h <= '9') d = h - '0';
            else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
            else break;
            v = v * 16 + (unsigned long)d;
            any = 1;
            pp_i++;
        }
        if (!any)
            pp_err = 1;
    } else if (pp_s[pp_i] == '0' && pp_i + 1 < pp_len &&
               (pp_s[pp_i + 1] == 'b' || pp_s[pp_i + 1] == 'B')) {
        pp_i += 2;
        int any = 0;
        while (pp_i < pp_len &&
               (pp_s[pp_i] == '0' || pp_s[pp_i] == '1')) {
            v = v * 2 + (unsigned long)(pp_s[pp_i] - '0');
            any = 1;
            pp_i++;
        }
        if (!any)
            pp_err = 1;
    } else if (pp_s[pp_i] == '0') {
        while (pp_i < pp_len && pp_s[pp_i] >= '0' &&
               pp_s[pp_i] <= '7') {
            v = v * 8 + (unsigned long)(pp_s[pp_i] - '0');
            pp_i++;
        }
    } else {
        while (pp_i < pp_len && pp_s[pp_i] >= '0' &&
               pp_s[pp_i] <= '9') {
            v = v * 10 + (unsigned long)(pp_s[pp_i] - '0');
            pp_i++;
        }
    }
    while (pp_i < pp_len) {
        char c = pp_s[pp_i];
        if (c == 'u' || c == 'U') {
            uns = 1;
            pp_i++;
        } else if (c == 'l' || c == 'L') {
            pp_i++;
        } else
            break;
    }
    if (pp_i < pp_len &&
        (is_ident_char(pp_s[pp_i]) || pp_s[pp_i] == '.'))
        pp_err = 1;
    pp_uns = uns;
    return (long)v;
}

static long pp_parse_primary(int eval) {
    int c = pp_peek();
    if (c == '(') {
        pp_i++;
        long v = pp_parse_cond(eval);
        if (pp_peek() != ')') {
            pp_err = 1;
            return 0;
        }
        pp_i++;
        return v;
    }
    if ((c >= '0' && c <= '9') || c == '\'')
        return pp_number();
    if (is_ident_start((char)c)) {
        /* 展開後に残った識別子は 0 (C17 6.10.1)。
         * sizeof もここに来て、後ろの ( で式の
         * 読み取りエラーになる */
        while (pp_i < pp_len && is_ident_char(pp_s[pp_i]))
            pp_i++;
        pp_uns = 0;
        return 0;
    }
    pp_err = 1;
    return 0;
}

static long pp_parse_unary(int eval) {
    int c = pp_peek();
    if (c == '!' || c == '~' || c == '-' || c == '+') {
        pp_i++;
        if (pp_i < pp_len && pp_s[pp_i] == c && (c == '+' || c == '-')) {
            pp_err = 1;
            return 0;
        }
        long v = pp_parse_unary(eval);
        if (c == '!') {
            pp_uns = 0;
            return v == 0;
        }
        if (c == '~')
            return ~v;
        if (c == '-')
            return -v;
        return v;
    }
    return pp_parse_primary(eval);
}

static long pp_parse_mul(int eval) {
    long v = pp_parse_unary(eval);
    int u = pp_uns;
    for (;;) {
        int c = pp_peek();
        if (c != '*' && c != '/' && c != '%')
            break;
        pp_i++;
        long r = pp_parse_unary(eval);
        int ru = pp_uns;
        int both_u = u || ru;
        if (c == '*') {
            v = (long)((unsigned long)v * (unsigned long)r);
        } else {
            if (r == 0) {
                if (eval)
                    pp_err = 2;
                v = 0;
            } else if (both_u) {
                if (c == '/')
                    v = (long)((unsigned long)v / (unsigned long)r);
                else
                    v = (long)((unsigned long)v % (unsigned long)r);
            } else if (v < 0 && (v << 1) == 0 && r == -1) {
                v = c == '/' ? v : 0;
            } else if (c == '/') {
                v = v / r;
            } else {
                v = v % r;
            }
        }
        u = both_u;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_add(int eval) {
    long v = pp_parse_mul(eval);
    int u = pp_uns;
    for (;;) {
        int c = pp_peek();
        if (c != '+' && c != '-')
            break;
        pp_i++;
        long r = pp_parse_mul(eval);
        int ru = pp_uns;
        if (c == '+')
            v = (long)((unsigned long)v + (unsigned long)r);
        else
            v = (long)((unsigned long)v - (unsigned long)r);
        u = u || ru;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_shift(int eval) {
    long v = pp_parse_add(eval);
    int u = pp_uns;
    for (;;) {
        int left;
        if (pp_op2('<', '<'))
            left = 1;
        else if (pp_op2('>', '>'))
            left = 0;
        else
            break;
        long r = pp_parse_add(eval);
        int n = (int)(r & 63);
        if (left)
            v = (long)((unsigned long)v << n);
        else if (u)
            v = (long)((unsigned long)v >> n);
        else
            v = v >> n;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_rel(int eval) {
    long v = pp_parse_shift(eval);
    int u = pp_uns;
    for (;;) {
        int op = 0;
        if (pp_op2('<', '='))
            op = 1;
        else if (pp_op2('>', '='))
            op = 2;
        else if (pp_peek() == '<') {
            pp_i++;
            op = 3;
        } else if (pp_peek() == '>') {
            pp_i++;
            op = 4;
        } else
            break;
        long r = pp_parse_shift(eval);
        int ru = pp_uns;
        int res;
        if (u || ru) {
            unsigned long a = (unsigned long)v;
            unsigned long b = (unsigned long)r;
            if (op == 1) res = a <= b;
            else if (op == 2) res = a >= b;
            else if (op == 3) res = a < b;
            else res = a > b;
        } else {
            if (op == 1) res = v <= r;
            else if (op == 2) res = v >= r;
            else if (op == 3) res = v < r;
            else res = v > r;
        }
        v = res;
        u = 0;
    }
    pp_uns = 0;
    return v;
}

static long pp_parse_eq(int eval) {
    long v = pp_parse_rel(eval);
    for (;;) {
        int op;
        if (pp_op2('=', '='))
            op = 1;
        else if (pp_op2('!', '='))
            op = 0;
        else
            break;
        long r = pp_parse_rel(eval);
        v = op ? (v == r) : (v != r);
    }
    pp_uns = 0;
    return v;
}

static long pp_parse_bitand(int eval) {
    long v = pp_parse_eq(eval);
    int u = pp_uns;
    for (;;) {
        pp_skip();
        if (pp_i >= pp_len || pp_s[pp_i] != '&' ||
            (pp_i + 1 < pp_len && pp_s[pp_i + 1] == '&'))
            break;
        pp_i++;
        long r = pp_parse_eq(eval);
        int ru = pp_uns;
        v = v & r;
        u = u || ru;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_xor(int eval) {
    long v = pp_parse_bitand(eval);
    int u = pp_uns;
    while (pp_peek() == '^') {
        pp_i++;
        long r = pp_parse_bitand(eval);
        int ru = pp_uns;
        v = v ^ r;
        u = u || ru;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_bitor(int eval) {
    long v = pp_parse_xor(eval);
    int u = pp_uns;
    for (;;) {
        pp_skip();
        if (pp_i >= pp_len || pp_s[pp_i] != '|' ||
            (pp_i + 1 < pp_len && pp_s[pp_i + 1] == '|'))
            break;
        pp_i++;
        long r = pp_parse_xor(eval);
        int ru = pp_uns;
        v = v | r;
        u = u || ru;
    }
    pp_uns = u;
    return v;
}

static long pp_parse_and(int eval) {
    long v = pp_parse_bitor(eval);
    while (pp_op2('&', '&')) {
        long r = pp_parse_bitor(eval && v != 0);
        v = (v != 0 && r != 0);
    }
    pp_uns = 0;
    return v;
}

static long pp_parse_or(int eval) {
    long v = pp_parse_and(eval);
    while (pp_op2('|', '|')) {
        long r = pp_parse_and(eval && v == 0);
        v = (v != 0 || r != 0);
    }
    pp_uns = 0;
    return v;
}

static long pp_parse_cond(int eval) {
    long v = pp_parse_or(eval);
    int u = pp_uns;
    if (pp_peek() != '?') {
        pp_uns = u;
        return v;
    }
    pp_i++;
    long a = pp_parse_cond(eval && v != 0);
    int au = pp_uns;
    if (pp_peek() != ':') {
        pp_err = 1;
        return 0;
    }
    pp_i++;
    long b = pp_parse_cond(eval && v == 0);
    int bu = pp_uns;
    pp_uns = au || bu;
    return v != 0 ? a : b;
}

/* src の位置 j から行末までの式を評価する。
 * 結果 (0 か 1) を *result へ。成功したら 1。
 * 行末の位置は pp_line_end に残る */
static int eval_if_expr(char *src, int j, int *result) {
    if (!pp_collect(src, j))
        return 0;
    if (!pp_defined_pass())
        return 0;
    /* マクロ展開: exp_buf へ書いて取り戻す
     * (実引数の事前展開と同じ手口) */
    int slen = 0;
    while (pp_stage[slen] != '\0')
        slen++;
    int mark = exp_len;
    if (!expand_fragment(pp_stage, slen, 0))
        return 0;
    int elen = exp_len - mark;
    if (elen > 4095) {
        exp_len = mark;
        errmsg = "#if の式が長すぎます";
        return 0;
    }
    for (int k = 0; k < elen; k++)
        pp_final[k] = exp_buf[mark + k];
    pp_final[elen] = '\0';
    exp_len = mark;
    pp_s = pp_final;
    pp_i = 0;
    pp_len = elen;
    pp_err = 0;
    pp_uns = 0;
    long v = pp_parse_cond(1);
    pp_skip();
    if (pp_err == 2) {
        errmsg = "#if の式で 0 除算しています";
        return 0;
    }
    if (pp_err || pp_i != pp_len) {
        errmsg = "#if の式が読めません";
        return 0;
    }
    *result = v != 0;
    return 1;
}

/* 指令行の中の空白とブロックコメントを読み飛ばす。
 * コメントは空白1つと同じ扱い (C17 5.1.1.2 翻訳
 * フェーズ3) なので、複数行にまたがるコメントの
 * 中の改行は指令行の終わりにならず、コメントが
 * 閉じた行の残りも同じ指令に属する (BDB 段6:
 * hash.h の #define NCACHED 32 の行内コメント)。
 * // コメントは行末までなので、ここでは飛ばさない。
 * 閉じていないブロックコメントはエラーで -1 */
static int pp_skip_inline(char *src, int j) {
    for (;;) {
        while (src[j] == ' ' || src[j] == '\t' || src[j] == '\r')
            j++;
        if (src[j] != '/' || src[j + 1] != '*')
            return j;
        j += 2;
        while (src[j] != '\0' &&
               !(src[j] == '*' && src[j + 1] == '/'))
            j++;
        if (src[j] == '\0') {
            errmsg = "ブロックコメントが閉じていません";
            return -1;
        }
        j += 2;
    }
}

/* 指令行の終わり (改行かファイル末尾の位置) を返す。
 * ブロックコメントの中の改行は終わりではなく、
 * 文字列・文字リテラル・// コメントの中の
 * コメントの始まりは数えない。閉じていない
 * ブロックコメントはエラーで -1 */
static int pp_directive_end(char *src, int j) {
    while (src[j] != '\0' && src[j] != '\n') {
        if (src[j] == '/' && src[j + 1] == '*') {
            j = pp_skip_inline(src, j);
            if (j < 0)
                return -1;
            continue;
        }
        if (src[j] == '/' && src[j + 1] == '/') {
            while (src[j] != '\0' && src[j] != '\n')
                j++;
            break;
        }
        if (src[j] == '"' || src[j] == '\'') {
            int q = src[j];
            j++;
            while (src[j] != '\0' && src[j] != q &&
                   src[j] != '\n') {
                if (src[j] == '\\' && src[j + 1] != '\0' &&
                    src[j + 1] != '\n')
                    j++;
                j++;
            }
            if (src[j] == q)
                j++;
            continue;
        }
        j++;
    }
    return j;
}

/* 前処理の本体: 1つのテキストを走査し、#define の展開と
 * #ifdef 等の枝選びをしながら exp_buf へ書く。#include は
 * do_include 経由でこの関数を再帰に呼ぶ。成功したら 1 */
static int expand_text(char *src, char *dir, int depth) {
    /* このファイルに入った時点の条件の段数。ファイルの
     * 中で開いた #ifdef は、そのファイルの中で閉じる
     * こと (チェックは関数の終わりで) */
    int cond_base = cond_n;
    int i = 0;
    int sol = 1;  /* 行頭 (その行にまだ空白しか無い) か */
    int in_comment = 0;  /* ブロックコメントの中か (v18) */
    while (src[i] != '\0') {
        if (sol && !in_comment) {
            /* 行頭の空白とコメントの先が # なら指令行と
             * して処理する (コメントは空白1つと同じ
             * 扱いなので、その後ろの # も行頭の指令)。
             * # でなければ通常の文字として写す側へ
             * 落とすので、先読みだけして i は動かさない。
             * 閉じていないコメントは通常側でエラーに
             * なる形に任せる */
            int j = pp_skip_inline(src, i);
            if (j >= 0 && src[j] == '#') {
                j = pp_skip_inline(src, j + 1);
                if (j < 0)
                    return 0;
                if (kw_eq(src, j, "if", 2)) {
                    /* #if 式 (段0、C17 6.10.1)。親が無効な
                     * 範囲では式を評価しない */
                    int parent = cond_active();
                    int on = 0;
                    if (parent) {
                        if (!eval_if_expr(src, j + 2, &on))
                            return 0;
                        j = pp_line_end;
                    }
                    if (cond_n >= 32) {
                        errmsg = "#ifdef の入れ子が深すぎます";
                        return 0;
                    }
                    cond_parent[cond_n] = parent;
                    cond_on[cond_n] = parent && on;
                    cond_taken[cond_n] = parent && on;
                    cond_else[cond_n] = 0;
                    cond_n++;
                } else if (kw_eq(src, j, "ifdef", 5) ||
                    kw_eq(src, j, "ifndef", 6)) {
                    int negate = kw_eq(src, j, "ifndef", 6);
                    int parent = cond_active();
                    int on = 0;
                    if (parent) {
                        j += negate ? 6 : 5;
                        j = pp_skip_inline(src, j);
                        if (j < 0)
                            return 0;
                        if (!is_ident_start(src[j])) {
                            errmsg = "#ifdef には名前が必要です";
                            return 0;
                        }
                        int ns = j;
                        while (is_ident_char(src[j]))
                            j++;
                        on = find_define(src + ns, j - ns) >= 0;
                        if (negate)
                            on = !on;
                    }
                    if (cond_n >= 32) {
                        errmsg = "#ifdef の入れ子が深すぎます";
                        return 0;
                    }
                    cond_parent[cond_n] = parent;
                    cond_on[cond_n] = parent && on;
                    cond_taken[cond_n] = parent && on;
                    cond_else[cond_n] = 0;
                    cond_n++;
                } else if (kw_eq(src, j, "elif", 4)) {
                    /* #elif 式 (段0)。親が有効で、まだ有効な
                     * 枝が来ておらず、#else を見ていない
                     * ときだけ式を評価する。それ以外は
                     * 式を読まない (壊れていても止まらない) */
                    if (cond_n == 0) {
                        errmsg = "#elif に対応する #if がありません";
                        return 0;
                    }
                    if (cond_else[cond_n - 1]) {
                        errmsg = "#else の後ろに #elif は書けません";
                        return 0;
                    }
                    int on = 0;
                    if (cond_parent[cond_n - 1] &&
                        !cond_taken[cond_n - 1]) {
                        if (!eval_if_expr(src, j + 4, &on))
                            return 0;
                        j = pp_line_end;
                        cond_on[cond_n - 1] = on;
                        if (on)
                            cond_taken[cond_n - 1] = 1;
                    } else {
                        cond_on[cond_n - 1] = 0;
                    }
                } else if (kw_eq(src, j, "else", 4)) {
                    if (cond_n == 0) {
                        errmsg = "#else に対応する #ifdef がありません";
                        return 0;
                    }
                    if (cond_else[cond_n - 1]) {
                        errmsg = "#else が重なっています";
                        return 0;
                    }
                    cond_else[cond_n - 1] = 1;
                    cond_on[cond_n - 1] =
                        cond_parent[cond_n - 1] &&
                        !cond_taken[cond_n - 1];
                    cond_taken[cond_n - 1] = 1;
                } else if (kw_eq(src, j, "endif", 5)) {
                    if (cond_n == 0) {
                        errmsg = "#endif に対応する #ifdef がありません";
                        return 0;
                    }
                    cond_n--;
                } else if (kw_eq(src, j, "define", 6)) {
                    /* 有効な範囲の中の #define だけを登録する */
                    if (cond_active()) {
                        j += 6;
                        j = pp_skip_inline(src, j);
                        if (j < 0)
                            return 0;
                        if (!is_ident_start(src[j])) {
                            errmsg = "#define には名前が必要です";
                            return 0;
                        }
                        int ns = j;
                        while (is_ident_char(src[j]))
                            j++;
                        int nlen = j - ns;
                        if (pp_word_eq(src, ns, nlen,
                                       "__VA_ARGS__") ||
                            pp_word_eq(src, ns, nlen,
                                       "__VA_OPT__")) {
                            errmsg = "__VA_ARGS__ / __VA_OPT__ はマクロ名にできません";
                            return 0;
                        }
                        /* 関数マクロ: 名前の直後の (引数, ...)
                         * (空白を挟むとオブジェクト形式) */
                        int nparams = -1;
                        int variadic = 0;
                        int plens[8];
                        if (src[j] == '(') {
                            nparams = 0;
                            j++;
                            for (;;) {
                                j = pp_skip_inline(src, j);
                                if (j < 0)
                                    return 0;
                                if (src[j] == ')') {
                                    j++;
                                    break;
                                }
                                if (nparams >= 8) {
                                    errmsg = "#define の引数が多すぎます";
                                    return 0;
                                }
                                if (src[j] == '.') {
                                    /* 可変長 (段2、C17 6.10.3):
                                     * ... は最後に置き、
                                     * __VA_ARGS__ の枠として
                                     * 引数の並びに足す */
                                    if (src[j + 1] != '.' ||
                                        src[j + 2] != '.') {
                                        errmsg = "#define の引数は名前か ... で書きます";
                                        return 0;
                                    }
                                    j += 3;
                                    char *va = "__VA_ARGS__";
                                    for (int k = 0; k < 11; k++)
                                        pp_pnames[nparams * 64 + k] =
                                            va[k];
                                    plens[nparams] = 11;
                                    nparams++;
                                    variadic = 1;
                                    j = pp_skip_inline(src, j);
                                    if (j < 0)
                                        return 0;
                                    if (src[j] != ')') {
                                        errmsg = "... は #define の引数の最後に書きます";
                                        return 0;
                                    }
                                    j++;
                                    break;
                                }
                                if (!is_ident_start(src[j])) {
                                    errmsg = "#define の引数は名前で書きます";
                                    return 0;
                                }
                                int ps = j;
                                while (is_ident_char(src[j]))
                                    j++;
                                int plen = j - ps;
                                if (plen > 63) {
                                    errmsg = "#define の引数名が長すぎます";
                                    return 0;
                                }
                                if (pp_word_eq(src, ps, plen,
                                               "__VA_ARGS__") ||
                                    pp_word_eq(src, ps, plen,
                                               "__VA_OPT__")) {
                                    errmsg = "__VA_ARGS__ / __VA_OPT__ は引数名にできません";
                                    return 0;
                                }
                                for (int k = 0; k < plen; k++)
                                    pp_pnames[nparams * 64 + k] =
                                        src[ps + k];
                                plens[nparams] = plen;
                                nparams++;
                                j = pp_skip_inline(src, j);
                                if (j < 0)
                                    return 0;
                                if (src[j] == '.') {
                                    errmsg = "名前付き可変長マクロは対応していません";
                                    return 0;
                                }
                                if (src[j] == ',') {
                                    j++;
                                    continue;
                                }
                                if (src[j] == ')') {
                                    j++;
                                    break;
                                }
                                errmsg = "#define の引数は , か ) で区切ります";
                                return 0;
                            }
                        }
                        j = pp_skip_inline(src, j);
                        if (j < 0)
                            return 0;
                        /* 置き換えを集める。コメントは空白
                         * 1つに置き換える (翻訳フェーズ3)。
                         * ブロックコメントは複数行にまた
                         * がってもよく、その中の改行は本体の
                         * 終わりにならず、閉じた行の残りも
                         * 本体に入る。// コメントは行末まで
                         * で本体に入らない。文字列・文字
                         * リテラルの中のコメントの始まりは
                         * 数えない。コメントの長さは本体の
                         * 上限に数えない */
                        char tbuf[512];
                        int tlen = 0;
                        int tlong = 0;
                        while (src[j] != '\0' && src[j] != '\n') {
                            if (src[j] == '/' && src[j + 1] == '*') {
                                if (tlen < 511)
                                    tbuf[tlen++] = ' ';
                                j = pp_skip_inline(src, j);
                                if (j < 0)
                                    return 0;
                                continue;
                            }
                            if (src[j] == '/' && src[j + 1] == '/') {
                                while (src[j] != '\0' &&
                                       src[j] != '\n')
                                    j++;
                                break;
                            }
                            if (src[j] == '"' || src[j] == '\'') {
                                int q = src[j];
                                if (tlen < 511)
                                    tbuf[tlen++] = src[j];
                                else
                                    tlong = 1;
                                j++;
                                while (src[j] != '\0' &&
                                       src[j] != '\n') {
                                    int c = src[j];
                                    if (tlen < 511)
                                        tbuf[tlen++] = c;
                                    else
                                        tlong = 1;
                                    j++;
                                    if (c == '\\' &&
                                        src[j] != '\0' &&
                                        src[j] != '\n') {
                                        if (tlen < 511)
                                            tbuf[tlen++] = src[j];
                                        else
                                            tlong = 1;
                                        j++;
                                        continue;
                                    }
                                    if (c == q)
                                        break;
                                }
                                continue;
                            }
                            if (tlen < 511)
                                tbuf[tlen++] = src[j];
                            else if (src[j] != ' ' && src[j] != '\t' &&
                                     src[j] != '\r')
                                tlong = 1;
                            j++;
                        }
                        if (tlong) {
                            errmsg = "#define の置き換えが長すぎます";
                            return 0;
                        }
                        while (tlen > 0 && (tbuf[tlen - 1] == ' ' ||
                                            tbuf[tlen - 1] == '\t' ||
                                            tbuf[tlen - 1] == '\r'))
                            tlen--;
                        if (!add_define(src + ns, nlen, tbuf, tlen,
                                        nparams, pp_pnames, plens,
                                        variadic))
                            return 0;
                    }
                } else if (kw_eq(src, j, "undef", 5)) {
                    /* #undef 名前 (段0、C17 6.10.3.5)。
                     * 有効な範囲の中だけ効く */
                    if (cond_active()) {
                        j += 5;
                        j = pp_skip_inline(src, j);
                        if (j < 0)
                            return 0;
                        if (!is_ident_start(src[j])) {
                            errmsg = "#undef には名前が必要です";
                            return 0;
                        }
                        int ns = j;
                        while (is_ident_char(src[j]))
                            j++;
                        undef_define(src + ns, j - ns);
                    }
                } else if (kw_eq(src, j, "include", 7)) {
                    /* 有効な範囲の中の #include だけが
                     * ファイルを読む (v51) */
                    if (cond_active()) {
                        j += 7;
                        j = pp_skip_inline(src, j);
                        if (j < 0)
                            return 0;
                        int angled = 0;
                        if (src[j] == '<') {
                            angled = 1;
                        } else if (src[j] != '"') {
                            errmsg = "#include には \"...\" か <...> でパスを書きます";
                            return 0;
                        }
                        j++;
                        int ps = j;
                        char term = angled ? '>' : '"';
                        while (src[j] != '\0' && src[j] != '\n' &&
                               src[j] != term)
                            j++;
                        if (src[j] != term) {
                            errmsg = "#include のパスが閉じていません";
                            return 0;
                        }
                        int plen = j - ps;
                        if (plen == 0 || plen >= 256) {
                            errmsg = "#include のパスが長すぎます";
                            return 0;
                        }
                        for (int k = 0; k < plen; k++)
                            inc_path[k] = src[ps + k];
                        inc_path[plen] = '\0';
                        j++;  /* 閉じ記号の後ろから残りを読む */
                        if (!do_include(dir, depth, angled))
                            return 0;
                    }
                } else if (cond_active()) {
                    errmsg = "# で始まる行は #define / #undef / #if / #ifdef / #ifndef / #elif / #else / #endif / #include だけが使えます";
                    return 0;
                }
                /* 指令行そのものは出力しない。行末まで進み、
                 * 改行だけ残す (行の区切りを保つため)。
                 * 残りに複数行コメントがあれば、その中の
                 * 改行は行末ではない (段6)。無効な範囲
                 * での知らない指令も同じ形で読み飛ばす */
                j = pp_directive_end(src, j);
                if (j < 0)
                    return 0;
                i = j;
                if (src[i] == '\n') {
                    exp_ch('\n');
                    i++;
                }
                sol = 1;
                continue;
            }
        }
        if (!cond_active()) {
            /* 無効な範囲: 行末まで読み飛ばす。ブロックコメントの
             * 中にある行頭は指令に見せない (状態だけ追う) */
            while (src[i] != '\0' && src[i] != '\n') {
                if (in_comment) {
                    if (src[i] == '*' && src[i + 1] == '/') {
                        in_comment = 0;
                        i += 2;
                    } else {
                        i++;
                    }
                } else if (src[i] == '/' && src[i + 1] == '*') {
                    in_comment = 1;
                    i += 2;
                } else if (src[i] == '/' && src[i + 1] == '/') {
                    break;
                } else if (src[i] == '"' || src[i] == '\'') {
                    /* リテラルの中はコメントの始まりを
                     * 探さない (v27、アクティブ側と同じ) */
                    int q = src[i];
                    i++;
                    while (src[i] != '\0' && src[i] != q &&
                           src[i] != '\n') {
                        if (src[i] == '\\' && src[i + 1] != '\0')
                            i++;
                        i++;
                    }
                    if (src[i] == q)
                        i++;
                } else {
                    i++;
                }
            }
            while (src[i] != '\0' && src[i] != '\n')
                i++;
            if (src[i] == '\n') {
                exp_ch('\n');
                i++;
            }
            sol = 1;
            continue;
        }
        if (in_comment) {
            /* ブロックコメントの中: そのまま写すだけ。
             * 行頭に # があっても指令として扱わない */
            if (src[i] == '*' && src[i + 1] == '/') {
                exp_ch('*');
                exp_ch('/');
                i += 2;
                in_comment = 0;
                sol = 0;
                continue;
            }
            exp_ch(src[i]);
            if (src[i] == '\n')
                sol = 1;
            else if (src[i] != ' ' && src[i] != '\t' &&
                     src[i] != '\r')
                sol = 0;
            i++;
            continue;
        }
        /* 通常の文字: 文字列とコメントを守りながら写す */
        char c = src[i];
        if (c == '"') {
            /* 文字列の中は置き換えない */
            exp_ch(c);
            i++;
            while (src[i] != '\0' && src[i] != '"') {
                if (src[i] == '\\' && src[i + 1] != '\0') {
                    exp_ch(src[i]);
                    i++;
                }
                exp_ch(src[i]);
                i++;
            }
            if (src[i] == '"') {
                exp_ch('"');
                i++;
            }
            sol = 0;
            continue;
        }
        if (c == '\'') {
            /* 文字リテラル (v27): 文字列と同じく中身を
             * 守る。これが無いと '"' (ダブルクォートの
             * 文字リテラル) の " で「文字列が始まった」
             * と誤認し、その先のコメント判定や行頭の
             * 状態が壊れる。iwac 自身のソース (字句解析
             * の文字比較) を前処理して初めて発覚した */
            exp_ch(c);
            i++;
            while (src[i] != '\0' && src[i] != '\'') {
                if (src[i] == '\\' && src[i + 1] != '\0') {
                    exp_ch(src[i]);
                    i++;
                }
                exp_ch(src[i]);
                i++;
            }
            if (src[i] == '\'') {
                exp_ch('\'');
                i++;
            }
            sol = 0;
            continue;
        }
        if (c == '/' && src[i + 1] == '/') {
            /* コメントの中も置き換えない */
            while (src[i] != '\0' && src[i] != '\n') {
                exp_ch(src[i]);
                i++;
            }
            sol = 0;
            continue;
        }
        if (c == '/' && src[i + 1] == '*') {
            /* ブロックコメントの始まり: 中身はそのまま写す。
             * 中の行頭の # を指令と間違えないよう印を付ける */
            exp_ch('/');
            exp_ch('*');
            i += 2;
            in_comment = 1;
            sol = 0;
            continue;
        }
        if (is_ident_start(c)) {
            /* 単語: define 済みなら置き換える */
            int s = i;
            while (is_ident_char(src[i]))
                i++;
            int len = i - s;
            int d = find_define(src + s, len);
            if (d >= 0 && def_nparams[d] < 0) {
                if (!expand_macro(d, 0, 0))
                    return 0;
            } else if (d >= 0) {
                /* 関数マクロ: 呼び出しの範囲を数えて
                 * 断片として展開する */
                int j = i;
                for (;;) {
                    while (src[j] == ' ' || src[j] == '\t' ||
                           src[j] == '\n' || src[j] == '\r')
                        j++;
                    if (src[j] != '/' || src[j + 1] != '*')
                        break;
                    j = pp_skip_inline(src, j);
                    if (j < 0)
                        return 0;
                }
                if (src[j] != '(') {
                    exp_str(src + s, len);
                } else {
                    int pdepth = 0;
                    int k = j;
                    while (src[k] != '\0') {
                        char ch = src[k];
                        if (ch == '/' && src[k + 1] == '*') {
                            /* コメントの中の括弧は数えない */
                            k = pp_skip_inline(src, k);
                            if (k < 0)
                                return 0;
                            continue;
                        }
                        if (ch == '/' && src[k + 1] == '/') {
                            while (src[k] != '\0' &&
                                   src[k] != '\n')
                                k++;
                            continue;
                        }
                        if (ch == '"' || ch == '\'') {
                            k++;
                            while (src[k] != '\0' && src[k] != ch) {
                                if (src[k] == '\\' && src[k + 1] != '\0')
                                    k++;
                                k++;
                            }
                            if (src[k] != '\0')
                                k++;
                            continue;
                        }
                        if (ch == '(')
                            pdepth++;
                        else if (ch == ')') {
                            pdepth--;
                            if (pdepth == 0) {
                                k++;
                                break;
                            }
                        }
                        k++;
                    }
                    if (!expand_fragment(src + s, k - s, 0))
                        return 0;
                    i = k;
                }
            } else
                exp_str(src + s, len);
            sol = 0;
            continue;
        }
        exp_ch(c);
        i++;
        if (c == '\n')
            sol = 1;
        else if (c != ' ' && c != '\t' && c != '\r')
            sol = 0;
    }
    if (cond_n != cond_base) {
        if (depth == 0)
            errmsg = "#endif が足りません";
        else
            errmsg = "#ifdef / #endif の対応がファイルの中で閉じていません";
        return 0;
    }
    if (depth > 0 && in_comment) {
        errmsg = "ブロックコメントが閉じていません";
        return 0;
    }
    return 1;
}

/* コマンドラインの -D / -U を書いた順に効かせる
 * (段3)。-D名前 は 1、-D名前=値 は値を置き換えに、
 * -D'F(x)=...' の関数マクロ形式 (可変長含む) も
 * 受ける。-U名前 は取り消しで、定義されていない
 * 名前でも何もしない (gcc 互換)。名前が識別子で
 * ないものはエラー。置き換えの上限 (511文字) と
 * 引数の上限 (8個) は #define と同じ */
static int apply_cmd_defines(void) {
    for (int i = 0; i < cmd_def_n; i++) {
        char *s = cmd_defs[i];
        int j = 0;
        if (!is_ident_start(s[j])) {
            errmsg = cmd_def_undef[i] ? "-U の名前が不正です"
                                      : "-D の名前が不正です";
            return 0;
        }
        while (is_ident_char(s[j]))
            j++;
        int nlen = j;
        if (cmd_def_undef[i]) {
            if (s[j] != '\0') {
                errmsg = "-U の名前が不正です";
                return 0;
            }
            undef_define(s, nlen);
            continue;
        }
        if (pp_word_eq(s, 0, nlen, "__VA_ARGS__") ||
            pp_word_eq(s, 0, nlen, "__VA_OPT__")) {
            errmsg = "__VA_ARGS__ / __VA_OPT__ はマクロ名にできません";
            return 0;
        }
        int nparams = -1;
        int variadic = 0;
        int plens[8];
        if (s[j] == '(') {
            nparams = 0;
            j++;
            for (;;) {
                j = pp_skip_inline(s, j);
                if (j < 0)
                    return 0;
                if (s[j] == ')') {
                    j++;
                    break;
                }
                if (nparams >= 8) {
                    errmsg = "#define の引数が多すぎます";
                    return 0;
                }
                if (s[j] == '.') {
                    if (s[j + 1] != '.' || s[j + 2] != '.') {
                        errmsg = "#define の引数は名前か ... で書きます";
                        return 0;
                    }
                    j += 3;
                    char *va = "__VA_ARGS__";
                    for (int k = 0; k < 11; k++)
                        pp_pnames[nparams * 64 + k] = va[k];
                    plens[nparams] = 11;
                    nparams++;
                    variadic = 1;
                    j = pp_skip_inline(s, j);
                    if (j < 0)
                        return 0;
                    if (s[j] != ')') {
                        errmsg = "... は #define の引数の最後に書きます";
                        return 0;
                    }
                    j++;
                    break;
                }
                if (!is_ident_start(s[j])) {
                    errmsg = "#define の引数は名前で書きます";
                    return 0;
                }
                int ps = j;
                while (is_ident_char(s[j]))
                    j++;
                int plen = j - ps;
                if (plen > 63) {
                    errmsg = "#define の引数名が長すぎます";
                    return 0;
                }
                if (pp_word_eq(s, ps, plen, "__VA_ARGS__") ||
                    pp_word_eq(s, ps, plen, "__VA_OPT__")) {
                    errmsg = "__VA_ARGS__ / __VA_OPT__ は引数名にできません";
                    return 0;
                }
                for (int k = 0; k < plen; k++)
                    pp_pnames[nparams * 64 + k] = s[ps + k];
                plens[nparams] = plen;
                nparams++;
                j = pp_skip_inline(s, j);
                if (j < 0)
                    return 0;
                if (s[j] == '.') {
                    errmsg = "名前付き可変長マクロは対応していません";
                    return 0;
                }
                if (s[j] == ',') {
                    j++;
                    continue;
                }
                if (s[j] == ')') {
                    j++;
                    break;
                }
                errmsg = "#define の引数は , か ) で区切ります";
                return 0;
            }
        }
        char *body;
        int blen;
        if (s[j] == '=') {
            body = s + j + 1;
            blen = 0;
            while (body[blen] != '\0')
                blen++;
        } else if (s[j] == '\0') {
            body = "1";
            blen = 1;
        } else {
            errmsg = "-D の書き方が不正です (-D名前 か -D名前=値)";
            return 0;
        }
        def_cmd_mode = 1;
        int ok = add_define(s, nlen, body, blen, nparams,
                            pp_pnames, plens, variadic);
        def_cmd_mode = 0;
        if (!ok)
            return 0;
    }
    return 1;
}

/* 前処理の入口: 状態を用意し、定義済みマクロを登録
 * してから本体 (expand_text) を回す。dir は最初の
 * ファイルのあるディレクトリ (#include の解決用) */
int expand_defines(char *src, char *dir) {
    ndef = 0;
    ndef_user = 0;
    exp_len = 0;
    exp_failed = 0;
    cond_n = 0;
    inc_used = 0;
    /* 定義済みマクロ (v18): __IWAC__ は常に、__KOSABA__ は
     * KosabaOS ターゲットのときに、1 として用意する */
    if (!add_define("__IWAC__", 8, "1", 1, -1, pp_pnames, pp_plens_dummy, 0))
        return 0;
    if (target_kosaba &&
        !add_define("__KOSABA__", 10, "1", 1, -1, pp_pnames, pp_plens_dummy, 0))
        return 0;
    /* 定義済みマクロは上限 (利用者分) の数に入れない */
    ndef_base = ndef;
    for (int i = 0; i < ndef; i++)
        def_alive[i] = 2;
    ndef_user = 0;
    /* コマンドラインの -D / -U (段3)。定義済み
     * マクロの後、ソースの前に書いた順に効かせる */
    if (!apply_cmd_defines())
        return 0;
    if (!expand_text(src, dir, 0))
        return 0;
    if (exp_failed) {
        errmsg = "展開後のソースが大きすぎます";
        return 0;
    }
    exp_buf[exp_len] = '\0';
    return 1;
}

