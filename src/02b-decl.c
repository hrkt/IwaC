#include "iwac.h"
static int parse_fptr_params(int ret_et, int ret_pl, int ret_st, int ret_fs, int *sig_out);
static int parse_struct_init(int base, int tag, int tail);
static int parse_member_init(int base, int mi, int tail);
static int parse_array_member_init(int base, int mi, int tail);
static int parse_string_member_init(int base, int mi, int tail);
static int parse_elem_init(int base, int mi, int idx, int tail);
static int init_zero_struct(int base, int tag, int tail);
static int init_zero_member(int base, int mi, int tail);
static int init_zero_elem(int base, int mi, int idx, int tail);

/* ================================================================
 * 第1層 parse (宣言まわり): 文の並び・typedef・構造体定義・宣言文
 *
 * 02-parse.c から分かれた断片 (v37)。文の並びを読む
 * parse_stmt_list、typedef (v36)、構造体の定義 (v37)、
 * 宣言文 parse_decl_stmt、定数式の評価 eval_const を置く。
 * 分けた理由は容量: 02-parse.c が大きくなり、断片
 * プロファイル (1MB) のソースバッファに TU
 * (decls.c + 断片) が収まらなくなったため。連結順は
 * 02-parse.c の直後で、decls.c の宣言順もそれに合わせる。
 * ================================================================ */

/* 文の並びを読む。in_brace が 1 のときは while の本体で、
 * '}' まで読んで '}' を消費する。0 のときはプログラムの
 * 頭から、最後の式か入力の終わりまで読む。
 * 読めたら先頭の文ノード (文が無ければ -1)、
 * 失敗したら -2 を返す (エラー理由は errmsg)。
 * プログラムの頭 (in_brace=0) では、最後の式に出会ったら
 * prog_final / prog_has_final に置いて終わる */
/* 上限入りのエラー文面 (確保時に cap から組み立てる) */
static char econ_big_msg[64];
static char arrpool_big_msg[80];

int parse_stmt_list(int in_brace) {
    int head = -1;
    int tail = -1;
    for (;;) {
        skip_spaces();
        if (in_brace) {
            if (*cur == '}') {
                cur++;
                return head;
            }
            if (*cur == '\0') {
                errmsg = "文の並びが } で閉じていません";
                return -2;
            }
        } else {
            if (*cur == '\0')
                return head;  /* 文だけのプログラムもよい */
        }
        if (*cur == ';') {
            /* 空文 (マクロ展開の { ... }; で出る) */
            cur++;
            continue;
        }
        /* 裸のブロック (v25): parse_stmt が本体を読む。
         * 並びは複数ノードの鎖で返るので、末尾も進める */
        if (*cur == '{') {
            int stmt = parse_stmt();
            if (stmt < 0)
                return -2;
            if (head < 0)
                head = stmt;
            else
                node_next[tail] = stmt;
            tail = stmt;
            while (node_next[tail] >= 0)
                tail = node_next[tail];
            continue;
        }
        /* '*' で始まる場合の先読み: 相手の後ろに '=' が
         * あればメモリ書き込み文、無ければ * で始まる式
         * (プログラムの最後の式) である。相手は変数か数
         * だけを試す (副作用の無い読み方しかしない) */
        if (*cur == '*') {
            char *save_star = cur;
            cur++;
            skip_spaces();
            int is_store = 0;
            if (in_brace) {
                /* 関数の本体の中では * で始まるものは
                 * 文として parse_stmt へ渡す
                 * (キャスト越し・要素・メンバ越しの
                 * 書き込みと式の文を全部受ける) */
                is_store = 1;
            } else if (in_brace && *cur == '(') {
                /* キャスト越しの書き込み文
                 * (*(int *)p = 42;、Berkeley DB
                 * 1.85 の *(u_int32_t *)dest = ...
                 * 2026-12-25)。相手が '(' で始まる
                 * 形は下の先読みで見分けられない
                 * ので、文として parse_stmt へ渡す
                 * (式の文としても読める) */
                is_store = 1;
            } else if (is_digit(*cur) || is_ident_start(*cur)) {
                int operand = parse_primary_node();
                if (operand >= 0) {
                    skip_spaces();
                    if ((cur[0] == '+' && cur[1] == '+') ||
                        (cur[0] == '-' && cur[1] == '-')) {
                        cur += 2;
                        skip_spaces();
                    }
                    if (*cur == '=' && cur[1] != '=')
                        is_store = 1;
                    if ((cur[1] == '=' && (*cur == '+' ||
                         *cur == '-' || *cur == '*' ||
                         *cur == '/' || *cur == '%' ||
                         *cur == '&' || *cur == '|' ||
                         *cur == '^')) ||
                        (cur[2] == '=' &&
                         ((cur[0] == '<' && cur[1] == '<') ||
                          (cur[0] == '>' && cur[1] == '>'))))
                        is_store = 1;  /* *先 op= 式 ; */
                }
            }
            cur = save_star;
            if (is_store) {
                int stmt = parse_stmt();
                if (stmt < 0)
                    return -2;
                if (head < 0)
                    head = stmt;
                else
                    node_next[tail] = stmt;
                tail = stmt;
                while (node_next[tail] >= 0)
                    tail = node_next[tail];
                continue;
            }
            /* 式だった。先読みを巻き戻して下へ進む */
        }
        /* ++ / -- で始まる文 (前置の増減文、v19) */
        if ((cur[0] == '+' && cur[1] == '+') ||
            (cur[0] == '-' && cur[1] == '-')) {
            int stmt = parse_stmt();
            if (stmt < 0)
                return -2;
            if (head < 0)
                head = stmt;
            else
                node_next[tail] = stmt;
            tail = stmt;
            continue;
        }
        /* ( で始まる文 (v75): (void)f(); のような
         * 式の文。関数の本体の中だけ (トップレベル
         * の ( は最後の式の形と紛れるため) */
        if (in_brace && *cur == '(') {
            int stmt = parse_stmt();
            if (stmt < 0)
                return -2;
            if (head < 0)
                head = stmt;
            else
                node_next[tail] = stmt;
            tail = stmt;
            continue;
        }
        /* 文の始まりかどうかを先読みする: 識別子で始まる場合、
         * 名前とその次第で「代入文・while・putc」のどれか、
         * それ以外 (式の始まり) もありうる */
        char *save = cur;
        if (is_ident_start(*cur)) {
            if (!parse_ident())
                return -2;
            if (ident_is("typedef")) {
                /* typedef はファイルの範囲だけ (v36)。
                 * 文ではないので並びには入れず、名簿への
                 * 登録だけして次へ進む */
                cur = save;
                if (in_brace) {
                    errmsg = "typedef は関数の外でだけ書けます";
                    return -2;
                }
                if (parse_typedef() < 0)
                    return -2;
                continue;
            }
            if (ident_is("struct") || ident_is("union")) {
                /* struct / union タグ { なら定義 (v37、
                 * union は v47)。struct タグ ; は前方
                 * 宣言で、タグを未完成のまま登録する
                 * だけ。それ以外 (struct タグ 名前 ; の
                 * 宣言など) は下の is_type の判定に委ねる */
                int is_union = ident_is("union");
                skip_spaces();
                int is_def = 0;
                int is_fwd = 0;
                if (parse_ident()) {
                    skip_spaces();
                    if (*cur == '{')
                        is_def = 1;
                    else if (*cur == ';')
                        is_fwd = 1;
                }
                cur = save;
                if (is_fwd) {
                    if (!parse_ident())  /* struct を読み直す */
                        return -2;
                    skip_spaces();
                    if (!parse_ident())
                        return -2;
                    int tg = register_struct_tag(ident_buf,
                                                 ident_len,
                                                 is_union);
                    if (tg < 0)
                        return -2;
                    if (is_union != (stag_union[tg] != 0)) {
                        errmsg = "struct と union のタグが食い違っています";
                        return -2;
                    }
                    skip_spaces();
                    if (!expect_char(';', "前方宣言の終わりには ; が必要です"))
                        return -2;
                    continue;
                }
                if (is_def) {
                    if (in_brace) {
                        errmsg = "構造体と union の定義は関数の外でだけ書けます";
                        return -2;
                    }
                    if (parse_struct_def() < 0)
                        return -2;
                    continue;
                }
                /* 先読みで ident_buf がタグ名に化けたので、
                 * 最初の単語 (struct) を読み直して戻す */
                if (!parse_ident())
                    return -2;
            }
            if (ident_is("enum")) {
                /* enum [タグ] { なら定義 (v47)。それ以外
                 * (enum タグ 名前 ; の宣言など) は下の
                 * is_type の判定に委ねる。タグ無しの
                 * enum { ... } も定義 */
                skip_spaces();
                int is_def = 0;
                if (*cur == '{') {
                    is_def = 1;
                } else if (parse_ident()) {
                    skip_spaces();
                    if (*cur == '{')
                        is_def = 1;
                }
                cur = save;
                if (is_def) {
                    if (in_brace) {
                        errmsg = "enum の定義は関数の外でだけ書けます";
                        return -2;
                    }
                    if (parse_enum_def() < 0)
                        return -2;
                    continue;
                }
                /* 先読みで ident_buf が化けたので、最初の
                 * 単語 (enum) を読み直して戻す */
                if (!parse_ident())
                    return -2;
            }
            int is_keyword = ident_is("while") || ident_is("putc") ||
                             ident_is("if") || ident_is("for") ||
                             ident_is("do") ||
                             ident_is("break") || ident_is("continue") ||
                             ident_is("return") || ident_is("switch") ||
                             ident_is("case") || ident_is("default") ||
                             ident_is("goto");
            int is_type = is_type_word() || ident_is("const") || ident_is("static") || ident_is("volatile") || ident_is("extern") || ident_is("register") ||
                          is_typedef_name() || ident_is("struct") ||
                          ident_is("union") || ident_is("enum");
            if (is_type) {
                /* 型で始まるのは、関数定義か宣言の文。
                 * 名前の後ろが '[' (配列) か '=' (初期化) か
                 * ';' (宣言だけ) なら宣言の文で、こちらは
                 * どこにでも置ける。'(' なら関数定義で、
                 * 置けるのはプログラムの頭だけ (v21) */
                cur = save;
                int is_decl_stmt = 0;
                if (parse_type()) {
                    skip_spaces();
                    if (*cur == '(') {
                        /* 型の直後の '(' は関数ポインタの
                         * 宣言 (v44)。関数定義は名前で
                         * 始まるので、こちらは宣言の文 */
                        is_decl_stmt = 1;
                    } else if (parse_ident()) {
                        skip_spaces();
                        is_decl_stmt = (*cur == '[' || *cur == '=' ||
                                        *cur == ';' || *cur == ',');
                    }
                }
                cur = save;
                if (is_decl_stmt) {
                    int stmt = parse_stmt();
                    if (stmt < 0)
                        return -2;
                    if (!in_brace) {
                        /* トップレベルの宣言は実行文では
                         * ないので、文の並びには入れない
                         * (v24)。これで宣言と main が
                         * 混在できる。初期化の値は初期
                         * イメージに記録済み */
                        continue;
                    }
                    if (head < 0)
                        head = stmt;
                    else
                        node_next[tail] = stmt;
                    /* 宣言が文の鎖で返ることもある
                     * (構造体の初期化子の展開、v45)。
                     * 末尾まで進める */
                    tail = stmt;
                    while (node_next[tail] >= 0)
                        tail = node_next[tail];
                    continue;
                }
                if (in_brace) {
                    errmsg = "関数定義はプログラムの頭にだけ書けます";
                    return -2;
                }
                if (!parse_funcdef())
                    return -2;
                continue;
            }
            skip_spaces();
            int is_assign = (*cur == '=' && cur[1] != '=') ||
                            (cur[1] == '=' && (*cur == '+' || *cur == '-' ||
                             *cur == '*' || *cur == '/' || *cur == '%' ||
                             *cur == '&' || *cur == '|' || *cur == '^')) ||
                            ((*cur == '<' || *cur == '>') &&
                             cur[1] == *cur && cur[2] == '=');
                            /* 複合代入 op= も代入文 (v25) */
            int is_call = (*cur == '(');
            int is_label = (*cur == ':');
                            /* 名前の次が ':' ならラベルの
                             * 定義 (v68)。文頭の名前の後ろに
                             * ':' が来るのはラベルだけ */
            int is_incdec = (cur[0] == '+' && cur[1] == '+') ||
                            (cur[0] == '-' && cur[1] == '-');
            int is_index_store = 0;
            if (*cur == '[') {
                /* 名前 [ ... ] の後ろに '=' があれば、要素への
                 * 書き込み文 (式の要素読みと見分ける)。
                 * ']' までを数えて先読みするだけ。2次元の
                 * [ 行 ] [ 列 ] では、']' の後に '[' が続けば
                 * もう一段数え直す (v23) */
                int depth = 0;
                char *p = cur;
                for (;;) {
                    depth = 0;
                    while (*p != '\0') {
                        if (*p == '[')
                            depth++;
                        else if (*p == ']') {
                            depth--;
                            if (depth == 0) {
                                p++;
                                break;
                            }
                        }
                        p++;
                    }
                    if (depth != 0)
                        break;
                    while (*p == ' ' || *p == '\t')
                        p++;
                    if (*p != '[')
                        break;
                }
                is_index_store = (depth == 0 && *p == '=' &&
                                  p[1] != '=');
                if (depth == 0 &&
                    ((p[0] == '+' && p[1] == '+') ||
                     (p[0] == '-' && p[1] == '-')))
                    is_incdec = 1;  /* 要素への増減文 (v25) */
                if (depth == 0 &&
                    ((p[1] == '=' && (p[0] == '+' || p[0] == '-' ||
                                      p[0] == '*' || p[0] == '/' ||
                                      p[0] == '%' || p[0] == '&' ||
                                      p[0] == '|' || p[0] == '^')) ||
                     (p[2] == '=' && ((p[0] == '<' && p[1] == '<') ||
                                      (p[0] == '>' && p[1] == '>')))))
                    is_index_store = 1;  /* 要素への複合代入文 */
            }
            int is_member_stmt = 0;
            if (*cur == '.' || (cur[0] == '-' && cur[1] == '>') ||
                *cur == '[') {
                /* designator を辿る先読み (v37): [ ] と
                 * . メンバ / -> メンバ を数え、. か -> を
                 * 含んでいて末尾が = か ++ / -- なら、
                 * メンバへの書き込み・増減文 */
                char *p = cur;
                int has = 0;
                int ok = 1;
                for (;;) {
                    while (*p == ' ' || *p == '\t')
                        p++;
                    if (*p == '[') {
                        int d = 0;
                        while (*p != '\0') {
                            if (*p == '[')
                                d++;
                            else if (*p == ']') {
                                d--;
                                if (d == 0) {
                                    p++;
                                    break;
                                }
                            }
                            p++;
                        }
                        if (d != 0) {
                            ok = 0;
                            break;
                        }
                        continue;
                    }
                    if (*p == '.' || (p[0] == '-' && p[1] == '>')) {
                        has = 1;
                        p += (*p == '.') ? 1 : 2;
                        while (*p == ' ' || *p == '\t')
                            p++;
                        while (is_ident_start(*p) || is_digit(*p))
                            p++;
                        continue;
                    }
                    break;
                }
                if (ok) {
                    while (*p == ' ' || *p == '\t')
                        p++;
                    if (has && ((*p == '=' && p[1] != '=') ||
                                (p[0] == '+' && p[1] == '+') ||
                                (p[0] == '-' && p[1] == '-') ||
                                (p[1] == '=' && (p[0] == '+' ||
                                 p[0] == '-' || p[0] == '*' ||
                                 p[0] == '/' || p[0] == '%' ||
                                 p[0] == '&' || p[0] == '|' ||
                                 p[0] == '^')) ||
                                (p[2] == '=' &&
                                 ((p[0] == '<' && p[1] == '<') ||
                                  (p[0] == '>' && p[1] == '>')))))
                        is_member_stmt = 1;
                }
            }
            if (is_keyword || is_assign || is_call || is_index_store ||
                is_incdec || is_member_stmt || is_label) {
                cur = save;  /* parse_stmt に頭から読ませる */
                int stmt = parse_stmt();
                if (stmt < 0)
                    return -2;
                if (head < 0)
                    head = stmt;
                else
                    node_next[tail] = stmt;
                /* コンマ式の文は鎖で返るので末尾まで */
                tail = stmt;
                while (node_next[tail] >= 0)
                    tail = node_next[tail];
                continue;
            }
            cur = save;  /* 式だった。先読みを巻き戻す */
        }
        if (in_brace) {
            errmsg = "while の本体には文だけが書けます";
            return -2;
        }
        /* 最後の式。プログラムはここで終わる */
        int expr = parse_expr();
        if (expr < 0)
            return -2;
        skip_spaces();
        if (*cur != '\0') {
            errmsg = "最後の式の後に、余分な文字があります";
            return -2;
        }
        prog_final = expr;
        prog_has_final = 1;
        return head;
    }
}

/* 定数式を評価する (v24): ファイル範囲の初期化子の値を、
 * コンパイルの時点で計算するための小さな評価器。扱える
 * のは数、文字列、単項 - !、二項の算術・ビット演算だけ
 * (変数や呼び出しは定数ではない)。戻り値: 1 = 数値定数
 * (*out に値)、2 = 文字列 (*out に文字列番号。実際の値は
 * 文字列の住所で、生成のときに決まる)、0 = 定数でない。
 * v46 で 4 = 浮動小数点のリテラル (*out にビット
 * パターン) が加わった */
int eval_const(int node, long *out) {
    int k = node_kind[node];
    if (k == NODE_FADDR) {
        /* 関数の住所 (v44): 値は関数番号、種別は 3 */
        *out = node_val[node];
        return 3;
    }
    if (k == NODE_NUM) {
        /* 16進リテラルは parse の時点で int の範囲に
         * 畳んである。値としては型の正規形に直す
         * (LP64 化: unsigned int ならゼロ拡張、
         * int なら符号拡張、long ならゼロ拡張した
         * 32ビットパターンがそのまま値) */
        int et = node_etype[node] ? node_etype[node] : 4 + 32;
        *out = canon_const(node_val[node] & 0xFFFFFFFFL, et);
        return 1;
    }
    if (k == NODE_CAST) {
        /* キャストは変換先の型へ切り詰める
         * (LP64 化。ポインタへの変換は定数に
         * ならない) */
        if ((node_rhs[node] & 15) >= 1 || node_val[node] < 0)
            return 0;
        int dst = node_val[node];
        int ck = eval_const(node_lhs[node], out);
        if (dst & 64) {
            int is_f32 = (dst & 15) == 4;
            if (ck == 1) {
                *out = is_f32 ? fp_f32_bits_from_long(*out)
                              : fp_bits_from_long(*out);
                return is_f32 ? 5 : 4;
            }
            if (ck == 4) {
                if (is_f32)
                    *out = fp_f32_bits_from_f64_bits(*out);
                return is_f32 ? 5 : 4;
            }
            if (ck == 5) {
                if (!is_f32)
                    *out = fp_f64_bits_from_f32_bits(*out);
                return is_f32 ? 5 : 4;
            }
            return 0;
        }
        if (ck == 4 || ck == 5) {
            /* 浮動小数点 → 整数は定数式では扱わない */
            return 0;
        }
        if (ck != 1)
            return 0;
        *out = canon_const(*out, dst);
        return 1;
    }
    if (k == NODE_NUMFP) {
        /* 浮動小数点のリテラル: double は種別 4、float は種別 5。
         * *out にはビットパターンをそのまま入れる */
        *out = fp_bits[node_val[node]];
        return (node_etype[node] & 15) == 4 ? 5 : 4;
    }
    if (k == NODE_STR) {
        *out = node_val[node];
        return 2;
    }
    if (k == NODE_NEG) {
        int ck = eval_const(node_lhs[node], out);
        if (ck == 4) {
            *out = *out ^ (long)(1UL << 63);
            return 4;
        }
        if (ck == 5) {
            *out = *out ^ (1L << 31);
            return 5;
        }
        if (ck != 1)
            return 0;
        *out = canon_const(-*out,
            size_type_of(node) ? sot_etype : 4 + 32);
        return 1;
    }
    if (k == NODE_NOT) {
        if (eval_const(node_lhs[node], out) != 1)
            return 0;
        *out = *out == 0 ? 1 : 0;
        return 1;
    }
    if (k == NODE_BITNOT) {
        if (eval_const(node_lhs[node], out) != 1)
            return 0;
        *out = canon_const(~*out,
            size_type_of(node) ? sot_etype : 4 + 32);
        return 1;
    }
    if (k == NODE_COMMA) {
        /* カンマ演算子: 左が定数 (副作用なし) の
         * ときだけ、右の定数が全体の値になる */
        long c;
        if (eval_const(node_lhs[node], &c) != 1)
            return 0;
        return eval_const(node_rhs[node], out);
    }
    if (k == NODE_COND) {
        /* 三項も定数同士なら畳める (v25)。文字列の枝は
         * 選ばれた側がそのまま答えになる */
        long c;
        if (eval_const(node_lhs[node], &c) != 1)
            return 0;
        return eval_const(c != 0 ? node_val[node] : node_rhs[node],
                          out);
    }
    if (k == NODE_ADD || k == NODE_SUB || k == NODE_MUL ||
        k == NODE_DIV || k == NODE_MOD || k == NODE_SHL ||
        k == NODE_SHR || k == NODE_AND || k == NODE_OR ||
        k == NODE_XOR) {
        long l;
        long r;
        if (eval_const(node_lhs[node], &l) != 1 ||
            eval_const(node_rhs[node], &r) != 1)
            return 0;
        /* 両辺を共通型の正規形に揃えてから演算し、
         * 結果も共通型へ切り詰める (LP64 化。
         * シフトは左辺の昇格) */
        int cet = size_type_of(node) ? sot_etype : 4 + 32;
        if (k == NODE_SHL || k == NODE_SHR)
            l = canon_const(l, cet);
        else {
            l = canon_const(l, cet);
            r = canon_const(r, cet);
        }
        if (k == NODE_ADD)
            *out = l + r;
        else if (k == NODE_SUB)
            *out = l - r;
        else if (k == NODE_MUL)
            *out = l * r;
        else if (k == NODE_DIV) {
            if (r == 0)
                return 0;
            *out = l / r;
        } else if (k == NODE_MOD) {
            if (r == 0)
                return 0;
            *out = l % r;
        } else if (k == NODE_SHL)
            *out = l << r;
        else if (k == NODE_SHR)
            *out = l >> r;
        else if (k == NODE_AND)
            *out = l & r;
        else if (k == NODE_OR)
            *out = l | r;
        else
            *out = l ^ r;
        *out = canon_const(*out, cet);
        return 1;
    }
    return 0;
}

int struct_def_no_semi;  /* typedef 内の定義では ; を読まない */
int struct_def_tag;      /* 直近の parse_struct_def のタグ番号 */
int enum_def_no_semi;    /* typedef 内の enum 定義でも同じ */
int enum_def_tag;        /* 直近の parse_enum_def のタグ番号 */

/* typedef を読む (v36): typedef <型> <名前> ;
 * ファイルの範囲でだけ呼ばれる (振り分けは
 * parse_stmt_list)。名簿に登録するだけで、
 * ノードは作らない。成功したら 0、失敗は -1 */
int parse_typedef(void) {
    if (!parse_ident())  /* "typedef" 自体を読み直す */
        return -1;
    skip_spaces();
    /* typedef struct タグ { ... } 名前; の形 (tail 移植):
     * 定義を先に登録してから型として扱う。enum も同じで、
     * typedef enum [タグ] { ... } 名前; を受ける
     * (Berkeley DB 1.85 の DBTYPE。匿名 enum は
     * parse_enum_def が合成タグを付ける) */
    char *td_save = cur;
    int td_struct = -1;
    int td_enum = -1;
    if (is_ident_start(*cur) && parse_ident() &&
        (ident_is("struct") || ident_is("union") ||
         ident_is("enum"))) {
        int is_enum = ident_is("enum");
        skip_spaces();
        int is_def = 0;
        char tag_buf[32];
        int tag_len = 0;
        if (is_enum && *cur == '{') {
            is_def = 1;  /* 匿名 enum */
        } else if (parse_ident()) {
            tag_len = ident_len;
            for (int i = 0; i < tag_len; i++)
                tag_buf[i] = ident_buf[i];
            skip_spaces();
            if (*cur == '{')
                is_def = 1;
        }
        if (is_def) {
            cur = td_save;
            int td_ok;
            if (is_enum) {
                int save_no_semi = enum_def_no_semi;
                enum_def_no_semi = 1;
                td_ok = parse_enum_def();
                enum_def_no_semi = save_no_semi;
                if (td_ok >= 0)
                    td_enum = enum_def_tag;
            } else {
                int save_no_semi = struct_def_no_semi;
                struct_def_no_semi = 1;
                td_ok = parse_struct_def();
                struct_def_no_semi = save_no_semi;
                if (td_ok >= 0)
                    td_struct = struct_def_tag;
            }
            if (td_ok < 0)
                return -1;
        }
    }
    int et;
    int bs;
    int pl;
    int st;
    int fs;
    int qu;
    int tid;
    if (td_struct >= 0) {
        et = 8;
        bs = stag_size[td_struct];
        pl = 0;
        st = td_struct;
        fs = 0;
        qu = 0;
        tid = 0;
    } else if (td_enum >= 0) {
        /* enum の中身は int と同じ扱い (型タグ 4+32、
         * 大きさ 4。列挙子の値は符号つき 32 ビット
         * の範囲で、変数には 4 バイトで入る。
         * LP64 化の決定事項1)。
         * tid は parse_type の enum と同じ符号化
         * (TID_ENUM_BASE = 100 + タグ番号) で、
         * typedef 再定義の判定に使う。匿名 enum は
         * 定義のたびに別の合成タグになるので、
         * 同じ形の付け直しはエラーになる
         * (匿名 struct と同じで、C でも別の型) */
        et = 4 + 32;
        bs = 4;
        pl = 0;
        st = -1;
        fs = 0;
        qu = 0;
        tid = 100 + td_enum;
    } else {
        cur = td_save;
        if (!parse_type()) {
            errmsg = "typedef の後には型が必要です";
            return -1;
        }
        et = parse_type_etype;
        bs = parse_type_bsize;
        pl = parse_type_plevel;
        st = parse_type_struct;
        fs = parse_type_fsig;
        qu = parse_type_quals;  /* 修飾子 (v64) */
        tid = parse_type_tid;
    }
    if (qu & 1) {
        errmsg = "typedef に static は書けません";
        return -1;
    }
    char name_buf[32];
    int name_len;
    skip_spaces();
    if (*cur == '(') {
        /* 関数ポインタの typedef (v44):
         * typedef 戻り値 (*名前) (引数の型の並び) ; */
        int arr;
        int sig;
        if (!parse_fptr_decl(et, pl, st, fs, name_buf,
                             &name_len, &arr, &sig))
            return -1;
        if (arr >= 0) {
            errmsg = "配列の typedef はできません";
            return -1;
        }
        if (name_len == 0) {
            errmsg = "typedef には付ける名前が必要です";
            return -1;
        }
        et = 8;
        bs = 8;
        pl = 0;
        st = -1;
        fs = sig + 1;
        tid = 0;  /* 関数ポインタは署名 (fs) で区別 */
        /* 名前の衝突検査が ident_buf を見るので戻しておく */
        ident_len = name_len;
        for (int i = 0; i < name_len; i++)
            ident_buf[i] = name_buf[i];
    } else {
        if (!parse_ident()) {
            errmsg = "typedef には付ける名前が必要です";
            return -1;
        }
        name_len = ident_len;
        for (int i = 0; i < name_len; i++)
            name_buf[i] = ident_buf[i];
    }
    skip_spaces();
    if (*cur != ';') {
        errmsg = "typedef の終わりには ; が必要です (名前は1つだけ付けられます)";
        return -1;
    }
    cur++;
    /* 名前の衝突を確かめる: 型の言葉そのもの、既存の
     * typedef、既存の変数・配列・関数と同名は不可 */
    if (is_type_word() || ident_is("const") || ident_is("static") || ident_is("volatile") || ident_is("extern") || ident_is("register") ||
        ident_is("typedef")) {
        errmsg = "その名前は型の言葉なので typedef 名にできません";
        return -1;
    }
    int existing = find_typedef(name_buf, name_len);
    if (existing >= 0) {
        /* 同じ型への付け直しは受ける (C17 6.7.3。ヘッダを
         * 複数のファイルで共有する形のため)。違う型への
         * 付け直しはエラー。判定は内部表現 (etype /
         * bsize) でなく名目上の型 (tid) で行う:
         * libc の幅つき型 (int16) と移植元の古典スペル
         * (short) は同じ型として通し、先に登録された
         * 表現を残す (Berkeley DB 1.85 の db.h と
         * libc sys/types.h / stdint.h の二重定義)。
         * ポインタ段数・構造体タグ・関数ポインタ署名・
         * 修飾子も含めて比べる。配列の typedef は
         * そもそも受け付けていない。匿名 struct の
         * typedef は定義のたびに別のタグになるので
         * 再定義はエラー (C でも別の型) */
        /* int64 / uint64 (tid 41 / 57) は long とも
         * long long とも同じ型として付け直しを受ける
         * (parse_type の同一性コードの説明参照) */
        int tid_same = tdef_tid[existing] == tid ||
            (tid == 41 && (tdef_tid[existing] == 8 ||
                           tdef_tid[existing] == 9)) ||
            (tdef_tid[existing] == 41 &&
             (tid == 8 || tid == 9)) ||
            (tid == 57 && (tdef_tid[existing] == 24 ||
                           tdef_tid[existing] == 25)) ||
            (tdef_tid[existing] == 57 &&
             (tid == 24 || tid == 25));
        if (tid_same &&
            tdef_plevel[existing] == pl && tdef_struct[existing] == st + 1 &&
            tdef_fsig[existing] == fs &&
            tdef_qual[existing] == (qu & 6))
            return 0;
        errmsg = "その typedef 名は違う型で既にあります";
        return -1;
    }
    if (find_var(name_buf, name_len) >= 0 ||
        find_array(name_buf, name_len) >= 0 ||
        find_func(name_buf, name_len) >= 0) {
        errmsg = "その名前は変数・配列・関数に使われています";
        return -1;
    }
    if (ntdef >= 64) {
        errmsg = "typedef は64個までです";
        return -1;
    }
    int td = ntdef++;
    for (int i = 0; i < name_len; i++)
        tdef_names[td][i] = name_buf[i];
    tdef_names[td][name_len] = '\0';
    tdef_name_len[td] = name_len;
    tdef_etype[td] = et;
    tdef_bsize[td] = bs;
    tdef_plevel[td] = pl;
    tdef_struct[td] = st + 1;
    tdef_fsig[td] = (char)fs;
    tdef_qual[td] = (char)(qu & 6);  /* const / volatile の
                             * 生ビットだけ残す (v64) */
    tdef_tid[td] = tid;
    return 0;
}

/* 合成タグ (__anon + 番号) の構造体かどうか。
 * 匿名構造体メンバの型は定義のたびに別の合成
 * タグになるので、同じ構成の再定義の比較では
 * タグ番号でなく形で比べるために使う */
static int stag_is_anon(int tg) {
    char *pre = "__anon";
    if (stag_name_len[tg] < 6)
        return 0;
    for (int i = 0; i < 6; i++) {
        if (stag_names[tg][i] != pre[i])
            return 0;
    }
    return 1;
}

/* 2つの構造体タグが同じ構成か。タグが同じなら
 * 同じ。違うタグでも、どちらかが匿名 (合成タグ)
 * なら大きさ・アラインメント・union かどうかと
 * メンバの並び (名前・オフセット・型。構造体
 * メンバは再帰) が全部同じなら同じとみなす。
 * 名前つき同士の違うタグは別の型 */
static int struct_shape_same(int a, int b, int depth) {
    if (a == b)
        return 1;
    if (depth > 8)
        return 0;
    if (!stag_is_anon(a) && !stag_is_anon(b))
        return 0;
    if (stag_size[a] != stag_size[b] ||
        stag_align[a] != stag_align[b] ||
        stag_mcount[a] != stag_mcount[b] ||
        (stag_union[a] != 0) != (stag_union[b] != 0))
        return 0;
    for (int k = 0; k < stag_mcount[a]; k++) {
        int ma = struct_member_at(a, k);
        int mb = struct_member_at(b, k);
        if (ma < 0 || mb < 0)
            return 0;
        if (smem_name_len[ma] != smem_name_len[mb] ||
            smem_off[ma] != smem_off[mb] ||
            smem_etype[ma] != smem_etype[mb] ||
            smem_plevel[ma] != smem_plevel[mb] ||
            smem_fsig[ma] != smem_fsig[mb] ||
            smem_count[ma] != smem_count[mb] ||
            smem_bitoff[ma] != smem_bitoff[mb] ||
            smem_bitw[ma] != smem_bitw[mb])
            return 0;
        for (int j = 0; j < smem_name_len[ma]; j++) {
            if (smem_names[ma][j] != smem_names[mb][j])
                return 0;
        }
        if ((smem_struct[ma] == 0) != (smem_struct[mb] == 0))
            return 0;
        if (smem_struct[ma] > 0 &&
            !struct_shape_same(smem_struct[ma] - 1,
                               smem_struct[mb] - 1,
                               depth + 1))
            return 0;
    }
    return 1;
}

/* 構造体と union の定義を読む (v37、union は v47):
 * struct / union タグ { メンバ... } ;
 * ファイルの範囲でだけ呼ばれる (振り分けは
 * parse_stmt_list)。タグはメンバを読む前に登録する
 * (自分のタグへのポインタメンバのため)。レイアウトは
 * C 互換: メンバはアラインメントで切り上げ、末尾も
 * 構造体のアラインメントで切り上げる (doc/struct.md)。
 * union は全メンバがオフセット 0 で、大きさは最大の
 * メンバ (doc/enum-union.md)。同じタグの再定義は、
 * 構成が完全に同じなら受ける (分割コンパイルで
 * 共有ファイルが重なるため)。成功したら 0、失敗は -1 */
int parse_struct_def(void) {
    if (!parse_ident())  /* "struct" / "union" 自体を
                          * 読み直す */
        return -1;
    int is_union = ident_is("union");
    skip_spaces();
    char tag_buf[32];
    int tag_len;
    if (*cur == '{') {
        /* 無名 struct (tail の read.c): 合成タグを付ける */
        char *pre = "__anon";
        tag_len = 0;
        while (pre[tag_len] != '\0') {
            tag_buf[tag_len] = pre[tag_len];
            tag_len++;
        }
        int n = nstag;
        char dig[8];
        int nd = 0;
        if (n == 0)
            dig[nd++] = '0';
        while (n > 0) {
            dig[nd++] = (char)('0' + n % 10);
            n = n / 10;
        }
        while (nd > 0)
            tag_buf[tag_len++] = dig[--nd];
    } else {
        if (!parse_ident()) {
            errmsg = "struct / union にはタグ名が必要です";
            return -1;
        }
        tag_len = ident_len;
        for (int i = 0; i < tag_len; i++)
            tag_buf[i] = ident_buf[i];
    }
    skip_spaces();
    if (*cur != '{') {
        errmsg = "構造体の定義は struct / union 名前 { ... }; の形です";
        return -1;
    }
    cur++;
    int existing = find_struct_tag(tag_buf, tag_len);
    int tg;
    int completing = 0;  /* 前方宣言されたタグの完成か */
    if (existing >= 0) {
        if (stag_complete[existing] == 2) {
            errmsg = "その構造体は定義の途中です";
            return -1;
        }
        if (is_union != (stag_union[existing] != 0)) {
            errmsg = "struct と union のタグが食い違っています";
            return -1;
        }
        tg = existing;
        /* 未完成 (前方宣言だけ) ならこの定義で完成
         * させる。完成済みならメンバは仮置きに読んで
         * 同じ構成か比べる (再定義の作法) */
        completing = stag_complete[existing] == 0;
    } else {
        tg = register_struct_tag(tag_buf, tag_len, is_union);
        if (tg < 0)
            return -1;
    }
    struct_def_tag = tg;
    /* メンバを読む間は「定義の途中」にする。自分の
     * タグへのポインタメンバは受け、値メンバは
     * stag_complete != 1 で止まる */
    stag_complete[tg] = 2;
    int mstart = nsmem;
    int offset = 0;
    int maxalign = 1;
    int mcount = 0;
    /* この定義のメンバ番号の並び。匿名構造体
     * メンバ (struct { ... } hq;) では内側の
     * メンバが表の中で間に割り込むので、自分の
     * メンバは連続しない。重なり検査と再定義の
     * 比較はこの並びで行う */
    int own[224];
    /* ビットフィールドのユニットの状態 (v67、
     * 設計は doc/bitfields.md): 開いている
     * ユニットの型・位置・使ったビット数 */
    int unit_open = 0;
    int unit_et = 0;
    int unit_off = 0;
    int unit_used = 0;
    for (;;) {
        skip_spaces();
        if (*cur == '}') {
            cur++;
            break;
        }
        if (*cur == '\0') {
            errmsg = "構造体の定義が閉じていません";
            return -1;
        }
        if (!parse_type()) {
            errmsg = "メンバは 型 名前 ; の形で書きます";
            return -1;
        }
        int met = parse_type_etype;
        int mpl = parse_type_plevel;
        int mst = parse_type_struct;
        int mfs = parse_type_fsig;
        skip_spaces();
        char mname[32];
        int mlen = 0;
        int marr = 0;
        int named;
        if (*cur == '(') {
            /* 関数ポインタのメンバ (BDB 段4):
             * 戻り値 (*名前) (引数の型の並び) ;
             * Berkeley DB 1.85 の DB 構造体
             * (int (*close)(struct __db *); 等) と
             * BTREEINFO / HASHINFO / mpool の形。
             * typedef 経由のメンバは v44 から通っていて
             * (smem_fsig に署名が入る)、宣言・代入・
             * 呼び出し (dbp->close(dbp)) の下流は
             * そちらと共通。ここでは宣言子を直接読んで
             * 同じ表現 (型タグ 8・段数 0・署名番号 + 1)
             * に落とす。(*名前[N]) の配列も受ける。
             * 名前なしは下の名前検査で落とす */
            int arr;
            int sig;
            if (!parse_fptr_decl(met, mpl, mst, mfs,
                                 mname, &mlen, &arr, &sig))
                return -1;
            named = mlen > 0;
            if (arr >= 0)
                marr = arr;
            met = 8;
            mpl = 0;
            mst = -1;
            mfs = sig + 1;
        } else {
            named = parse_ident();
            if (named) {
                mlen = ident_len;
                for (int i = 0; i < mlen; i++)
                    mname[i] = ident_buf[i];
            }
        }
        skip_spaces();
        if (named && marr == 0 && *cur == '[') {
            cur++;
            skip_spaces();
            marr = parse_const_value();
            if (marr < 1) {
                errmsg = "メンバの配列の大きさが不正です";
                return -1;
            }
            if (!expect_char(']', "配列の大きさの後には ] が必要です"))
                return -1;
            skip_spaces();
        }
        /* ビットフィールドの幅 (v67): 名前なしは
         * 「型 : 幅 ;」の詰め物だけが許される */
        int bitw = -1;
        skip_spaces();
        if (*cur == ':') {
            cur++;
            skip_spaces();
            bitw = parse_const_value();
            if (bitw < 0) {
                errmsg = "ビットフィールドの幅が不正です";
                return -1;
            }
            skip_spaces();
        }
        if (!named && bitw < 0) {
            errmsg = "メンバには名前が必要です";
            return -1;
        }
        if (!expect_char(';', "メンバの終わりには ; が必要です"))
            return -1;
        if (bitw >= 0) {
            if (mpl >= 1 || mst >= 0 || (met & 64) || marr > 0 ||
                mfs > 0) {
                errmsg = "ビットフィールドは整数型のメンバにだけ付けられます";
                return -1;
            }
            if (named && bitw == 0) {
                errmsg = "名前つきメンバの幅 0 は使えません";
                return -1;
            }
            if (bitw > (met & 15) * 8) {
                errmsg = "ビットフィールドの幅が型より大きいです";
                return -1;
            }
        }
        int esz;
        int eal;
        if (mpl >= 1) {
            esz = 8;
            eal = 8;
        } else if (mst >= 0) {
            if (stag_complete[mst] != 1) {
                errmsg = "未完成の構造体は値メンバにできません (ポインタなら可)";
                return -1;
            }
            esz = stag_size[mst];
            eal = stag_align[mst];
        } else {
            esz = met & 15;
            eal = met & 15;
            if (eal > 8)
                eal = 8;
        }
        int moff = 0;
        int mbitoff = 0;
        if (bitw >= 0) {
            /* ビットフィールドのレイアウト (v67):
             * smem_off にはユニットの位置を入れる */
            if (is_union) {
                moff = 0;
                if (esz > offset)
                    offset = esz;
                if (eal > maxalign)
                    maxalign = eal;
            } else if (bitw == 0) {
                /* 名前なしの幅 0: 次のユニット
                 * 境界まで詰める */
                unit_open = 0;
                if (offset % eal)
                    offset += eal - (offset % eal);
                if (eal > maxalign)
                    maxalign = eal;
            } else {
                if (!unit_open || unit_et != met ||
                    unit_used + bitw > esz * 8) {
                    if (offset % eal)
                        offset += eal - (offset % eal);
                    unit_off = offset;
                    offset += esz;
                    unit_open = 1;
                    unit_et = met;
                    unit_used = 0;
                    if (eal > maxalign)
                        maxalign = eal;
                }
                moff = unit_off;
                mbitoff = unit_used;
                unit_used += bitw;
            }
            if (!named)
                continue;  /* 詰め物は登録しない */
        } else {
            unit_open = 0;
            int msz = marr > 0 ? esz * marr : esz;
            if (is_union) {
                /* union は全メンバがオフセット 0 で、
                 * 大きさは最大のメンバ (v47) */
                moff = 0;
                if (msz > offset)
                    offset = msz;
            } else {
                if (offset % eal)
                    offset += eal - (offset % eal);
                moff = offset;
                offset += msz;
            }
            if (eal > maxalign)
                maxalign = eal;
        }
        /* 重なりは自分のメンバ同士だけを見る。
         * 匿名構造体メンバの内側のメンバ名とは
         * 重なってよい (別の構造体のメンバ) */
        for (int i = 0; i < mcount; i++) {
            int oi = own[i];
            if (smem_name_len[oi] == mlen) {
                int j = 0;
                while (j < mlen && smem_names[oi][j] == mname[j])
                    j++;
                if (j == mlen) {
                    errmsg = "メンバ名が重なっています";
                    return -1;
                }
            }
        }
        if (nsmem >= 224) {
            errmsg = "構造体のメンバが多すぎます (合計224まで)";
            return -1;
        }
        int mi = nsmem++;
        for (int i = 0; i < mlen; i++)
            smem_names[mi][i] = mname[i];
        smem_names[mi][mlen] = '\0';
        smem_name_len[mi] = mlen;
        smem_off[mi] = moff;
        smem_etype[mi] = met;
        smem_plevel[mi] = mpl;
        smem_struct[mi] = mst + 1;
        smem_fsig[mi] = (char)mfs;
        smem_count[mi] = marr;
        smem_bitoff[mi] = mbitoff;
        smem_bitw[mi] = bitw >= 0 ? bitw : 0;
        smem_owner[mi] = (char)(tg + 1);
        own[mcount] = mi;
        mcount++;
    }
    if (!struct_def_no_semi &&
        !expect_char(';', "構造体の定義の終わりには ; が必要です"))
        return -1;
    if (mcount == 0) {
        errmsg = "メンバの無い構造体は作れません";
        return -1;
    }
    int total = offset;
    if (total % maxalign)
        total += maxalign - (total % maxalign);
    if (existing >= 0 && !completing) {
        /* 同じ構成か比べ、違えば食い違いとして止める。
         * 同じなら仮置きしたメンバを捨てる */
        int same = (mcount == stag_mcount[tg] &&
                    total == stag_size[tg] &&
                    maxalign == stag_align[tg] &&
                    is_union == (stag_union[tg] != 0));
        if (same) {
            for (int k = 0; k < mcount; k++) {
                /* 元のメンバは仮置きより前に並んでいる
                 * ので、所有タグで引く k 番目が元。
                 * 仮置きは own の並び。匿名構造体
                 * メンバの型は合成タグが毎回変わる
                 * ので、形で比べる */
                int a = struct_member_at(tg, k);
                int b = own[k];
                if (a < 0 ||
                    smem_name_len[a] != smem_name_len[b] ||
                    smem_off[a] != smem_off[b] ||
                    smem_etype[a] != smem_etype[b] ||
                    smem_plevel[a] != smem_plevel[b] ||
                    (smem_struct[a] == 0) !=
                        (smem_struct[b] == 0) ||
                    (smem_struct[a] > 0 &&
                     !struct_shape_same(smem_struct[a] - 1,
                                        smem_struct[b] - 1,
                                        0)) ||
                    smem_fsig[a] != smem_fsig[b] ||
                    smem_count[a] != smem_count[b] ||
                    smem_bitoff[a] != smem_bitoff[b] ||
                    smem_bitw[a] != smem_bitw[b])
                    same = 0;
                if (same) {
                    int j = 0;
                    while (j < smem_name_len[a] &&
                           smem_names[a][j] == smem_names[b][j])
                        j++;
                    if (j != smem_name_len[a])
                        same = 0;
                }
            }
        }
        nsmem = mstart;
        if (!same) {
            errmsg = "構造体が違う構成で再定義されています";
            return -1;
        }
        stag_complete[tg] = 1;  /* 定義の途中から戻す */
        struct_def_tag = tg;  /* 内側の定義で上書き
                               * されているので戻す */
        return 0;
    }
    /* 新規か、前方宣言されたタグの完成。メンバは
     * 所有タグ (smem_owner) で引くので、置き場の
     * 連続は要らない (匿名構造体メンバの内側が
     * 間に割り込む)。stag_mfirst は最初の
     * メンバの位置として残すだけ */
    stag_mfirst[tg] = own[0];
    stag_size[tg] = total;
    stag_align[tg] = maxalign;
    stag_mcount[tg] = mcount;
    stag_complete[tg] = 1;
    struct_def_tag = tg;
    return 0;
}

/* enum の定義を読む (v47、設計は doc/enum-union.md):
 * enum [タグ] { 名前 [= 定数式], ... } ;
 * ファイルの範囲でだけ呼ばれる (振り分けは
 * parse_stmt_list)。列挙子は読んだ順に表へ登録する
 * (値の式が前の列挙子を参照できるように)。値の
 * 省略は「前の値 + 1」(最初は 0)。値は符号つき
 * 32ビットの範囲に限る (-2147483648 は、負の列挙子を
 * NODE_NEG で包む都合で扱えない)。タグの再定義は、
 * 列挙子の並びが完全に同じなら受ける (構造体と
 * 同じ作法): 既にあるタグなら登録せず並びだけ
 * 比べる。列挙子単体は、同名・別値の登録だけが
 * エラーで、同名・同値は並べて登録する (タグの
 * 並びを連続に保つため)。匿名 enum には合成タグ
 * (__anonE + 番号、匿名 struct の __anon と同じ
 * 作法) を付けてタグ表に登録する。typedef の
 * 型の同一性 (tid) がタグ番号で決まるためで、
 * 定義のたびに別の型になる。typedef の中では
 * enum_def_no_semi で末尾の ; を読まず、タグ番号を
 * enum_def_tag に残す。成功したら 0、失敗は -1 */
int parse_enum_def(void) {
    enum_def_tag = -1;
    if (!parse_ident())  /* "enum" 自体を読み直す */
        return -1;
    skip_spaces();
    char tag_buf[32];
    int tag_len = 0;
    int tg = -1;
    if (*cur == '{') {
        /* 匿名 enum: 合成タグを付ける */
        char *pre = "__anonE";
        while (pre[tag_len] != '\0') {
            tag_buf[tag_len] = pre[tag_len];
            tag_len++;
        }
        int n = netag;
        char dig[8];
        int nd = 0;
        if (n == 0)
            dig[nd++] = '0';
        while (n > 0) {
            dig[nd++] = (char)('0' + n % 10);
            n = n / 10;
        }
        while (nd > 0)
            tag_buf[tag_len++] = dig[--nd];
    } else if (is_ident_start(*cur)) {
        if (!parse_ident())
            return -1;
        tag_len = ident_len;
        for (int i = 0; i < tag_len; i++)
            tag_buf[i] = ident_buf[i];
        tg = find_enum_tag(tag_buf, tag_len);
        if (tg < 0 && find_struct_tag(tag_buf, tag_len) >= 0) {
            /* タグの名前空間は struct / union と共有 */
            errmsg = "そのタグ名は構造体で使われています";
            return -1;
        }
        skip_spaces();
    }
    if (*cur != '{') {
        errmsg = "enum の定義は enum [名前] { ... }; の形です";
        return -1;
    }
    cur++;
    int estart = necon;   /* この定義の列挙子の開始位置 */
    int ecount = 0;
    long next_val = 0;
    for (;;) {
        skip_spaces();
        if (*cur == '}') {
            cur++;
            break;
        }
        if (*cur == '\0') {
            errmsg = "enum の定義が閉じていません";
            return -1;
        }
        if (!parse_ident()) {
            errmsg = "列挙子には名前が必要です";
            return -1;
        }
        char ename[32];
        int elen = ident_len;
        for (int i = 0; i < elen; i++)
            ename[i] = ident_buf[i];
        long val = next_val;
        skip_spaces();
        if (*cur == '=') {
            cur++;
            int e = parse_expr();
            if (e < 0)
                return -1;
            if (eval_const(e, &val) != 1) {
                errmsg = "列挙子の値は定数式で書きます";
                return -1;
            }
        }
        if (val > 2147483647L || val < -2147483647L) {
            errmsg = "列挙子の値が大きすぎます";
            return -1;
        }
        next_val = val + 1;
        if (tg >= 0) {
            /* 再定義: 登録せず、既存の並びと比べる */
            if (ecount >= etag_ecount[tg]) {
                errmsg = "enum が違う構成で再定義されています";
                return -1;
            }
            int ei = etag_efirst[tg] + ecount;
            if (econ_name_len[ei] != elen ||
                econ_val[ei] != (int)val) {
                errmsg = "enum が違う構成で再定義されています";
                return -1;
            }
            int j = 0;
            while (j < elen && econ_names[ei * 32 + j] == ename[j])
                j++;
            if (j != elen) {
                errmsg = "enum が違う構成で再定義されています";
                return -1;
            }
        } else {
            int prev = find_enum_const(ename, elen);
            if (prev >= 0 && econ_val[prev] != (int)val) {
                errmsg = "列挙子が違う値で再定義されています";
                return -1;
            }
            if (necon >= cap_econ) {
                errmsg = econ_big_msg;
                return -1;
            }
            int ei = necon++;
            for (int i = 0; i < elen; i++)
                econ_names[ei * 32 + i] = ename[i];
            econ_names[ei * 32 + elen] = '\0';
            econ_name_len[ei] = elen;
            econ_val[ei] = (int)val;
        }
        ecount++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            continue;
        }
        if (*cur == '}') {
            cur++;
            break;
        }
        errmsg = "列挙子は , か } で区切ります";
        return -1;
    }
    if (!enum_def_no_semi &&
        !expect_char(';', "enum の定義の終わりには ; が必要です"))
        return -1;
    if (ecount == 0) {
        errmsg = "列挙子の無い enum は作れません";
        return -1;
    }
    if (tg >= 0) {
        if (ecount != etag_ecount[tg]) {
            errmsg = "enum が違う構成で再定義されています";
            return -1;
        }
        enum_def_tag = tg;
        return 0;
    }
    if (tag_len > 0) {
        if (netag >= 32) {
            errmsg = "enum は32個までです";
            return -1;
        }
        tg = netag++;
        for (int i = 0; i < tag_len; i++)
            etag_names[tg][i] = tag_buf[i];
        etag_names[tg][tag_len] = '\0';
        etag_name_len[tg] = tag_len;
        etag_efirst[tg] = estart;
        etag_ecount[tg] = ecount;
        enum_def_tag = tg;
    }
    return 0;
}

/* 配列初期化子の要素1つを読む (v40、設計は
 * doc/array-init.md): ノードは作らない (表が何万
 * 要素にもなるので、式の木を作っていたらノード表
 * が溢れる)。読めるのは符号つきの10進数・16進数・
 * 文字リテラルだけ。成功したら 1、失敗は 0 */
static int parse_init_const(long *out, int eet) {
    skip_spaces();
    int neg = 0;
    if (*cur == '-') {
        neg = 1;
        cur++;
        skip_spaces();
    } else if (*cur == '+') {
        cur++;
        skip_spaces();
    }
    long v;
    if (is_digit(*cur) &&
        !(cur[0] == '0' && (cur[1] == 'x' || cur[1] == 'X'))) {
        char *p = cur;
        while (is_digit(*p))
            p++;
        int is_fp = 0;
        if (*p == '.') {
            is_fp = 1;
            p++;
            while (is_digit(*p))
                p++;
        }
        if (*p == 'e' || *p == 'E') {
            char *q = p + 1;
            if (*q == '+' || *q == '-')
                q++;
            if (is_digit(*q)) {
                is_fp = 1;
                p = q;
                while (is_digit(*p))
                    p++;
            }
        }
        if (is_fp) {
            if (!(eet & 64)) {
                errmsg = "整数配列の初期化子に浮動小数点は書けません";
                return 0;
            }
            if ((eet & 15) == 4) {
                if (!fp_parse_bits_f32(cur, (int)(p - cur), &v))
                    return 0;
                if (neg)
                    v = v ^ (1L << 31);
            } else {
                if (!fp_parse_bits(cur, (int)(p - cur), &v))
                    return 0;
                if (neg)
                    v = v ^ (long)(1UL << 63);
            }
            cur = p;
            while (*cur == 'f' || *cur == 'F' || *cur == 'l' ||
                   *cur == 'L')
                cur++;
            *out = v;
            return 1;
        }
    }
    if (*cur == '\'') {
        /* 文字リテラル (parse_char_node と同じ読み方) */
        cur++;
        if (*cur == '\\') {
            cur++;
            if (*cur == 'n')
                v = '\n';
            else if (*cur == 't')
                v = '\t';
            else if (*cur == 'r')
                v = '\r';
            else if (*cur == 'a')
                v = 7;
            else if (*cur == 'b')
                v = 8;
            else if (*cur == 'f')
                v = 12;
            else if (*cur == 'v')
                v = 11;
            else if (*cur == '0' && !(cur[1] >= '0' && cur[1] <= '7'))
                v = 0;
            else if (*cur == '\\')
                v = '\\';
            else if (*cur == '\'')
                v = '\'';
            else if (*cur == '"')
                v = '"';
            else if (*cur >= '0' && *cur <= '7') {
                int w = 0;
                int n = 0;
                while (n < 3 && *cur >= '0' && *cur <= '7') {
                    w = w * 8 + (*cur - '0');
                    cur++;
                    n++;
                }
                cur--;
                v = w;
            } else {
                errmsg = "使えるエスケープは \\n \\t \\r \\0 \\\\ \\' \\\" と8進数だけです";
                return 0;
            }
            cur++;
        } else if (*cur == '\'' || *cur == '\0') {
            errmsg = "文字リテラルが空か、閉じていません";
            return 0;
        } else {
            v = (unsigned char)*cur;
            cur++;
        }
        if (*cur != '\'') {
            errmsg = "文字リテラルは1文字だけです (閉じの ' が必要です)";
            return 0;
        }
        cur++;
    } else if (cur[0] == '0' && (cur[1] == 'x' || cur[1] == 'X')) {
        /* 16進数 (parse_number_node と同じ畳み方) */
        cur += 2;
        if (hex_value(*cur) < 0) {
            errmsg = "0x の後には16進数の数字が必要です";
            return 0;
        }
        unsigned long uv = 0;
        while (hex_value(*cur) >= 0) {
            uv = uv * 16ul + (unsigned long)hex_value(*cur);
            if (uv > 0xFFFFFFFFul) {
                errmsg = "16進数が大きすぎます (32ビットまで)";
                return 0;
            }
            cur++;
        }
        while (*cur == 'u' || *cur == 'U' || *cur == 'l' ||
               *cur == 'L')
            cur++;
        v = (long)(unsigned int)uv;
        if (v >= 0x80000000L)
            v = v - 0x80000000L - 0x80000000L;
    } else if (is_digit(*cur)) {
        int dv = parse_number_value();
        if (dv < 0)
            return 0;
        v = dv;
    } else if (is_ident_start(*cur)) {
        /* 列挙子も要素にできる (v47) */
        if (!parse_ident())
            return 0;
        int ec = find_enum_const(ident_buf, ident_len);
        if (ec < 0) {
            errmsg = "配列の初期化子は数値の定数だけです";
            return 0;
        }
        v = econ_val[ec];
    } else {
        errmsg = "配列の初期化子は数値の定数だけです";
        return 0;
    }
    v = neg ? -v : v;
    if (eet & 64) {
        if ((eet & 15) == 4)
            v = fp_f32_bits_from_long(v);
        else
            v = fp_bits_from_long(v);
    }
    *out = v;
    return 1;
}

/* 初期化子の { ... } の中身を読む (v40)。開きの
 * { は消費済みの前提で、閉じの } まで消費する。
 * 値は値プールへ来た順に足し、読んだ要素数を返す
 * (失敗は -1)。行ごとの { } は入れ子で呼んで
 * 平らに読む (2次元の書き方の吸収) */
static int parse_init_values(int eet) {
    int count = 0;
    skip_spaces();
    if (*cur == '}') {
        cur++;
        return 0;
    }
    for (;;) {
        skip_spaces();
        if (*cur == '{') {
            cur++;
            int sub = parse_init_values(eet);
            if (sub < 0)
                return -1;
            count = count + sub;
        } else {
            long v;
            if (!parse_init_const(&v, eet))
                return -1;
            if (arr_init_used >= cap_arrpool) {
                errmsg = arrpool_big_msg;
                return -1;
            }
            arr_init_pool[arr_init_used] = v;
            arr_init_used = arr_init_used + 1;
            count++;
        }
        skip_spaces();
        if (*cur == ',') {
            cur++;
            skip_spaces();
            if (*cur == '}') {
                cur++;
                return count;
            }
            continue;
        }
        if (*cur == '}') {
            cur++;
            return count;
        }
        errmsg = "初期化子は , か } で区切ります";
        return -1;
    }
}

/* 配列宣言の初期化子を読む (v40)。= は消費済み。
 * 値をプールに貯めてから大きさを確定し、配列を
 * 名簿に載せて初期値を結び付ける。rows が -1 なら
 * 大きさの省略で、要素数から決める (2次元は
 * 1次元目だけ)。成功したら宣言ノード、失敗は -1 */
static int parse_array_init(char *name, int len, int rows, int cols,
                            int esize, int etype, int strct,
                            int plevel) {
    int start = arr_init_used;
    int count = 0;
    skip_spaces();
    if (*cur == '"') {
        /* 文字列リテラル (1次元の char 配列だけ) */
        if (esize != 1 || plevel != 0 || cols > 0) {
            errmsg = "文字列で初期化できるのは char の配列だけです";
            return -1;
        }
        int node = parse_string_node();
        if (node < 0)
            return -1;
        int si = node_val[node];
        int slen = str_len[si];
        if (rows >= 0 && slen > rows) {
            errmsg = "文字列が配列より長いです";
            return -1;
        }
        /* 末尾の 0 は、大きさに余りがあるときだけ
         * 数に入れる (C の約束どおり) */
        count = slen;
        if (rows < 0 || rows > slen)
            count = slen + 1;
        for (int i = 0; i < count; i++) {
            if (arr_init_used >= cap_arrpool) {
                errmsg = arrpool_big_msg;
                return -1;
            }
            if (i < slen)
                arr_init_pool[arr_init_used] =
                    (unsigned char)str_pool[str_off[si] + i];
            else
                arr_init_pool[arr_init_used] = 0;
            arr_init_used = arr_init_used + 1;
        }
    } else if (*cur == '{') {
        cur++;
        count = parse_init_values(etype);
        if (count < 0)
            return -1;
    } else {
        errmsg = "配列の初期化子は { } か文字列です";
        return -1;
    }
    if (!expect_char(';', "宣言の終わりには ; が必要です"))
        return -1;
    if (rows < 0) {
        /* 大きさの省略: 要素数から決める */
        if (cols > 0)
            rows = (count + cols - 1) / cols;
        else
            rows = count;
        if (rows < 1) {
            errmsg = "初期化子が空です";
            return -1;
        }
    }
    int cap = cols > 0 ? rows * cols : rows;
    if (count > cap) {
        errmsg = "初期化子が配列より多いです";
        return -1;
    }
    int a = define_array_s(name, len, rows, cols, esize, etype,
                           strct, plevel);
    if (a < 0)
        return -1;
    if (arr_init_cnt[a] > 0) {
        errmsg = "初期値は一つだけです";
        return -1;
    }
    arr_init_off[a] = start;
    arr_init_cnt[a] = count;
    /* 実体が届く末尾は「最後の 0 でないバイト」まで。
     * 末尾の 0 はローダのゼロ埋めに任せる (一括版と
     * リンク版でファイルの形を揃えるための約束) */
    int tend = 0;
    for (int e = count - 1; e >= 0 && tend == 0; e--) {
        unsigned long v = (unsigned long)arr_init_pool[start + e];
        for (int b = esize - 1; b >= 0; b--) {
            if (((v >> (8 * b)) & 0xff) != 0) {
                tend = e * esize + b + 1;
                break;
            }
        }
    }
    int end = arr_off[a] + tend;
    if (end > arr_init_end)
        arr_init_end = end;
    return new_node(NODE_DECL, a, 0, 0);
}

/* 関数ポインタの配列の初期化子を読む (v44)。= は
 * 消費済み。要素は関数名 (その住所) か 0 だけ。
 * 住所はリンク時にしか決まらないので、池には 0 を
 * 置き、関数参照は別表 (arr_fref_off / arr_fref_func)
 * に控える。末尾の扱いは parse_array_init と同じ
 * 約束だが、関数参照のある要素は「0 でない」もの
 * として数える (住所が入るので実体が届く) */
static int parse_funcptr_array_init(char *name, int len,
                                    int rows, int cols,
                                    int sig) {
    if (cols > 0) {
        errmsg = "関数ポインタの配列の初期化は1次元だけです";
        return -1;
    }
    int start = arr_init_used;
    int count = 0;
    skip_spaces();
    if (*cur != '{') {
        errmsg = "配列の初期化子は { } で書きます";
        return -1;
    }
    cur++;
    skip_spaces();
    if (*cur == '}') {
        errmsg = "初期化子が空です";
        return -1;
    }
    for (;;) {
        skip_spaces();
        if (arr_init_used >= cap_arrpool) {
            errmsg = arrpool_big_msg;
            return -1;
        }
        if (is_ident_start(*cur)) {
            if (!parse_ident())
                return -1;
            int f = find_func(ident_buf, ident_len);
            if (f < 0) {
                errmsg = "初期化子に置けるのは定義済みの関数名か 0 だけです";
                return -1;
            }
            if (func_sig[f] != sig) {
                errmsg = "関数ポインタの型 (署名) が合いません";
                return -1;
            }
            if (arr_nfref >= cap_fref) {
                errmsg = "関数ポインタの初期化子が多すぎます";
                return -1;
            }
            arr_fref_off[arr_nfref] = arr_init_used;
            arr_fref_func[arr_nfref] = f;
            arr_nfref++;
            func_called[f] = 1;
            arr_init_pool[arr_init_used] = 0;
            arr_init_used++;
        } else if (is_digit(*cur)) {
            long v;
            if (!parse_init_const(&v, 8))
                return -1;
            if (v != 0) {
                errmsg = "初期化子に置けるのは定義済みの関数名か 0 だけです";
                return -1;
            }
            arr_init_pool[arr_init_used] = 0;
            arr_init_used++;
        } else {
            errmsg = "初期化子に置けるのは定義済みの関数名か 0 だけです";
            return -1;
        }
        count++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            skip_spaces();
            if (*cur == '}')
                break;  /* 末尾のカンマは受ける */
            continue;
        }
        break;
    }
    if (!expect_char('}', "初期化子の終わりには } が必要です"))
        return -1;
    if (!expect_char(';', "宣言の終わりには ; が必要です"))
        return -1;
    if (rows < 0)
        rows = count;
    if (count > rows) {
        errmsg = "初期化子が配列より多いです";
        return -1;
    }
    int a = define_array_s(name, len, rows, 0, 8, 8, -1, 0);
    if (a < 0)
        return -1;
    if (arr_init_cnt[a] > 0) {
        errmsg = "初期値は一つだけです";
        return -1;
    }
    arr_fsig[a] = (char)(sig + 1);
    arr_init_off[a] = start;
    arr_init_cnt[a] = count;
    int tend = 0;
    for (int e = count - 1; e >= 0 && tend == 0; e--) {
        if (arr_init_pool[start + e] != 0 ||
            fref_at(start + e) >= 0)
            tend = (e + 1) * 8;
    }
    int end = arr_off[a] + tend;
    if (end > arr_init_end)
        arr_init_end = end;
    return new_node(NODE_DECL, a, 0, 0);
}

/* --- 構造体のローカル初期化子 (v45、設計は
 * doc/struct-value.md) ---
 *   struct P p = { 値, { 入れ子 }, ... };
 * を、宣言の直後に実行される「メンバへの代入文の並び」
 * に parse の時点で展開する。生成側に新しい仕組みは
 * 要らない (代入文は v45 の丸ごと代入と要素への
 * 書き込みで処理できる)。書かれなかったメンバは
 * C の作法どおり 0 で埋める。入れ子の構造体や配列の
 * メンバは { } で囲む形だけを受ける (波かっこの
 * 省略は受けない)。基底 (base) は変数やメンバを表す
 * ノードで、代入文の並びは node_next の鎖で繋ぎ、
 * 末尾のノードを返す (失敗は -1) */
int parse_struct_init(int base, int tag, int tail);
int parse_member_init(int base, int mi, int tail);
int parse_array_member_init(int base, int mi, int tail);
int parse_string_member_init(int base, int mi, int tail);
int parse_elem_init(int base, int mi, int idx, int tail);
int init_zero_struct(int base, int tag, int tail);
int init_zero_member(int base, int mi, int tail);
int init_zero_elem(int base, int mi, int idx, int tail);

/* 代入文を1つ鎖の末尾に足し、新しい末尾を返す */
static int init_chain_store(int tail, int elem, int val) {
    int st = new_node(NODE_ELEM_STORE, 0, elem, val);
    if (st < 0)
        return -1;
    node_next[tail] = st;
    return st;
}

static int parse_struct_init(int base, int tag, int tail) {
    cur++;  /* '{' を消費 (呼び側で確認済み) */
    int nmem = stag_mcount[tag];
    int i = 0;
    skip_spaces();
    if (*cur == '}') {
        cur++;
        /* 値が無い: 全メンバ 0 埋め */
        for (int j = 0; j < nmem; j++) {
            tail = init_zero_member(base, struct_member_at(tag, j), tail);
            if (tail < 0)
                return -1;
        }
        return tail;
    }
    for (;;) {
        if (i >= nmem) {
            errmsg = "初期化子がメンバの数より多いです";
            return -1;
        }
        if (stag_union[tag] && i >= 1) {
            /* union の初期化子は先頭のメンバだけ (v47) */
            errmsg = "union の初期化子は先頭のメンバだけです";
            return -1;
        }
        tail = parse_member_init(base, struct_member_at(tag, i), tail);
        if (tail < 0)
            return -1;
        i++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            skip_spaces();
            if (*cur == '}') {
                cur++;
                break;
            }
            continue;
        }
        if (*cur == '}') {
            cur++;
            break;
        }
        errmsg = "初期化子は , か } で区切ります";
        return -1;
    }
    /* 書かれなかったメンバは 0 埋め。union は同じ場所を
     * 後から 0 で消してしまうので、埋めない (v47) */
    if (!stag_union[tag]) {
        for (int j = i; j < nmem; j++) {
            tail = init_zero_member(base, struct_member_at(tag, j), tail);
            if (tail < 0)
                return -1;
        }
    }
    return tail;
}

static int parse_member_init(int base, int mi, int tail) {
    skip_spaces();
    if (smem_count[mi] > 0) {
        /* 配列メンバ: { } か、char の配列なら文字列 */
        if (*cur == '{')
            return parse_array_member_init(base, mi, tail);
        if (*cur == '"' && smem_plevel[mi] == 0 &&
            smem_struct[mi] == 0 && (smem_etype[mi] & 15) == 1)
            return parse_string_member_init(base, mi, tail);
        errmsg = "配列メンバの初期化は { } か文字列で書きます";
        return -1;
    }
    if (smem_struct[mi] > 0 && smem_plevel[mi] == 0 &&
        *cur == '{') {
        /* 構造体メンバ: 入れ子の初期化子 */
        int mbase = new_node(NODE_MEMBER, mi, base, 0);
        if (mbase < 0)
            return -1;
        return parse_struct_init(mbase, smem_struct[mi] - 1,
                                 tail);
    }
    /* スカラ・ポインタ・関数ポインタのメンバ、または
     * 構造体の値の式: 普通の式として読む */
    int expr = parse_expr();
    if (expr < 0)
        return -1;
    int elem = new_node(NODE_MEMBER, mi, base, 0);
    if (elem < 0)
        return -1;
    return init_chain_store(tail, elem, expr);
}

static int parse_array_member_init(int base, int mi, int tail) {
    cur++;  /* '{' を消費 */
    int n = smem_count[mi];
    int i = 0;
    skip_spaces();
    if (*cur == '}') {
        cur++;
        for (int j = 0; j < n; j++) {
            tail = init_zero_elem(base, mi, j, tail);
            if (tail < 0)
                return -1;
        }
        return tail;
    }
    for (;;) {
        if (i >= n) {
            errmsg = "初期化子が要素の数より多いです";
            return -1;
        }
        tail = parse_elem_init(base, mi, i, tail);
        if (tail < 0)
            return -1;
        i++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            skip_spaces();
            if (*cur == '}') {
                cur++;
                break;
            }
            continue;
        }
        if (*cur == '}') {
            cur++;
            break;
        }
        errmsg = "初期化子は , か } で区切ります";
        return -1;
    }
    for (int j = i; j < n; j++) {
        tail = init_zero_elem(base, mi, j, tail);
        if (tail < 0)
            return -1;
    }
    return tail;
}

static int parse_string_member_init(int base, int mi, int tail) {
    int s = parse_string_node();
    if (s < 0)
        return -1;
    int idx = node_val[s];
    int len = str_len[idx];
    int n = smem_count[mi];
    /* 文字の並びを置き、残りは 0 (最初の一つが終端) */
    if (len > n) {
        errmsg = "文字列がメンバの配列より長いです";
        return -1;
    }
    for (int j = 0; j < n; j++) {
        int b = j < len ? (unsigned char)str_pool[str_off[idx] + j]
                        : 0;
        int num = new_node(NODE_NUM, b, 0, 0);
        if (num < 0)
            return -1;
        int inum = new_node(NODE_NUM, j, 0, 0);
        if (inum < 0)
            return -1;
        /* MELEM の基底はメンバそのものを表すノード
         * (parse_postfix の形と同じ) */
        int mnode = new_node(NODE_MEMBER, mi, base, 0);
        if (mnode < 0)
            return -1;
        int elem = new_node(NODE_MELEM, mi, mnode, inum);
        if (elem < 0)
            return -1;
        tail = init_chain_store(tail, elem, num);
        if (tail < 0)
            return -1;
    }
    return tail;
}

static int parse_elem_init(int base, int mi, int idx, int tail) {
    skip_spaces();
    int inum = new_node(NODE_NUM, idx, 0, 0);
    if (inum < 0)
        return -1;
    int mnode = new_node(NODE_MEMBER, mi, base, 0);
    if (mnode < 0)
        return -1;
    int ebase = new_node(NODE_MELEM, mi, mnode, inum);
    if (ebase < 0)
        return -1;
    if (smem_struct[mi] > 0 && smem_plevel[mi] == 0 &&
        *cur == '{')
        /* 構造体の要素: 入れ子の初期化子 */
        return parse_struct_init(ebase, smem_struct[mi] - 1,
                                 tail);
    int expr = parse_expr();
    if (expr < 0)
        return -1;
    return init_chain_store(tail, ebase, expr);
}

static int init_zero_struct(int base, int tag, int tail) {
    int nmem = stag_mcount[tag];
    for (int j = 0; j < nmem; j++) {
        tail = init_zero_member(base, struct_member_at(tag, j), tail);
        if (tail < 0)
            return -1;
    }
    return tail;
}

static int init_zero_member(int base, int mi, int tail) {
    if (smem_count[mi] > 0) {
        for (int j = 0; j < smem_count[mi]; j++) {
            tail = init_zero_elem(base, mi, j, tail);
            if (tail < 0)
                return -1;
        }
        return tail;
    }
    if (smem_struct[mi] > 0 && smem_plevel[mi] == 0) {
        int mbase = new_node(NODE_MEMBER, mi, base, 0);
        if (mbase < 0)
            return -1;
        return init_zero_struct(mbase, smem_struct[mi] - 1,
                                tail);
    }
    int elem = new_node(NODE_MEMBER, mi, base, 0);
    if (elem < 0)
        return -1;
    int zero = new_node(NODE_NUM, 0, 0, 0);
    if (zero < 0)
        return -1;
    return init_chain_store(tail, elem, zero);
}

static int init_zero_elem(int base, int mi, int idx, int tail) {
    int inum = new_node(NODE_NUM, idx, 0, 0);
    if (inum < 0)
        return -1;
    int mnode = new_node(NODE_MEMBER, mi, base, 0);
    if (mnode < 0)
        return -1;
    int ebase = new_node(NODE_MELEM, mi, mnode, inum);
    if (ebase < 0)
        return -1;
    if (smem_struct[mi] > 0 && smem_plevel[mi] == 0)
        return init_zero_struct(ebase, smem_struct[mi] - 1,
                                tail);
    int zero = new_node(NODE_NUM, 0, 0, 0);
    if (zero < 0)
        return -1;
    return init_chain_store(tail, ebase, zero);
}

/* 宣言の文を読む (v21 で変数宣言を追加):
 *   型 名前 [ 大きさ ] ;         配列の宣言 (要素の大きさは
 *   型 名前 [ 行 ] [ 列 ] ;       型から決まる、v23。2次元も)
 *   型 名前 [ 大きさ ] = { ... }; 配列の初期化子 (v40、
 *   型 名前 [ ] = "..." ;         ファイル範囲だけ)
 *   型 名前 = 式 ;         初期化つきの変数宣言
 *   型 名前 ;              変数の宣言だけ (値は不定。グローバル
 *                          は静的領域で 0 始まり)
 * 変数の宣言は、その場所 (関数の中ならローカル、外なら
 * グローバル) に変数を作る。成功したらノード番号、失敗は -1 */
static int sl_mangle_counter;

/* 関数内 static の実体の名前を作る (v64):
 * 「関数名 \x01 変数名」(\x01 は識別子に
 * 現れないので利用者の名前と衝突しない)。
 * 31字に収まらないときは「\x01st 連番」。
 * 長さを返す */
static int sl_mangle(char *out, int func, char *name, int len) {
    int fl = func_name_len[func];
    if (fl + 1 + len <= 31) {
        int n = 0;
        for (int i = 0; i < fl; i++)
            out[n++] = func_names[func * 32 + i];
        out[n++] = 1;
        for (int i = 0; i < len; i++)
            out[n++] = name[i];
        return n;
    }
    int n = 0;
    out[n++] = 1;
    out[n++] = 's';
    out[n++] = 't';
    int c = sl_mangle_counter++;
    if (c >= 10)
        out[n++] = (char)('0' + c / 10);
    out[n++] = (char)('0' + c % 10);
    return n;
}

/* 関数内 static の対応表 (v64、設計は doc/qualifiers.md):
 * 実体は大域の置き場に置くので、「どの関数の・どの
 * 名前か」から実体の番号を引く表が要る */
static int *sl_func;
static char *sl_name;  /* cap_sl 行 x 32 (平らに確保、v65) */
static int *sl_len;
static int *sl_idx;
static char *sl_arr;  /* 1 = 配列の実体 */
static int *sl_scope;  /* 宣言時のスコープ深さ (v73)。
                        * ブロックを出たものは -2 */


/* 宣言層の表の確保 (v65)。main の setup_tables から */
int alloc_decl_tables(void) {
    msg_num(econ_big_msg, "列挙子は", cap_econ, "個までです");
    msg_num(arrpool_big_msg, "配列の初期化子が多すぎます (合計",
            cap_arrpool, "要素まで)");
    sl_func = (int *)xalloc((long)cap_sl * 4);
    sl_name = xalloc((long)cap_sl * 32);
    sl_len = (int *)xalloc((long)cap_sl * 4);
    sl_idx = (int *)xalloc((long)cap_sl * 4);
    sl_arr = xalloc(cap_sl);
    sl_scope = (int *)xalloc((long)cap_sl * 4);
    if (!sl_func || !sl_name || !sl_len || !sl_idx || !sl_arr ||
        !sl_scope)
        return 0;
    return 1;
}
int nsl;

/* 見えている最も内側のものを返す (v73)。
 * 見つけた深さは sl_found_depth に置く */
int sl_lookup(int func, char *name, int len, int is_array) {
    for (int i = nsl - 1; i >= 0; i--) {
        if (sl_func[i] != func || sl_arr[i] != is_array ||
            sl_len[i] != len || sl_scope[i] < 0)
            continue;
        int j = 0;
        while (j < len && sl_name[i * 32 + j] == name[j])
            j++;
        if (j == len) {
            sl_found_depth = sl_scope[i];
            return sl_idx[i];
        }
    }
    return -1;
}

/* ブロックを出るとき、その深さの static を
 * 見えなくする (v73。実体は残る) */
void sl_scope_exit(int func, int depth) {
    for (int i = 0; i < nsl; i++) {
        if (sl_func[i] == func && sl_scope[i] == depth)
            sl_scope[i] = -2;
    }
}

static int sl_register(int func, char *name, int len, int idx,
                int is_array) {
    if (nsl >= cap_sl) {
        errmsg = "static な局所変数が多すぎます";
        return -1;
    }
    int i = nsl++;
    sl_func[i] = func;
    for (int j = 0; j < len; j++)
        sl_name[i * 32 + j] = name[j];
    sl_len[i] = len;
    sl_idx[i] = idx;
    sl_arr[i] = (char)is_array;
    sl_scope[i] = parse_scope_depth;
    return 0;
}

/* 修飾子の生ビット (1 = static、2 = const、4 = volatile)
 * を、宣言のポインタ段数を見て var_qual の符号化に
 * 直す (v64)。raw は型の前の分、trailing は * の
 * 後ろの分 (こちらは常に対象そのものへの修飾) */
int qual_resolve(int raw, int trailing, int plevel) {
    int q = 0;
    if (trailing & 1) q |= 1;
    if (trailing & 2) q |= 2;
    if (trailing & 4) q |= 4;
    if (raw & 1) q |= 1;
    if (raw & 8) q |= 64;  /* extern (v79) */
    if (plevel >= 1) {
        if (raw & 2) q |= 16;
        if (raw & 4) q |= 8;
    } else {
        if (raw & 2) q |= 2;
        if (raw & 4) q |= 4;
    }
    return q;
}

/* 対応表を空にする (v64): parse_program の
 * 頭で呼ぶ。nsl はこの断片が持つ */
void sl_reset(void) {
    nsl = 0;
}

int parse_fptr_params(int ret_et, int ret_pl, int ret_st,
                             int ret_fs, int *sig_out);

/* 関数ポインタの宣言子を読む (v44、設計は
 * doc/funcptr.md): カーソルは '(' の位置。
 *   ( * [名前] [ [大きさ] ] ) ( 引数の型の並び )
 * 名前は name_out / *len_out へ (無ければ *len_out = 0)、
 * [大きさ] があれば *arr_out へ (無ければ -1)、署名は
 * *sig_out へ。ret_* は戻り値の型 (parse_type の結果)。
 * 成功したら 1、失敗は 0 */
int parse_fptr_decl(int ret_et, int ret_pl, int ret_st,
                    int ret_fs, char *name_out,
                    int *len_out, int *arr_out,
                    int *sig_out) {
    *len_out = 0;
    *arr_out = -1;
    if (!expect_char('(', "関数ポインタの宣言は (*名前) (引数) の形です"))
        return 0;
    skip_spaces();
    if (*cur != '*') {
        errmsg = "関数ポインタの宣言は (*名前) (引数) の形です";
        return 0;
    }
    cur++;
    skip_spaces();
    if (is_ident_start(*cur)) {
        if (!parse_ident())
            return 0;
        *len_out = ident_len;
        for (int i = 0; i < ident_len; i++)
            name_out[i] = ident_buf[i];
        skip_spaces();
    }
    if (*cur == '[') {
        /* (*名前[N]) の形: 関数ポインタの配列 */
        cur++;
        skip_spaces();
        int size = parse_const_value();
        if (size < 1 || size > 1048576) {
            errmsg = "配列の大きさは 1 から 1048576 までです";
            return 0;
        }
        if (!expect_char(']', "配列の大きさの後には ] が必要です"))
            return 0;
        *arr_out = size;
        skip_spaces();
    }
    if (!expect_char(')', "関数ポインタの宣言子の後には ) が必要です"))
        return 0;
    return parse_fptr_params(ret_et, ret_pl, ret_st, ret_fs,
                             sig_out);
}

/* 関数ポインタの引数の型の並びを読む (v44): カーソルは
 * 引数の '(' の位置。(void) は引数なし。() だけの形は
 * 引数の型を書かない C89 の形で、署名の variadic 欄に
 * 2 を入れて区別する (呼び出しの引数の数は検査せず、
 * 渡し方は通常のレジスタ渡し。可変長 ... の 1 とは別。
 * Berkeley DB 1.85 db.c の (int (*)())__dberr が入口)。
 * 引数の名前はあっても捨てる。署名を引いて *sig_out に
 * 入れる */
static int parse_fptr_params(int ret_et, int ret_pl, int ret_st,
                             int ret_fs, int *sig_out) {
    int pet[8];
    int ppl[8];
    int pst[8];
    int pfs[8];
    int np = 0;
    int variadic = 0;  /* 可変長 (v66) */
    if (!expect_char('(', "関数ポインタの引数は ( で始めます"))
        return 0;
    skip_spaces();
    if (*cur == ')') {
        cur++;
        int s = sig_intern(ret_et, ret_pl, ret_st, ret_fs,
                           0, 2);
        if (s < 0)
            return 0;
        *sig_out = s;
        return 1;
    }
    {
        /* (void) の先読み (parse_funcdef と同じやり方) */
        char *save_v = cur;
        if (parse_ident() && ident_is("void") && !is_ptr_ahead()) {
            skip_spaces();
            if (*cur == ')') {
                cur++;
                int s = sig_intern(ret_et, ret_pl, ret_st,
                                   ret_fs, 0, 0);
                if (s < 0)
                    return 0;
                *sig_out = s;
                return 1;
            }
        }
        cur = save_v;
    }
    for (;;) {
        if (np >= 8) {
            errmsg = "引数は8つまでです";
            return 0;
        }
        skip_spaces();
        if (cur[0] == '.' && cur[1] == '.' && cur[2] == '.') {
            /* 可変長 (v66): ... は最後に1つだけ */
            if (np == 0) {
                errmsg = "... の前に名前つき引数が1つ以上必要です";
                return 0;
            }
            cur += 3;
            variadic = 1;
            skip_spaces();
            break;
        }
        if (!parse_type()) {
            errmsg = "引数は 型 の形で書きます";
            return 0;
        }
        pet[np] = parse_type_etype;
        ppl[np] = parse_type_plevel;
        pst[np] = parse_type_struct;
        pfs[np] = parse_type_fsig;
        skip_spaces();
        if (*cur == '(') {
            /* 入れ子の関数ポインタ引数 (int (*)(...) の形) */
            char dummy[32];
            int dlen;
            int darr;
            int nsig;
            if (!parse_fptr_decl(pet[np], ppl[np], pst[np],
                                 pfs[np], dummy, &dlen, &darr,
                                 &nsig))
                return 0;
            if (darr >= 0) {
                errmsg = "関数ポインタの配列は引数にできません";
                return 0;
            }
            pet[np] = 8;
            ppl[np] = 0;
            pst[np] = -1;
            pfs[np] = nsig + 1;
        } else if (is_ident_start(*cur)) {
            /* 引数の名前は捨てる */
            if (!parse_ident())
                return 0;
        }
        skip_spaces();
        if (*cur == '[') {
            /* 配列の形の引数 (v76): char *argv[] は
             * char ** と同じ署名になる */
            cur++;
            skip_spaces();
            if (*cur != ']') {
                if (parse_const_value() < 0)
                    return 0;
            }
            if (!expect_char(']', "引数の [ の後には ] が必要です"))
                return 0;
            ppl[np]++;
        }
        np++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            continue;
        }
        break;
    }
    if (!expect_char(')', "引数の後には ) が必要です"))
        return 0;
    if (variadic && ((ret_st >= 0 && ret_pl == 0))) {
        errmsg = "可変長関数は構造体を返せません";
        return 0;
    }
    if (variadic) {
        for (int i = 0; i < np; i++) {
            if (pst[i] >= 0 && ppl[i] == 0) {
                errmsg = "可変長関数に構造体の引数は使えません";
                return 0;
            }
        }
    }
    {
        for (int i = 0; i < np; i++) {
            sig_scr_pet[i] = pet[i];
            sig_scr_ppl[i] = ppl[i];
            sig_scr_pst[i] = pst[i];
            sig_scr_pfs[i] = pfs[i];
        }
        int s = sig_intern(ret_et, ret_pl, ret_st, ret_fs, np,
                           variadic);
        if (s < 0)
            return 0;
        *sig_out = s;
    }
    return 1;
}

/* 宣言で * の後ろに来た修飾子を読む (v64):
 * int * volatile p の形。修飾子でなければ
 * カーソルを戻す。生ビット (1 = static、
 * 2 = const、4 = volatile) で返す */
int scan_trailing_quals(void) {
    int q = 0;
    for (;;) {
        skip_spaces();
        if (!is_ident_start(*cur))
            break;
        char *save = cur;
        if (!parse_ident())
            break;
        if (ident_is("static"))
            q |= 1;
        else if (ident_is("const"))
            q |= 2;
        else if (ident_is("volatile"))
            q |= 4;
        else {
            cur = save;
            break;
        }
    }
    return q;
}

/* 宣言の変数を名簿に載せる (v64): 関数内
 * static なら実体を大域に作って対応表に
 * 登録する。通常は define_var_full そのまま。
 * 失敗したら -1。初期化子つきの宣言かは
 * quals の bit5 (32) で運ぶ (引数は8つまで
 * なので、fsig の +1 と同じ畳み方をする。
 * ビットは名簿に残さない) */
static int decl_define_var(char *name, int len, int bsize,
                           int plevel, int etype, int strct,
                           int nslots, int quals) {
    int with_init = (quals & 32) != 0;
    quals = quals & 95;  /* extern の 64 は残す (v79) */
    if ((quals & 1) && parse_cur_func >= 0) {
        int found = sl_lookup(parse_cur_func, name, len, 0);
        if (found >= 0 && sl_found_depth == parse_scope_depth) {
            if (with_init) {
                errmsg = "初期値は一つだけです";
                return -1;
            }
            return found;
        }
        char mname[32];
        int mlen = sl_mangle(mname, parse_cur_func, name, len);
        int save_cf = parse_cur_func;
        parse_cur_func = -1;
        int var = define_var_full(mname, mlen, bsize, plevel, 1,
                                  etype, strct, nslots);
        parse_cur_func = save_cf;
        if (var < 0)
            return -1;
        var_qual[var] = (char)quals;
        if (sl_register(save_cf, name, len, var, 0) < 0)
            return -1;
        return var;
    }
    if ((quals & 64) && with_init) {
        errmsg = "extern 宣言に初期値は付けられません";
        return -1;
    }
    int before = nvar;
    int var = define_var_full(name, len, bsize, plevel, 1,
                              etype, strct, nslots);
    if (var >= 0 && nvar > before)
        var_qual[var] = (char)quals;  /* 修飾子は最初の
                             * 宣言のものが勝つ (合併した
                             * 宣言では付け替えない、v64) */
    else if (var >= 0 && !(quals & 64))
        var_qual[var] = (char)(var_qual[var] & ~64);
        /* extern 宣言の後に実体の宣言が来たら
         * 実体になる (v79、doc/extern.md) */
    return var;
}

/* 関数内 static な配列の初期化 (v64): 実体を
 * 大域として作るため、parse_cur_func を外して
 * から通常の初期化の経路を呼ぶ */
static int decl_static_array_init(char *name, int len, int size,
                                  int cols, int esize, int eet,
                                  int strct, int plevel) {
    if (sl_lookup(parse_cur_func, name, len, 1) >= 0 &&
        sl_found_depth == parse_scope_depth) {
        errmsg = "初期値は一つだけです";
        return -1;
    }
    char mname[32];
    int mlen = sl_mangle(mname, parse_cur_func, name, len);
    int save_cf = parse_cur_func;
    parse_cur_func = -1;
    int nd = parse_array_init(mname, mlen, size, cols, esize,
                              eet, strct, plevel);
    parse_cur_func = save_cf;
    if (nd < 0)
        return -1;
    if (sl_register(save_cf, name, len, node_val[nd], 1) < 0)
        return -1;
    return nd;
}

static int arr_init_tmpl_counter;

/* ローカル配列の初期化 (v69、設計は
 * doc/local-array-init.md): 値は静的テンプレート
 * (隠れた大域配列) として v40 の経路で運び、
 * 宣言文 (NODE_ARR_INIT) がフレームへ写す。
 * テンプレートの名前は static のマングルに
 * 「\x01 t 連番」を足したもの。\x01 は識別子に
 * 現れないので、利用者の名前とも static の
 * 実体とも衝突しない */
static int decl_local_array_init(char *name, int len, int size,
                                 int cols, int esize, int eet) {
    char mname[32];
    int mlen = sl_mangle(mname, parse_cur_func, name, len);
    int c = arr_init_tmpl_counter++;
    char dig[8];
    int ndig = 0;
    if (c == 0)
        dig[ndig++] = '0';
    while (c > 0) {
        dig[ndig++] = (char)('0' + c % 10);
        c = c / 10;
    }
    if (mlen + 2 + ndig > 31) {
        /* 元のマングルが長すぎるときは短い形に倒す */
        mlen = 0;
        mname[mlen++] = 1;
        mname[mlen++] = 't';
    } else {
        mname[mlen++] = 1;
        mname[mlen++] = 't';
    }
    while (ndig > 0)
        mname[mlen++] = dig[--ndig];
    int save_cf = parse_cur_func;
    parse_cur_func = -1;
    int nd = parse_array_init(mname, mlen, size, cols, esize,
                              eet, -1, 0);
    parse_cur_func = save_cf;
    if (nd < 0)
        return -1;
    int tmpl = node_val[nd];
    int a = define_array_s(name, len, arr_size[tmpl],
                           arr_cols[tmpl], esize, eet, -1, 0);
    if (a < 0)
        return -1;
    return new_node(NODE_ARR_INIT, a, tmpl, 0);
}

/* 関数内 static な関数ポインタ配列の初期化
 * (v64): decl_static_array_init の fsig 版。
 * 引数8つの上限のため2つに分けた */
static int decl_static_fptr_array_init(char *name, int len,
                                       int size, int cols,
                                       int fsig) {
    if (sl_lookup(parse_cur_func, name, len, 1) >= 0 &&
        sl_found_depth == parse_scope_depth) {
        errmsg = "初期値は一つだけです";
        return -1;
    }
    char mname[32];
    int mlen = sl_mangle(mname, parse_cur_func, name, len);
    int save_cf = parse_cur_func;
    parse_cur_func = -1;
    int nd = parse_funcptr_array_init(mname, mlen, size, cols,
                                      fsig - 1);
    parse_cur_func = save_cf;
    if (nd < 0)
        return -1;
    if (sl_register(save_cf, name, len, node_val[nd], 1) < 0)
        return -1;
    return nd;
}

/* 未完成の構造体の実体化を止める。前方宣言された
 * タグはポインタなら宣言できるが、値の変数・配列は
 * 完成後でなければ大きさが決まらない。extern 宣言も
 * 同じ扱いにする (置き場のスロット数が宣言時点で
 * 決まるため。完成後に実体を宣言する形で書く) */
static int decl_check_complete(int strct, int plevel) {
    if (strct >= 0 && plevel == 0 &&
        stag_complete[strct] != 1) {
        errmsg = "未完成の構造体の変数は宣言できません (ポインタなら可)";
        return -1;
    }
    return 0;
}

/* コンマ区切りの宣言 (v75):
 *   型 名前 [= 式], *名前, 名前[大きさ], ... ;
 * 移植元のソース (OpenBSD wc など) が普通に書く形。
 * 各宣言子は自分の * と [ ] と初期化子を持てる。
 * 関数ポインタの宣言子と { } の初期化子は
 * コンマの並びでは扱わない (単独の宣言で書く) */
static int parse_decl_comma(void) {
    if (!parse_type()) {
        errmsg = "宣言は 型 名前 の形で書きます";
        return -1;
    }
    int bsize = parse_type_bsize;
    /* 型の後ろの * は1つ目の宣言子のもの。
     * 2つ目以降は自分の * だけを数える
     * (char *a, *b の b が char ** になっていた) */
    int base_plevel = parse_type_plevel - parse_type_decl_stars;
    int first_stars = parse_type_decl_stars;
    int etype = parse_type_etype;
    int strct = parse_type_struct;
    int fsig = parse_type_fsig;
    int rawq = parse_type_quals;
    int trailq = scan_trailing_quals();
    int head = -1;
    int tail = -1;
    for (;;) {
        skip_spaces();
        int stars = 0;
        while (*cur == '*') {
            stars++;
            cur++;
            skip_spaces();
        }
        int plevel = base_plevel + stars + first_stars;
        first_stars = 0;
        int quals = qual_resolve(rawq, trailq, plevel);
        int is_static_local = (quals & 1) && parse_cur_func >= 0;
        if (!parse_ident()) {
            errmsg = "宣言には名前が必要です";
            return -1;
        }
        char name_buf[32];
        int name_len = ident_len;
        for (int i = 0; i < name_len; i++)
            name_buf[i] = ident_buf[i];
        if (decl_check_complete(strct, plevel) < 0)
            return -1;
        skip_spaces();
        int nd;
        if (*cur == '[') {
            cur++;
            skip_spaces();
            int size = parse_const_value();
            if (size < 1 || size > 1048576) {
                errmsg = "配列の大きさは 1 から 1048576 までです";
                return -1;
            }
            if (!expect_char(']', "配列の大きさの後には ] が必要です"))
                return -1;
            int cols = 0;
            skip_spaces();
            if (*cur == '[') {
                cur++;
                skip_spaces();
                cols = parse_const_value();
                if (cols < 1 || cols > 1048576) {
                    errmsg = "配列の大きさは 1 から 1048576 までです";
                    return -1;
                }
                if (!expect_char(']', "配列の大きさの後には ] が必要です"))
                    return -1;
            }
            skip_spaces();
            if (*cur == '=') {
                errmsg = "コンマ区切りの宣言では配列の初期化子は扱えません";
                return -1;
            }
            if (is_static_local) {
                errmsg = "コンマ区切りの宣言では static な配列は扱えません";
                return -1;
            }
            int esize = plevel >= 1 ? 8 : bsize;
            int narr_before = narr;
            int a = define_array_s(name_buf, name_len, size,
                                   cols, esize, etype, strct,
                                   plevel);
            if (a < 0)
                return -1;
            arr_fsig[a] = (char)fsig;
            if (narr > narr_before)
                arr_qual[a] = (char)quals;
            nd = new_node(NODE_DECL, a, 0, 0);
        } else if (*cur == '=') {
            cur++;
            skip_spaces();
            if (*cur == '{') {
                errmsg = "コンマ区切りの宣言では { } の初期化子は扱えません";
                return -1;
            }
            int expr = parse_expr();
            if (expr < 0)
                return -1;
            int nslots = 1;
            if (strct >= 0 && plevel == 0)
                nslots = (stag_size[strct] + 7) / 8;
            int var = decl_define_var(name_buf, name_len, bsize,
                                      plevel, etype, strct,
                                      nslots, quals | 32);
            if (var < 0)
                return -1;
            var_fsig[var] = (char)fsig;
            if (parse_cur_func < 0 || is_static_local) {
                long v;
                int kind = eval_const(expr, &v);
                if (kind == 0) {
                    errmsg = "ファイル範囲の初期化子は定数 (数や文字列) だけです";
                    return -1;
                }
                if ((etype & 64) && plevel == 0) {
                    int is_f32 = (etype & 15) == 4;
                    if (kind == 4) {
                        if (is_f32)
                            v = fp_f32_bits_from_f64_bits(v);
                        kind = 1;
                    } else if (kind == 5) {
                        if (!is_f32)
                            v = fp_f64_bits_from_f32_bits(v);
                        kind = 1;
                    } else if (kind == 1) {
                        v = is_f32 ? fp_f32_bits_from_long(v)
                                   : fp_bits_from_long(v);
                    } else {
                        errmsg = "浮動小数点の初期化子は数だけです";
                        return -1;
                    }
                } else if (kind == 4 || kind == 5) {
                    errmsg = "浮動小数点の初期化子は float / double の変数だけです";
                    return -1;
                }
                if (var_init_kind[var] != 0) {
                    errmsg = "初期値は一つだけです";
                    return -1;
                }
                var_init_kind[var] = kind;
                var_init_val[var] = v;
                has_var_inits = 1;
                nd = new_node(NODE_VDECL, var, 0, 0);
            } else {
                nd = new_node(NODE_ASSIGN, var, expr, 0);
                if (nd >= 0)
                    decl_init_mark(nd);
            }
        } else {
            int nslots = 1;
            if (strct >= 0 && plevel == 0)
                nslots = (stag_size[strct] + 7) / 8;
            int var = decl_define_var(name_buf, name_len, bsize,
                                      plevel, etype, strct,
                                      nslots, quals);
            if (var < 0)
                return -1;
            var_fsig[var] = (char)fsig;
            nd = new_node(NODE_VDECL, var, 0, 0);
        }
        if (nd < 0)
            return -1;
        if (head < 0)
            head = nd;
        else
            node_next[tail] = nd;
        tail = nd;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            continue;
        }
        if (!expect_char(';', "宣言の終わりには ; が必要です"))
            return -1;
        return head;
    }
}

/* K&R 形式の定義の引数まわりを読む (-std 段1)。
 * カーソルは '(' の直後 (引数名の並びの頭)。
 * 名前の並びと、括弧の後ろの型宣言の並びを
 * 突き合わせて、プロトタイプ付き定義と同じ
 * 型情報に落とす。pnames は [8][32] を平らに
 * 見たもの、pinfo は引数ごとに7個
 * (名前の長さ・大きさ・型タグ・ポインタ段数・
 * 構造体番号・関数ポインタ署名・修飾子) を
 * 平らに並べたもの (引数9つは iwac 自身の
 * 上限に触れるため畳む)。
 * '{' の手前で止まる (本体は呼び側が読む)。
 * 成功したら 1、失敗したら 0 (errmsg)。
 * 02-parse.c でなくここに置くのは容量のため
 * (02-parse の断片 TU が frag 上限に触れた)。
 * 暗黙 int は受けない: 型宣言の無い引数は
 * エラーである */
int parse_kr_params(char *pnames, int *pinfo,
                    int *np_out) {
    int np = 0;
    int pdeclared[8];
    for (int i = 0; i < 8; i++)
        pdeclared[i] = 0;
    if (std_version >= STD_C23) {
        errmsg = "K&R形式の関数定義は C23 では使えません (-std=c17 等で受けます)";
        return 0;
    }
    /* 引数名の並び: 名前 (, 名前)* */
    for (;;) {
        if (np >= 8) {
            errmsg = "引数は8つまでです";
            return 0;
        }
        skip_spaces();
        if (!parse_ident()) {
            errmsg = "K&R形式の引数は名前の並びで書きます";
            return 0;
        }
        for (int i = 0; i < np; i++) {
            if (pinfo[i * 7 + 0] == ident_len) {
                int same = 1;
                for (int j = 0; j < ident_len; j++)
                    if (pnames[i * 32 + j] != ident_buf[j])
                        same = 0;
                if (same) {
                    errmsg = "K&R形式の引数の名前が重なっています";
                    return 0;
                }
            }
        }
        pinfo[np * 7 + 0] = ident_len;
        for (int i = 0; i < ident_len; i++)
            pnames[np * 32 + i] = ident_buf[i];
        np++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            continue;
        }
        break;
    }
    if (!expect_char(')', "引数の後には ) が必要です"))
        return 0;
    /* 引数の型宣言の並び: { の手前まで、
     * 型 宣言子 (, 宣言子)* ; を繰り返す。
     * 宣言子は *名前・名前・名前[大きさ]・
     * (*名前)(引数の型の並び) で、通常の
     * プロトタイプの引数と同じ型情報に落とす。
     * 型宣言の無い引数は暗黙 int になるため
     * 受けない (どのモードでもエラー) */
    for (;;) {
        skip_spaces();
        if (*cur == '{')
            break;
        if (*cur == ';' || *cur == '\0') {
            errmsg = "K&R形式の定義には引数の型宣言と { 本体 } が必要です";
            return 0;
        }
        if (!parse_type()) {
            errmsg = "K&R形式の引数の型宣言は 型 名前 ; の形で書きます (型の省略=暗黙intは受けません)";
            return 0;
        }
        int dbsize = parse_type_bsize;
        int detype = parse_type_etype;
        int dstrct = parse_type_struct;
        int dfsig = parse_type_fsig;
        int drawq = parse_type_quals;
        /* 型の後ろの * は1つ目の宣言子のもの
         * (コンマ宣言 parse_decl_comma と同じ) */
        int dbase_pl = parse_type_plevel -
                       parse_type_decl_stars;
        int dfirst_stars = parse_type_decl_stars;
        for (;;) {
            skip_spaces();
            int stars = 0;
            while (*cur == '*') {
                stars++;
                cur++;
                skip_spaces();
            }
            int dpl = dbase_pl + stars + dfirst_stars;
            dfirst_stars = 0;
            int dtrailq = scan_trailing_quals();
            char dname[32];
            int dlen = 0;
            int vbs = dbsize;
            int vet = detype;
            int vpl = dpl;
            int vst = dstrct;
            int vfs = dfsig;
            skip_spaces();
            if (*cur == '(') {
                /* 関数ポインタ引数: 型 (*名前) (型の並び) */
                int dsig;
                int darr;
                if (!parse_fptr_decl(detype, dpl, dstrct,
                                     dfsig, dname, &dlen,
                                     &darr, &dsig))
                    return 0;
                if (darr >= 0) {
                    errmsg = "関数ポインタの配列は引数にできません";
                    return 0;
                }
                vbs = 8;
                vet = 8;
                vpl = 0;
                vst = -1;
                vfs = dsig + 1;
            } else {
                if (!parse_ident()) {
                    errmsg = "K&R形式の引数の型宣言には名前が必要です";
                    return 0;
                }
                dlen = ident_len;
                for (int i = 0; i < dlen; i++)
                    dname[i] = ident_buf[i];
                skip_spaces();
                if (*cur == '[') {
                    /* 配列の形の引数: 先頭要素への
                     * ポインタに化ける (v76 と同じ) */
                    cur++;
                    skip_spaces();
                    if (*cur != ']') {
                        if (parse_const_value() < 0)
                            return 0;
                    }
                    if (!expect_char(']', "引数の [ の後には ] が必要です"))
                        return 0;
                    /* 要素の大きさは歩幅になるので
                     * 残す (通常の引数と同じ。LP64 化)。
                     * 要素自体がポインタのときだけ 8 */
                    if (vpl >= 1)
                        vbs = 8;
                    vpl++;
                }
            }
            /* 名前の並びと突き合わせる */
            int k = -1;
            for (int i = 0; i < np; i++) {
                if (pinfo[i * 7 + 0] == dlen) {
                    int same = 1;
                    for (int j = 0; j < dlen; j++)
                        if (pnames[i * 32 + j] != dname[j])
                            same = 0;
                    if (same)
                        k = i;
                }
            }
            if (k < 0) {
                errmsg = "K&R形式の型宣言が引数の名前と合いません";
                return 0;
            }
            if (pdeclared[k]) {
                errmsg = "K&R形式の引数の型宣言が重なっています";
                return 0;
            }
            pdeclared[k] = 1;
            pinfo[k * 7 + 1] = vbs;
            pinfo[k * 7 + 2] = vet;
            pinfo[k * 7 + 3] = vpl;
            pinfo[k * 7 + 4] = vst;
            pinfo[k * 7 + 5] = vfs;
            pinfo[k * 7 + 6] = qual_resolve(drawq, dtrailq, vpl);
            skip_spaces();
            if (*cur == ',') {
                cur++;
                continue;
            }
            if (!expect_char(';', "K&R形式の引数の型宣言の終わりには ; が必要です"))
                return 0;
            break;
        }
    }
    for (int i = 0; i < np; i++) {
        if (!pdeclared[i]) {
            errmsg = "K&R形式では全ての引数に型宣言が必要です (型の省略=暗黙intは受けません)";
            return 0;
        }
    }
    *np_out = np;
    return 1;
}

int parse_decl_stmt(void) {
    /* コンマ区切りの宣言 (v75) かどうかを先読みする:
     * ; より前に、かっこの外の , があればそちらへ。
     * { } の初期化子や関数定義の形は対象外 */
    {
        char *p = cur;
        int depth = 0;
        int has_comma = 0;
        while (*p != '\0') {
            if (*p == '"' || *p == '\'') {
                /* 文字列・文字リテラル中の , は
                 * 区切りではない (head の copyright
                 * 文字列で踏んだ) */
                char q = *p;
                p++;
                while (*p != '\0' && *p != q) {
                    if (*p == '\\' && p[1] != '\0')
                        p++;
                    p++;
                }
                if (*p == q)
                    p++;
                continue;
            }
            if (*p == '(' || *p == '[')
                depth++;
            else if (*p == ')' || *p == ']')
                depth--;
            else if (depth == 0 && *p == ',')
                has_comma = 1;
            else if (depth == 0 && (*p == ';' || *p == '{'))
                break;
            p++;
        }
        if (has_comma)
            return parse_decl_comma();
    }
    if (!parse_type()) {
        errmsg = "宣言は 型 名前 の形で書きます";
        return -1;
    }
    int bsize = parse_type_bsize;
    int plevel = parse_type_plevel;
    int etype = parse_type_etype;
    int strct = parse_type_struct;
    int fsig = parse_type_fsig;
    int rawq = parse_type_quals;
    int trailq = scan_trailing_quals();
    int quals = qual_resolve(rawq, trailq, plevel);
    int is_static_local = (quals & 1) && parse_cur_func >= 0;
    skip_spaces();
    if (*cur == '(') {
        /* 関数ポインタの宣言 (v44):
         *   型 (*名前) (引数) ;          変数
         *   型 (*名前) (引数) = 関数名 ;  初期化つき
         *   型 (*名前[N]) (引数) ;       配列 */
        char dname[32];
        int dlen;
        int darr;
        int dsig;
        if (!parse_fptr_decl(etype, plevel, strct, fsig,
                             dname, &dlen, &darr, &dsig))
            return -1;
        if (dlen == 0) {
            errmsg = "宣言には名前が必要です";
            return -1;
        }
        if ((qual_resolve(rawq, trailq, 0) & 1) &&
            parse_cur_func >= 0) {
            errmsg = "関数ポインタの static 局所変数はまだできません";
            return -1;
        }
        if (darr >= 0) {
            skip_spaces();
            if (*cur == '=') {
                cur++;
                if (parse_cur_func >= 0) {
                    errmsg = "関数の中の配列初期化はまだできません";
                    return -1;
                }
                int narr_before = narr;
                int nd = parse_funcptr_array_init(dname, dlen,
                                                  darr, 0, dsig);
                if (nd >= 0 && narr > narr_before)
                    arr_qual[node_val[nd]] =
                        (char)qual_resolve(rawq, trailq, 0);
                return nd;
            }
            if (!expect_char(';', "配列の宣言の終わりには ; が必要です"))
                return -1;
            int narr_before = narr;
            int a = define_array_s(dname, dlen, darr, 0,
                                   8, 8, -1, 0);
            if (a < 0)
                return -1;
            arr_fsig[a] = (char)(dsig + 1);
            if (narr > narr_before)
                arr_qual[a] = (char)qual_resolve(rawq, trailq, 0);
            return new_node(NODE_DECL, a, 0, 0);
        }
        skip_spaces();
        if (*cur == '=') {
            cur++;
            int expr = parse_expr();
            if (expr < 0)
                return -1;
            /* decl_define_var 経由にする (2026-12-26):
             * extern 宣言が先にある関数ポインタ変数は、
             * define_var_full 直呼びだと extern ビットが
             * 残って UND のまま出ていた (BDB hash_func.c の
             * __default_hash)。extern + 初期値のエラーも
             * 通常の変数と揃う */
            int var = decl_define_var(dname, dlen, 8, 0, 8, -1, 1,
                qual_resolve(rawq, trailq, 0) | 32);
            if (var < 0)
                return -1;
            var_fsig[var] = (char)(dsig + 1);
            if (!expect_char(';', "宣言の終わりには ; が必要です"))
                return -1;
            if (parse_cur_func < 0) {
                /* ファイル範囲: 定数の初期化だけ (下の
                 * 通常の形と同じ約束)。置けるのは
                 * 署名の合う関数名か 0 */
                long v;
                int kind = eval_const(expr, &v);
                if (var_init_kind[var] != 0) {
                    errmsg = "初期値は一つだけです";
                    return -1;
                }
                if (kind == 3) {
                    if (func_sig[v] != dsig) {
                        errmsg = "関数ポインタの型 (署名) が合いません";
                        return -1;
                    }
                    var_init_kind[var] = 3;
                    var_init_val[var] = v;
                } else if (kind == 1 && v == 0) {
                    var_init_kind[var] = 1;
                    var_init_val[var] = 0;
                } else {
                    errmsg = "関数ポインタの初期化子は関数名か 0 だけです";
                    return -1;
                }
                has_var_inits = 1;
                return new_node(NODE_VDECL, var, 0, 0);
            }
            {
                int nd = new_node(NODE_ASSIGN, var, expr, 0);
                if (nd >= 0)
                    decl_init_mark(nd);  /* 宣言の初期化 (v64) */
                return nd;
            }
        }
        if (*cur == ';') {
            cur++;
            int var = decl_define_var(dname, dlen, 8, 0, 8, -1, 1,
                qual_resolve(rawq, trailq, 0));
            if (var < 0)
                return -1;
            var_fsig[var] = (char)(dsig + 1);
            return new_node(NODE_VDECL, var, 0, 0);
        }
        errmsg = "宣言は 型 (*名前) (引数) ; の形です";
        return -1;
    }
    if (!parse_ident()) {
        errmsg = "宣言には名前が必要です";
        return -1;
    }
    char name_buf[32];
    int name_len = ident_len;
    for (int i = 0; i < name_len; i++)
        name_buf[i] = ident_buf[i];
    if (decl_check_complete(strct, plevel) < 0)
        return -1;
    skip_spaces();
    if (*cur == '[') {
        /* 配列の宣言: [ 大きさ ] または [ 行 ] [ 列 ] (v23)。
         * 大きさの省略は初期化子があるときだけ (v40) */
        cur++;
        skip_spaces();
        int size = -1;   /* -1 = 省略 (初期化子から決める) */
        if (*cur != ']') {
            size = parse_const_value();
            if (size < 0)
                return -1;
            if (size < 1 || size > 1048576) {
                errmsg = "配列の大きさは 1 から 1048576 までです";
                return -1;
            }
        }
        if (!expect_char(']', "配列の大きさの後には ] が必要です"))
            return -1;
        int cols = 0;
        skip_spaces();
        if (*cur == '[') {
            /* 2次元目: 列の数 */
            cur++;
            skip_spaces();
            cols = parse_const_value();
            if (cols < 0)
                return -1;
            if (cols < 1 || cols > 1048576) {
                errmsg = "配列の大きさは 1 から 1048576 までです";
                return -1;
            }
            if (!expect_char(']', "配列の大きさの後には ] が必要です"))
                return -1;
        }
        /* 要素の大きさ (v23): 型に * が付いていれば要素は
         * ポインタなので 8 バイト。そうでなければ型の
         * 基本の大きさ (char は 1、それ以外は 8)。
         * 型タグはポインタの配列でも基底の型を残す
         * (v49: 以前は 8 に畳んでおり、要素の指す先の
         * 型が宣言の時点で消えていた。要素の「値」の
         * 型タグは elem_etype が段数を見て 8 に直す) */
        int esize = plevel >= 1 ? 8 : bsize;
        int eet = etype;
        skip_spaces();
        if (*cur == '=') {
            /* 配列の初期化子 (v40、設計は doc/array-init.md)。
             * 値は実行コードではなくデータで運ぶので、
             * 置けるのはファイル範囲の、ポインタでも
             * 構造体でもない要素の配列だけ。関数内
             * static (v64) は実体がファイル範囲なので
             * 同じ経路で運べる */
            cur++;
            if (parse_cur_func >= 0 && !is_static_local) {
                /* ローカル配列の初期化 (v69): スカラー
                 * 要素だけ、テンプレート方式で受ける。
                 * それ以外の形は従来どおり止める */
                if (fsig > 0) {
                    errmsg = "関数の中の配列初期化はまだできません";
                    return -1;
                }
                if (plevel >= 1) {
                    errmsg = "ポインタの配列の初期化はまだできません";
                    return -1;
                }
                if (strct >= 0) {
                    errmsg = "構造体の配列の初期化はまだできません";
                    return -1;
                }
                int nd = decl_local_array_init(
                    name_buf, name_len, size, cols, esize, eet);
                if (nd >= 0)
                    arr_qual[node_val[nd]] = (char)quals;
                return nd;
            }
            if (fsig > 0) {
                /* 関数ポインタの配列の初期化子 (v44) */
                if (is_static_local) {
                    int nd = decl_static_fptr_array_init(
                        name_buf, name_len, size, cols, fsig);
                    if (nd >= 0)
                        arr_qual[node_val[nd]] = (char)quals;
                    return nd;
                }
                int narr_before = narr;
                int nd = parse_funcptr_array_init(name_buf, name_len,
                                                  size, cols,
                                                  fsig - 1);
                if (nd >= 0 && narr > narr_before)
                    arr_qual[node_val[nd]] = (char)quals;
                return nd;
            }
            if (plevel >= 1) {
                errmsg = "ポインタの配列の初期化はまだできません";
                return -1;
            }
            if (strct >= 0) {
                errmsg = "構造体の配列の初期化はまだできません";
                return -1;
            }
            if (is_static_local) {
                int nd = decl_static_array_init(
                    name_buf, name_len, size, cols, esize, eet,
                    strct, plevel);
                if (nd >= 0)
                    arr_qual[node_val[nd]] = (char)quals;
                return nd;
            }
            {
                int narr_before = narr;
                int nd = parse_array_init(name_buf, name_len, size,
                                          cols, esize, eet, strct,
                                          plevel);
                if (nd >= 0 && narr > narr_before)
                    arr_qual[node_val[nd]] = (char)quals;
                return nd;
            }
        }
        if (size < 0) {
            errmsg = "配列の大きさが必要です (省略できるのは初期化子があるときだけです)";
            return -1;
        }
        if (!expect_char(';', "配列の宣言の終わりには ; が必要です"))
            return -1;
        if (is_static_local) {
            int found = sl_lookup(parse_cur_func, name_buf,
                                  name_len, 1);
            if (found >= 0 &&
                sl_found_depth == parse_scope_depth)
                return new_node(NODE_DECL, found, 0, 0);
            char mname[32];
            int mlen = sl_mangle(mname, parse_cur_func, name_buf,
                                 name_len);
            int save_cf = parse_cur_func;
            parse_cur_func = -1;
            int a = define_array_s(mname, mlen, size, cols, esize,
                                   eet, strct, plevel);
            parse_cur_func = save_cf;
            if (a < 0)
                return -1;
            arr_fsig[a] = (char)fsig;
            arr_qual[a] = (char)quals;
            if (sl_register(save_cf, name_buf, name_len, a, 1) < 0)
                return -1;
            return new_node(NODE_DECL, a, 0, 0);
        }
        int narr_before = narr;
        int a = define_array_s(name_buf, name_len, size, cols,
                               esize, eet, strct, plevel);
        if (a < 0)
            return -1;
        arr_fsig[a] = (char)fsig;
        if (narr > narr_before)
            arr_qual[a] = (char)quals;  /* 最初の宣言が勝つ */
        return new_node(NODE_DECL, a, 0, 0);
    }
    if (*cur == '=') {
        cur++;
        skip_spaces();
        if (strct >= 0 && plevel == 0 && *cur == '{') {
            /* 構造体の初期化子 (v45): ローカルだけ。
             * メンバへの代入文の並びに展開する。変数を
             * 先に名簿に載せるのは、展開がその変数を
             * 基底として使うため (式の形の初期化と違い、
             * 初期化子の中で自分の名前が見える) */
            if (parse_cur_func < 0) {
                errmsg = "ファイル範囲の構造体の初期化はまだできません";
                return -1;
            }
            if (is_static_local) {
                errmsg = "static な構造体の初期化はまだできません";
                return -1;
            }
            int nslots = (stag_size[strct] + 7) / 8;
            int nvar_before = nvar;
            int var = define_var_full(name_buf, name_len, bsize,
                                      plevel, 1, etype, strct,
                                      nslots);
            if (var < 0)
                return -1;
            var_fsig[var] = (char)fsig;
            if (nvar > nvar_before)
                var_qual[var] = (char)quals;
            int head = new_node(NODE_VDECL, var, 0, 0);
            if (head < 0)
                return -1;
            int base = new_node(NODE_VAR, var, 0, 0);
            if (base < 0)
                return -1;
            if (parse_struct_init(base, strct, head) < 0)
                return -1;
            if (!expect_char(';', "宣言の終わりには ; が必要です"))
                return -1;
            return head;
        }
        if (strct >= 0 && plevel == 0 && parse_cur_func < 0) {
            /* ファイル範囲の構造体の初期化は、初期値を
             * リンクで運ぶ口が無いため見送り (v45) */
            errmsg = "ファイル範囲の構造体の初期化はまだできません";
            return -1;
        }
        /* 初期化つき宣言: 式を読んでから名簿に載せる
         * (代入文と同じ理由。初期化の式の中で自分は使えない) */
        int expr = parse_expr();
        if (expr < 0)
            return -1;
        /* 構造体の値は大きさの分のスロットを占める (v37) */
        int nslots = 1;
        if (strct >= 0 && plevel == 0)
            nslots = (stag_size[strct] + 7) / 8;
        int var = decl_define_var(name_buf, name_len, bsize, plevel,
                                  etype, strct, nslots, quals | 32);
        if (var < 0)
            return -1;
        var_fsig[var] = (char)fsig;
        if (!expect_char(';', "宣言の終わりには ; が必要です"))
            return -1;
        if (parse_cur_func < 0 || is_static_local) {
            /* ファイル範囲の初期化 (v24): 値は実行コード
             * ではなく、静的領域の初期イメージに埋める。
             * 埋められるのは定数だけ (C の作法と同じ)。
             * ノードは「何もしない」宣言として返す */
            long v;
            int kind = eval_const(expr, &v);
            if (kind == 0) {
                errmsg = "ファイル範囲の初期化子は定数 (数や文字列) だけです";
                return -1;
            }
            if (kind == 3) {
                /* 関数の住所 (v44): 置けるのは関数ポインタの
                 * 変数に、署名の合う関数だけ */
                if (fsig == 0 || func_sig[v] + 1 != fsig) {
                    errmsg = "関数ポインタの型 (署名) が合いません";
                    return -1;
                }
            } else if (fsig != 0 && !(kind == 1 && v == 0)) {
                errmsg = "関数ポインタの初期化子は関数名か 0 だけです";
                return -1;
            }
            if ((etype & 64) && plevel == 0) {
                /* float / double の初期化子: リテラル (4/5) は
                 * 型の幅に合わせて変換し、整数 (1) はビットへ変換 */
                int is_f32 = (etype & 15) == 4;
                if (kind == 4) {
                    if (is_f32)
                        v = fp_f32_bits_from_f64_bits(v);
                    kind = 1;
                } else if (kind == 5) {
                    if (!is_f32)
                        v = fp_f64_bits_from_f32_bits(v);
                    kind = 1;
                } else if (kind == 1) {
                    v = is_f32 ? fp_f32_bits_from_long(v)
                               : fp_bits_from_long(v);
                } else {
                    errmsg = "浮動小数点の初期化子は数だけです";
                    return -1;
                }
            } else if (kind == 4 || kind == 5) {
                errmsg = "浮動小数点の初期化子は float / double の変数だけです";
                return -1;
            }
            if (var_init_kind[var] != 0) {
                /* 仮定義の後に初期値が来るのはよいが、
                 * 初期値が二つは食い違い (v33) */
                errmsg = "初期値は一つだけです";
                return -1;
            }
            var_init_kind[var] = kind;
            var_init_val[var] = v;
            has_var_inits = 1;
            return new_node(NODE_VDECL, var, 0, 0);
        }
        {
            int nd = new_node(NODE_ASSIGN, var, expr, 0);
            if (nd >= 0)
                decl_init_mark(nd);  /* 宣言の初期化 (v64):
                                     * const の代入検査の
                                     * 対象外にする印 */
            return nd;
        }
    }
    if (*cur == ';') {
        cur++;
        /* 構造体の値は大きさの分のスロットを占める (v37) */
        int nslots = 1;
        if (strct >= 0 && plevel == 0)
            nslots = (stag_size[strct] + 7) / 8;
        int var = decl_define_var(name_buf, name_len, bsize, plevel,
                                  etype, strct, nslots, quals);
        if (var < 0)
            return -1;
        var_fsig[var] = (char)fsig;
        return new_node(NODE_VDECL, var, 0, 0);
    }
    errmsg = "宣言は 型 名前 ; か 型 名前 = 式 ; の形です";
    return -1;
}

/* sizeof(式) のための型の見積もり (v48、設計は
 * doc/dowhile-sizeof.md)。式の木を歩いて、型を
 * (型タグ, ポインタ段数, 構造体番号) の3つ組で
 * sot_* に返す。規則は生成の type_node に合わせる
 * (二項演算: double があれば double、幅つきが
 * あればその型 (両方なら左)、それ以外は 8)。
 * 分からない形は 0 を返す */
/* sot_* と size_type_of は v49 から生成 (03-gen.c) と
 * 共有する (ポインタ演算のスケールが同じ型の規則を
 * 使うため)。decls.c に宣言がある。
 * v66: 02-parse.c の TU が断片プロファイルのソース
 * 上限 (cap_src) を超えたため、size_type_of と
 * expr_size は 02b-decl.c へ引っ越した (v64 で
 * 修飾子ヘルパを移したのと同じ手当て) */
int sot_etype;
int sot_plevel;
int sot_struct;

/* 整数昇格 (C17 6.3.1.1、LP64 化 2026-12-26):
 * int より小さい整数型 (char / short と符号なし、
 * enum は既に int 幅) は int へ昇格する。型タグは
 * 大きさ + 符号なし16 + 幅確定32。印の無い 1 は
 * 旧来の「1バイト (符号なし)」の見積もりで、同じく
 * int へ。印の無い 8 はポインタ・構造体・void の
 * 見積もりなのでそのまま返す */
int promote_etype(int et) {
    if (et & 64)
        return et;
    if ((et & 15) < 4)
        return 4 + 32;
    return et;
}

/* 通常の算術変換 (C17 6.3.1.8) の共通型。両辺を
 * 昇格させてから、LP64 の順位で寄せる:
 * unsigned long > long > unsigned int > int。
 * long は unsigned int の全値を表せるので、
 * long と unsigned int では long が勝つ。
 * 印の無い 8 (ポインタ等の見積もり) が混ざれば
 * 8 のまま (ポインタ演算は生成側で別扱い) */
int common_etype(int l, int r) {
    if ((l & 64) || (r & 64)) {
        if (((l & 64) && (l & 15) == 8) ||
            ((r & 64) && (r & 15) == 8))
            return 8 + 64;
        return 4 + 64;
    }
    l = promote_etype(l);
    r = promote_etype(r);
    if (!(l & 32) || !(r & 32))
        return 8;
    if ((l & 15) == 8 || (r & 15) == 8) {
        if (((l & 15) == 8 && (l & 16)) ||
            ((r & 15) == 8 && (r & 16)))
            return 8 + 16 + 32;
        return 8 + 32;
    }
    if ((l & 16) || (r & 16))
        return 4 + 16 + 32;
    return 4 + 32;
}

/* 定数値を型タグの正規形へ切り詰める。生成側の
 * emit_canon と同じ意味で、eval_const が使う */
long canon_const(long v, int et) {
    int bs = et & 15;
    if (!(et & 32) || bs >= 8)
        return v;
    int sh = 64 - bs * 8;
    v = v << sh;
    if (et & 16)
        return (long)((unsigned long)v >> sh);
    return v >> sh;
}

int size_type_of(int node) {
    int k = node_kind[node];
    if (k == NODE_NUM) {
        /* リテラルの型タグ (LP64 化)。無いものは int */
        sot_etype = node_etype[node] ?
            node_etype[node] : 4 + 32;
        sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_SYSCALL3) {
        sot_etype = 8 + 32; sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_NUMFP) {
        sot_etype = node_etype[node] ? node_etype[node] : 8 + 64;
        sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_STR) {
        /* 文字列は char へのポインタとして扱う
         * (大きさそのものは expr_size の特別扱い) */
        sot_etype = 1 + 16 + 32; sot_plevel = 1; sot_struct = -1;
        return 1;
    }
    if (k == NODE_VAR) {
        int v = node_val[node];
        sot_etype = var_etype[v];
        sot_plevel = var_plevel[v];
        sot_struct = var_struct[v] - 1;
        return 1;
    }
    if (k == NODE_ARRAY || k == NODE_ROWADDR) {
        /* 配列名 (と2次元の行) は先頭要素への
         * ポインタ (parse_postfix_expr と同じ) */
        int a = node_val[node];
        sot_etype = arr_etype[a];
        sot_plevel = arr_plevel[a] + 1;
        sot_struct = arr_struct[a] - 1;
        return 1;
    }
    if (k == NODE_INDEX || k == NODE_INDEX2) {
        int a = node_val[node];
        sot_etype = arr_etype[a];
        sot_plevel = arr_plevel[a];
        sot_struct = arr_struct[a] - 1;
        return 1;
    }
    if (k == NODE_PINDEX) {
        int v = node_val[node];
        sot_etype = var_etype[v];
        sot_plevel = var_plevel[v] - 1;
        sot_struct = var_struct[v] - 1;
        return 1;
    }
    if (k == NODE_MEMBER || k == NODE_MELEM) {
        int mi = node_val[node];
        sot_etype = smem_etype[mi];
        sot_plevel = smem_plevel[mi];
        /* 配列メンバそのもの (NODE_MEMBER) は先頭要素への
         * ポインタに化ける (decay)。大域配列の NODE_ARRAY と
         * 同じ扱いにする。これが無いと q->a + i + 1 の
         * 2回目の + で歩幅が1バイトになる (2026-12-26、
         * BDB btree の h->linp + index + 1 で発覚)。
         * 要素そのものの NODE_MELEM は対象外。
         * sizeof(配列メンバ) は expr_size が特別扱いする */
        if (k == NODE_MEMBER && smem_count[mi] > 0)
            sot_plevel++;
        sot_struct = smem_struct[mi] - 1;
        return 1;
    }
    if (k == NODE_CALL) {
        int s = func_sig[node_val[node]];
        sot_etype = sig_ret_etype[s];
        sot_plevel = sig_ret_plevel[s];
        sot_struct = sig_ret_struct[s] - 1;
        return 1;
    }
    if (k == NODE_ICALL) {
        int s = node_val[node];
        sot_etype = sig_ret_etype[s];
        sot_plevel = sig_ret_plevel[s];
        sot_struct = sig_ret_struct[s] - 1;
        return 1;
    }
    if (k == NODE_FADDR) {
        sot_etype = 8; sot_plevel = 1; sot_struct = -1;
        return 1;
    }
    if (k == NODE_VA_ARG) {
        /* va_arg (v66): 読む型そのもの (node_lhs に
         * 型タグ、node_rhs に段数が入っている) */
        sot_etype = node_lhs[node];
        sot_plevel = node_rhs[node];
        sot_struct = -1;
        return 1;
    }
    if (k == NODE_VA_START || k == NODE_VA_END) {
        sot_etype = 8; sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_DEREF) {
        int o = node_lhs[node];
        if (node_kind[o] == NODE_NUM) {
            /* 絶対アドレス読みは1バイト
             * (生成の deref_etype の約束) */
            sot_etype = 1 + 16 + 32; sot_plevel = 0; sot_struct = -1;
            return 1;
        }
        if (!size_type_of(o))
            return 0;
        if (sot_plevel < 1)
            return 0;
        sot_plevel--;
        return 1;
    }
    if (k == NODE_ADDR) {
        if (!size_type_of(node_lhs[node]))
            return 0;
        sot_plevel++;
        return 1;
    }
    if (k == NODE_ADD || k == NODE_SUB) {
        int let; int lpl; int lst;
        int ret; int rpl; int rst;
        if (!size_type_of(node_lhs[node]))
            return 0;
        let = sot_etype; lpl = sot_plevel; lst = sot_struct;
        if (!size_type_of(node_rhs[node]))
            return 0;
        ret = sot_etype; rpl = sot_plevel; rst = sot_struct;
        if (lpl > 0 && rpl > 0) {
            /* ポインタ同士の差は ptrdiff_t (long) */
            sot_etype = 8 + 32; sot_plevel = 0; sot_struct = -1;
        } else if (lpl > 0) {
            sot_etype = let; sot_plevel = lpl; sot_struct = lst;
        } else if (rpl > 0) {
            sot_etype = ret; sot_plevel = rpl; sot_struct = rst;
        } else {
            sot_etype = common_etype(let, ret);
            sot_plevel = 0; sot_struct = -1;
        }
        return 1;
    }
    if (k == NODE_MUL || k == NODE_DIV || k == NODE_MOD ||
        k == NODE_AND || k == NODE_OR || k == NODE_XOR) {
        int let; int ret;
        if (!size_type_of(node_lhs[node]))
            return 0;
        let = sot_etype;
        if (!size_type_of(node_rhs[node]))
            return 0;
        ret = sot_etype;
        sot_etype = common_etype(let, ret);
        sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_SHL || k == NODE_SHR) {
        if (!size_type_of(node_lhs[node]))
            return 0;
        if (!(sot_etype & 64))
            sot_etype = promote_etype(sot_etype);
        sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_EQ || k == NODE_NE || k == NODE_LT ||
        k == NODE_GT || k == NODE_LE || k == NODE_GE ||
        k == NODE_LAND || k == NODE_LOR || k == NODE_NOT) {
        sot_etype = 4 + 32; sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_NEG || k == NODE_BITNOT) {
        if (!size_type_of(node_lhs[node]))
            return 0;
        if (!(sot_etype & 64))
            sot_etype = promote_etype(sot_etype);
        sot_plevel = 0; sot_struct = -1;
        return 1;
    }
    if (k == NODE_CAST) {
        /* 変換先の型そのもの (v74)。node_rhs に
         * 段数と構造体番号が詰めてある。関数
         * ポインタへのキャスト (node_val < 0) は
         * 住所として扱う */
        sot_etype = node_val[node] < 0 ? 8 : node_val[node];
        sot_plevel = node_rhs[node] & 15;
        sot_struct = node_rhs[node] / 16 - 1;
        return 1;
    }
    if (k == NODE_ASSIGN || k == NODE_PREINC ||
        k == NODE_PREDEC || k == NODE_POSTINC ||
        k == NODE_POSTDEC) {
        int v = node_val[node];
        sot_etype = var_etype[v];
        sot_plevel = var_plevel[v];
        sot_struct = var_struct[v] - 1;
        return 1;
    }
    if (k == NODE_EPRE || k == NODE_EPOST)
        return size_type_of(node_lhs[node]);
    if (k == NODE_COMMA)
        return size_type_of(node_rhs[node]);
    if (k == NODE_COND) {
        int tet; int tpl; int tst;
        int eet; int epl; int est;
        if (!size_type_of(node_val[node]))
            return 0;
        tet = sot_etype; tpl = sot_plevel; tst = sot_struct;
        if (!size_type_of(node_rhs[node]))
            return 0;
        eet = sot_etype; epl = sot_plevel; est = sot_struct;
        sot_etype = common_etype(tet, eet);
        if (tpl == epl) {
            sot_plevel = tpl;
            sot_struct = (tst == est) ? tst : -1;
        } else {
            sot_plevel = 0; sot_struct = -1;
        }
        return 1;
    }
    return 0;
}

/* 式の値の大きさ (バイト数)。分からなければ -1。
 * 配列名・2次元の行・文字列・配列メンバは「値の
 * 型」ではなく対象そのものの大きさが要るので、
 * ここで特別扱いする (C の sizeof と同じ) */
int expr_size(int node) {
    int k = node_kind[node];
    if (k == NODE_ARRAY) {
        int a = node_val[node];
        int n = arr_size[a];
        if (arr_cols[a] > 0)
            n = n * arr_cols[a];
        return arr_esize[a] * n;
    }
    if (k == NODE_ROWADDR) {
        int a = node_val[node];
        return arr_esize[a] * arr_cols[a];
    }
    if (k == NODE_STR)
        return str_len[node_val[node]] + 1;
    if (k == NODE_MEMBER && smem_count[node_val[node]] > 0) {
        /* 配列メンバそのもの: 要素の大きさ × 個数 */
        int mi = node_val[node];
        int es;
        if (smem_plevel[mi] > 0)
            es = 8;
        else if (smem_struct[mi] > 0)
            es = stag_size[smem_struct[mi] - 1];
        else
            es = smem_etype[mi] & 15;
        return es * smem_count[mi];
    }
    if (!size_type_of(node))
        return -1;
    if (sot_plevel > 0)
        return 8;
    if (sot_struct >= 0)
        return stag_size[sot_struct];
    return sot_etype & 15;
}
