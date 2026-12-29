#include "iwac.h"

/* レジスタ割り付けとループ最適化の計画
 * (v56/v57/v59/v62、設計は doc/regalloc.md・
 * doc/loop-opt.md・doc/reg-pressure.md)。
 *
 * v67 で 03-gen.c から切り出した。03-gen.c の
 * 生成命令数が断片プロファイルの上限 (cap_insts
 * 22,528) を超えたため (23,178)。共有の表
 * (var_reg・xform_*・reg_plan_done) の定義は
 * 03-gen.c に残し、decls.c の宣言でこの断片
 * から使う。 */

/* ================================================================
 * レジスタ割り付け (v56、設計は doc/regalloc.md)
 *
 * 参照の多いスカラのローカル変数と引数を、callee-saved の
 * s レジスタに割り付ける。割り付けた変数はフレームでなく
 * レジスタが住み家になり、gen_load_var / gen_store_var が
 * ld / sd の代わりに move を出す。フレームの枠は従来どおり
 * 確保したままにする (住所を取る変数は割り付けないので、
 * 枠が表に出ることはない)。
 *
 * 対象外 (安全側の割り切り):
 *   住所を取られる変数 (&var が関数内にあれば丸ごと外す。
 *   ポインタ越しの読み書きと競合させないため)
 *   構造体の値そのものの変数、double の変数
 *   参照が 4 回に満たない変数 (退避・復帰と相殺される)
 * 選び方は参照回数の多い順、同数なら変数番号の小さい順で
 * 最大11個。割り付けは AST の純粋関数なので、生成の
 * 2パスと relax の再生成で結果がブレない。
 * フレームは退避する s レジスタの分だけ広がり、退避場所は
 * fp-24 から下向き (ra と fp の退避場所の下)。
 * ================================================================ */

/* 参照回数を1つ増やす (127 で飽和。var_refcount が
 * char のため)。FP 変数のみループ内重み付け (自前判断:
 * 整数変数の数え方を不変に保ちつつ、ループ内の累算
 * 変数が優先して fs0..fs7 を取れるようにする) */
static int reg_walk_loop;

static void reg_count_up(int v) {
    int add = 1;
    if (reg_walk_loop > 0 && (var_value_etype(v) & 64))
        add = 8;
    int nv = (int)var_refcount[v] + add;
    if (nv > 127)
        nv = 127;
    var_refcount[v] = (char)nv;
}

/* 本体の AST を歩き、変数の参照回数と「住所を取られた」
 * 印を集める。辿る欄は種類ごとに決める (使わない欄には
 * 0 が入っていて、辿ると実在の葉であるノード0 に
 * 吸い寄せられ、数えすぎる)。文と引数の並びは
 * node_next で繋がっているので、最後に必ず辿る */
/* 葉関数の判定 (最適化ステップ3): 本体に呼び出し・
 * putc・syscall3 が無ければ、a2〜a7 も席にできる。
 * reg_walk の途中で印を落とす */
static int plan_leaf;

static void reg_walk(int node) {
    if (node < 0)
        return;
    int k = node_kind[node];
    if (k == NODE_CALL || k == NODE_ICALL ||
        k == NODE_PUTC || k == NODE_SYSCALL3)
        plan_leaf = 0;
    if (k == NODE_VAR || k == NODE_PINDEX)
        /* PINDEX はポインタ変数が val に入る形で、
         * その読みも参照として数える */
        reg_count_up(node_val[node]);
    if (k == NODE_ASSIGN || k == NODE_PREINC ||
        k == NODE_POSTINC || k == NODE_PREDEC ||
        k == NODE_POSTDEC)
        /* 代入先と ++ / -- の相手はノードの val に
         * 変数が入る形で、NODE_VAR の子にはならない。
         * 書き込みも参照として数える */
        reg_count_up(node_val[node]);
    if (k == NODE_ADDR) {
        int operand = node_lhs[node];
        if (operand >= 0 && node_kind[operand] == NODE_VAR)
            var_addrtaken[node_val[operand]] = 1;
    }
    if (k == NODE_NUM || k == NODE_VAR || k == NODE_STR ||
        k == NODE_ARRAY || k == NODE_FADDR ||
        k == NODE_NUMFP || k == NODE_BREAK ||
        k == NODE_CONTINUE || k == NODE_DECL ||
        k == NODE_VDECL || k == NODE_PREINC ||
        k == NODE_POSTINC || k == NODE_PREDEC ||
        k == NODE_POSTDEC || k == NODE_VA_START ||
        k == NODE_VA_ARG || k == NODE_VA_END ||
        k == NODE_GOTO || k == NODE_LABEL ||
        k == NODE_ARR_INIT) {
        /* 葉と宣言: 子の欄は使われていない
         * (goto / ラベルは val がラベル番号、v68。
         * 配列初期化は val / lhs が配列番号、v69) */
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT || k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        reg_walk(node_lhs[node]);
    } else if (k == NODE_INDEX || k == NODE_ROWADDR ||
               k == NODE_PINDEX) {
        reg_walk(node_rhs[node]);
    } else if (k == NODE_FORSTEP) {
        reg_walk(node_val[node]);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        /* val も子のリンク (else / 初期化 / 三項の枝) */
        if (k == NODE_FOR) {
            reg_walk(node_val[node]);
            reg_walk_loop++;
            reg_walk(node_lhs[node]);
            reg_walk(node_rhs[node]);
            reg_walk_loop--;
        } else {
            reg_walk(node_lhs[node]);
            reg_walk(node_rhs[node]);
            reg_walk(node_val[node]);
        }
    } else if (k == NODE_WHILE || k == NODE_DOWHILE) {
        reg_walk_loop++;
        reg_walk(node_lhs[node]);
        reg_walk(node_rhs[node]);
        reg_walk_loop--;
    } else {
        /* 二項演算・メモリ書き込み・
         * 要素の読み書き・switch・間接呼び出し:
         * lhs と rhs が子 */
        reg_walk(node_lhs[node]);
        reg_walk(node_rhs[node]);
    }
    reg_walk(node_next[node]);
}

/* 変数 v が関数 f の割り付け候補かどうか */
static int reg_eligible(int v, int f) {
    if (var_owner[v] != f)
        return 0;
    if (var_qual[v] & 4)
        return 0;  /* volatile な変数はレジスタに保持
                    * しない (v64、doc/qualifiers.md)。
                    * 読み書きは毎回メモリへ行く */
    if (var_refcount[v] < 4)
        return 0;
    if (var_addrtaken[v])
        return 0;
    if (var_struct[v] > 0 && var_plevel[v] == 0)
        return 0;  /* 構造体の値そのもの */
    if (var_value_etype(v) & 64)
        return 0;  /* double / float は下の freg_eligible で別枠割り付け */
    return 1;
}

/* スカラー float / double 変数の callee-saved FP レジスタ割り付け候補
 * (段2、自前判断: 参照 2 回以上から対象。退避/復帰 2 命令に対し、
 * メモリ読み書き 2 回以上で元が取れ、ループ内累算 acc も必ず拾える) */
static int freg_eligible(int v, int f) {
    if (var_owner[v] != f)
        return 0;
    if (var_qual[v] & 4)
        return 0;
    if (var_refcount[v] < 2)
        return 0;
    if (var_addrtaken[v])
        return 0;
    if (var_plevel[v] > 0)
        return 0;
    if (var_struct[v] > 0)
        return 0;
    if (!(var_value_etype(v) & 64))
        return 0;
    return 1;
}

/* ================================================================
 * ループ最適化の計画 (v57、設計は doc/loop-opt.md)
 *
 * ループの中で、帰納変数 (定数歩幅でだけ変わる
 * スカラ変数) を添字にするアクセス a[i] / p[i] を
 * 見つけ、ループ入口で「歩くポインタ」を作る計画を
 * 立てる。ポインタは帰納変数の変更箇所で歩幅ぶん
 * 進めるので、本体のアクセスはポインタ + 定数
 * オフセットで済み、添字の拡大 (slli) と基底との
 * 加算が消える。
 *
 * 計画は AST の純粋関数で、割り付け計画 (v56) の
 * 末尾で作る。ポインタの置き場は s レジスタで、
 * 割り付けが使わなかった分を、ループの入れ子の
 * 深さに合わせて使う。退避本数は func_saved_regs へ
 * 合算される (割り付け分より増えることがある)。
 * 割り付けが使い切っているときは、本体で使われて
 * いない変数を退避して席を貸す (v62、設計は
 * doc/reg-pressure.md)。
 *
 * 安全の要: 帰納変数の変更は、ループの部分木の中の
 * 全部の箇所が「定数歩幅の代入と ++ / --」の形で
 * あるときだけ計画する。1つでも違う形があれば、
 * その変数は帰納変数にしない。変更箇所は
 * (ノード・変数・変化量) の事実として記録し、
 * 生成側は変更の生成直後にポインタを進める。
 * 記録はループが無効になっても残す (事実としては
 * 正しく、ポインタが無い変数では使われない)。
 * ================================================================ */

/* 調べ置き場 (候補ごとに使い回す) */
static int plan_f;
static int scan_var;              /* 対象の帰納変数。
                                   * -1 は候補集め */
static int scan_bad;              /* 候補を落とす印 */
static int scan_nmod;
static int scan_mnode[128];
static int scan_mdelta[128];
static int scan_nbase;
static char scan_bkind[16];
static int scan_bid[16];
static char scan_besz[16];
static char scan_bcoef[16];
static char scan_bmode[16];
static int scan_brem[16];
static int scan_bmem[16];
/* ループの中で変更される変数の控え (残りの
 * 不変判定用。loop_plan_one の候補集めで作る) */
static int plan_modvars[24];
static int plan_nmodvars;
static int scan_cand[24];
static int scan_ncand;
/* LICM (最適化ステップ1、設計は doc/licm.md):
 * 基底アドレスの巻き上げ候補。scan_collect_base が
 * 立っている間の loop_scan が集める。kind 2 は
 * グローバル配列 (id = 配列番号)、kind 3 は
 * メンバ配列 (id = ポインタ変数、ind = メンバ番号)。
 * 変更される変数は scan_cand に集まり、kind 3 の
 * 材料が変更される候補は落とす */
static int scan_collect_base;
static int scan_nb;
static char scan_bbkind[12];
static int scan_bbid[12];
static int scan_bbind[12];
static int scan_bbcount[12];

static void scan_add_bbase(int kind, int id, int ind) {
    for (int i = 0; i < scan_nb; i++) {
        if (scan_bbkind[i] == kind &&
            scan_bbid[i] == id && scan_bbind[i] == ind) {
            scan_bbcount[i] = scan_bbcount[i] + 1;
            return;
        }
    }
    if (scan_nb >= 12)
        return;
    scan_bbkind[scan_nb] = kind;
    scan_bbid[scan_nb] = id;
    scan_bbind[scan_nb] = ind;
    scan_bbcount[scan_nb] = 1;
    scan_nb = scan_nb + 1;
}

/* トレードオフの見回り用: ループの中で参照される
 * 変数の印 (ビット集合。変数表 1280 件分でも
 * 160 バイトで収まる)。scan_mark_hot が立って
 * いる間の loop_scan が立てる */
static char evict_hot_bits[160];
static int scan_mark_hot;
/* v62 の被害変数の見回りだけ、PINDEX (ポインタ変数
 * の読み) も熱いものとして数える印。v59 の外し
 * 判定の挙動は変えないよう、見回り側で立てる */
static int scan_mark_pindex;

static int evict_is_hot(int v) {
    /* 1280 は evict_hot_bits (160 バイト = 1280 ビット)
     * の大きさであって、cap_vars ではない。変数番号が
     * これ以上なら「熱くない」として安全側に倒す */
    if (v < 0 || v >= 1280)
        return 0;
    return (evict_hot_bits[v >> 3] >> (v & 7)) & 1;
}

/* 変更される変数を候補として控える (取りこぼしは
 * 安全側: 最適化を諦めるだけ) */
static void scan_add_cand(int v) {
    for (int i = 0; i < scan_ncand; i++) {
        if (scan_cand[i] == v)
            return;
    }
    if (scan_ncand >= 24)
        return;
    scan_cand[scan_ncand] = v;
    scan_ncand = scan_ncand + 1;
}

/* 変更箇所をステージする。変化量が大きすぎる、
 * または箇所が多すぎる候補は落とす */
static void scan_add_mod(int node, int delta) {
    if (delta > 268435456 || delta < -268435456) {
        scan_bad = 1;
        return;
    }
    if (scan_nmod >= 128) {
        scan_bad = 1;
        return;
    }
    scan_mnode[scan_nmod] = node;
    scan_mdelta[scan_nmod] = delta;
    scan_nmod = scan_nmod + 1;
}

/* 基底をステージする (重複は寄せない) */
static void scan_add_base2(int kind, int id, int esz,
                           int coef, int mode, int rem,
                           int mem) {
    for (int i = 0; i < scan_nbase; i++) {
        if (scan_bkind[i] == kind && scan_bid[i] == id &&
            scan_bcoef[i] == coef &&
            scan_bmode[i] == mode &&
            scan_bmem[i] == mem &&
            node_equal(scan_brem[i], rem))
            return;
    }
    if (scan_nbase >= 16) {
        scan_bad = 1;
        return;
    }
    scan_bkind[scan_nbase] = kind;
    scan_bid[scan_nbase] = id;
    scan_besz[scan_nbase] = esz;
    scan_bcoef[scan_nbase] = coef;
    scan_bmode[scan_nbase] = mode;
    scan_brem[scan_nbase] = rem;
    scan_bmem[scan_nbase] = mem;
    scan_nbase = scan_nbase + 1;
}

static void scan_add_base(int kind, int id, int esz) {
    scan_add_base2(kind, id, esz, 1, 0, -1, -1);
}

/* 残りがループ不変か: 材料は変更されない
 * ローカル変数と定数とその演算だけ。
 * 読み出し (要素・メンバ) は不変にしない */
static int rem_invariant(int node) {
    if (node < 0)
        return 1;
    int k = node_kind[node];
    if (k == NODE_NUM)
        return 1;
    if (k == NODE_VAR) {
        int v = node_val[node];
        if (v == scan_var || var_owner[v] != plan_f ||
            var_addrtaken[v])
            return 0;
        for (int i = 0; i < plan_nmodvars; i++) {
            if (plan_modvars[i] == v)
                return 0;
        }
        return 1;
    }
    if (k == NODE_NEG || k == NODE_NOT ||
        k == NODE_BITNOT || k == NODE_CAST)
        return rem_invariant(node_lhs[node]);
    if (k == NODE_ADD || k == NODE_SUB ||
        k == NODE_MUL || k == NODE_DIV ||
        k == NODE_MOD || k == NODE_SHL ||
        k == NODE_SHR || k == NODE_AND ||
        k == NODE_OR || k == NODE_XOR)
        return rem_invariant(node_lhs[node]) &&
               rem_invariant(node_rhs[node]);
    return 0;
}

/* 残りを毎回計算してよいか: 副作用が無く、
 * 帰納変数そのものを含まないこと */
static int rem_partial_ok(int node) {
    if (node < 0)
        return 1;
    int k = node_kind[node];
    if (k == NODE_CALL || k == NODE_ICALL ||
        k == NODE_ASSIGN || k == NODE_PREINC ||
        k == NODE_POSTINC || k == NODE_PREDEC ||
        k == NODE_POSTDEC || k == NODE_PUTC ||
        k == NODE_SYSCALL3)
        return 0;
    if (k == NODE_VAR && node_val[node] == scan_var)
        return 0;
    if (k == NODE_NUM || k == NODE_VAR ||
        k == NODE_STR || k == NODE_ARRAY ||
        k == NODE_FADDR || k == NODE_NUMFP)
        return 1;
    if (k == NODE_INDEX || k == NODE_PINDEX ||
        k == NODE_ROWADDR)
        return rem_partial_ok(node_rhs[node]);
    if (!rem_partial_ok(node_lhs[node]))
        return 0;
    if (k == NODE_DEREF || k == NODE_NEG ||
        k == NODE_NOT || k == NODE_BITNOT ||
        k == NODE_CAST || k == NODE_MEMBER)
        return 1;
    return rem_partial_ok(node_rhs[node]);
}

/* アフィン形のアクセスをステージする
 * (従来形は scan_add_base が拾うのでここでは
 * 扱わない) */
static void scan_affine(int kind, int id, int esz,
                        int idx, int mem) {
    int coef = 0;
    int rem = -1;
    if (!affine_decomp(idx, scan_var, &coef, &rem))
        return;
    if (coef == 1 && (rem < 0 ||
                      node_kind[rem] == NODE_NUM) &&
        kind != 4)
        return;  /* 従来形 */
    if (coef > 64 || coef < -64 || coef == 0)
        return;
    if (rem < 0 || rem_invariant(rem))
        scan_add_base2(kind, id, esz, coef, 1, idx, mem);
    else if (rem_partial_ok(rem))
        scan_add_base2(kind, id, esz, coef, 2, rem, mem);
}


/* アフィン形の分解 (最適化ステップ2、設計は
 * doc/strength.md): 添字 = A × 帰納変数 + 残り。
 * 合えば 1 を返し、A を *coef、残りのノードを
 * *rem (残りが 0 なら -1) に入れる */
static int affine_term(int node, int ind, int *coef) {
    if (node_kind[node] == NODE_VAR &&
        node_val[node] == ind) {
        *coef = 1;
        return 1;
    }
    if (node_kind[node] == NODE_NEG &&
        node_kind[node_lhs[node]] == NODE_VAR &&
        node_val[node_lhs[node]] == ind) {
        *coef = -1;
        return 1;
    }
    if (node_kind[node] == NODE_MUL) {
        int l = node_lhs[node];
        int r = node_rhs[node];
        if (node_kind[l] == NODE_NUM &&
            node_kind[r] == NODE_VAR &&
            node_val[r] == ind) {
            *coef = node_val[l];
            return 1;
        }
        if (node_kind[r] == NODE_NUM &&
            node_kind[l] == NODE_VAR &&
            node_val[l] == ind) {
            *coef = node_val[r];
            return 1;
        }
    }
    return 0;
}

int affine_decomp(int idx, int ind, int *coef, int *rem) {
    if (affine_term(idx, ind, coef)) {
        *rem = -1;
        return 1;
    }
    if (node_kind[idx] == NODE_ADD) {
        int l = node_lhs[idx];
        int r = node_rhs[idx];
        if (affine_term(l, ind, coef)) {
            *rem = r;
            return 1;
        }
        if (affine_term(r, ind, coef)) {
            *rem = l;
            return 1;
        }
    }
    if (node_kind[idx] == NODE_SUB) {
        int l = node_lhs[idx];
        int r = node_rhs[idx];
        if (affine_term(r, ind, coef)) {
            *coef = -*coef;
            *rem = l;
            return 1;
        }
    }
    return 0;
}

/* ノードの木が構造的に同じか (残りの照合用)。
 * 辿る欄は種類ごとに決める (使わない欄には 0 が
 * 入っていて、辿るとノード0 に吸い寄せられる) */
int node_equal(int a, int b) {
    if (a < 0 || b < 0)
        return a == b;
    if (node_kind[a] != node_kind[b] ||
        node_val[a] != node_val[b])
        return 0;
    int k = node_kind[a];
    if (k == NODE_NUM || k == NODE_VAR || k == NODE_STR ||
        k == NODE_ARRAY || k == NODE_FADDR ||
        k == NODE_NUMFP)
        return 1;
    if (k == NODE_INDEX || k == NODE_PINDEX ||
        k == NODE_ROWADDR)
        return node_equal(node_rhs[a], node_rhs[b]);
    if (!node_equal(node_lhs[a], node_lhs[b]))
        return 0;
    if (k == NODE_DEREF || k == NODE_NEG ||
        k == NODE_NOT || k == NODE_BITNOT ||
        k == NODE_CAST || k == NODE_MEMBER ||
        k == NODE_ADDR || k == NODE_RETURN)
        return 1;
    return node_equal(node_rhs[a], node_rhs[b]);
}

/* 添字の形が「帰納変数」「帰納変数 + 定数」
 * 「帰納変数 - 定数」なら 1 を返し、定数の分を
 * *off に入れる */
static int scan_index_form(int idx, int *off) {
    if (node_kind[idx] == NODE_VAR &&
        node_val[idx] == scan_var) {
        *off = 0;
        return 1;
    }
    if (node_kind[idx] == NODE_ADD) {
        int l = node_lhs[idx];
        int r = node_rhs[idx];
        if (node_kind[l] == NODE_VAR &&
            node_val[l] == scan_var &&
            node_kind[r] == NODE_NUM) {
            *off = node_val[r];
            return 1;
        }
        if (node_kind[r] == NODE_VAR &&
            node_val[r] == scan_var &&
            node_kind[l] == NODE_NUM) {
            *off = node_val[l];
            return 1;
        }
    }
    if (node_kind[idx] == NODE_SUB) {
        int l = node_lhs[idx];
        if (node_kind[l] == NODE_VAR &&
            node_val[l] == scan_var &&
            node_kind[node_rhs[idx]] == NODE_NUM) {
            *off = -node_val[node_rhs[idx]];
            return 1;
        }
    }
    return 0;
}

/* NODE_ASSIGN の右辺が「帰納変数 ± 定数」の形か
 * 見て、合えば変更箇所としてステージする。
 * 合わなければ候補を落とす */
static void scan_assign(int node) {
    int rhs = node_lhs[node];
    int k = node_kind[rhs];
    if (k == NODE_ADD) {
        int l = node_lhs[rhs];
        int r = node_rhs[rhs];
        if (node_kind[l] == NODE_VAR &&
            node_val[l] == scan_var &&
            node_kind[r] == NODE_NUM) {
            scan_add_mod(node, node_val[r]);
            return;
        }
        if (node_kind[r] == NODE_VAR &&
            node_val[r] == scan_var &&
            node_kind[l] == NODE_NUM) {
            scan_add_mod(node, node_val[l]);
            return;
        }
    }
    if (k == NODE_SUB) {
        int l = node_lhs[rhs];
        if (node_kind[l] == NODE_VAR &&
            node_val[l] == scan_var &&
            node_kind[node_rhs[rhs]] == NODE_NUM) {
            scan_add_mod(node, -node_val[node_rhs[rhs]]);
            return;
        }
    }
    scan_bad = 1;
}

/* ループの部分木を歩く。候補集め (scan_var = -1)
 * では変更される変数を集め、候補が決まった後は
 * 変更箇所の検証とステージ、基底集めを同時に行う。
 * 辿る欄の規則は reg_walk と同じ (使わない欄の 0 を
 * 辿ると、実在の葉であるノード0 に吸い寄せられる) */
static void loop_scan(int node) {
    if (node < 0)
        return;
    int k = node_kind[node];
    if (scan_mark_hot &&
        (k == NODE_VAR || k == NODE_ASSIGN ||
         k == NODE_PREINC || k == NODE_POSTINC ||
         k == NODE_PREDEC || k == NODE_POSTDEC ||
         k == NODE_VA_START || k == NODE_VA_ARG ||
         (k == NODE_PINDEX && scan_mark_pindex))) {
        /* 見回り中: この部分木 (= ループの中) で
         * 参照・変更される変数に印を付ける */
        int hv = node_val[node];
        if (hv >= 0 && hv < 1280)
            evict_hot_bits[hv >> 3] =
                (char)(evict_hot_bits[hv >> 3] |
                       (1 << (hv & 7)));
    }
    if (k == NODE_ASSIGN) {
        if (scan_var < 0)
            scan_add_cand(node_val[node]);
        else if (node_val[node] == scan_var)
            scan_assign(node);
    }
    if (k == NODE_PREINC || k == NODE_POSTINC ||
        k == NODE_PREDEC || k == NODE_POSTDEC) {
        if (scan_var < 0)
            scan_add_cand(node_val[node]);
        else if (node_val[node] == scan_var) {
            if (k == NODE_PREINC || k == NODE_POSTINC)
                scan_add_mod(node, 1);
            else
                scan_add_mod(node, -1);
        }
    }
    if (k == NODE_VA_START || k == NODE_VA_ARG) {
        /* va_* (v66): ap の書き換えは変更として数える
         * (候補集めに載せ、帰納変数そのものが書き換わる
         * 形は変換を落とす) */
        if (scan_var < 0)
            scan_add_cand(node_val[node]);
        else if (node_val[node] == scan_var)
            scan_bad = 1;
    }
    if (scan_var >= 0 && k == NODE_INDEX) {
        int off = 0;
        if (arr_cols[node_val[node]] == 0 &&
            scan_index_form(node_rhs[node], &off))
            scan_add_base(0, node_val[node],
                          arr_esize[node_val[node]]);
        else if (arr_cols[node_val[node]] == 0)
            scan_affine(0, node_val[node],
                        arr_esize[node_val[node]],
                        node_rhs[node], -1);
    }
    if (scan_var >= 0 && k == NODE_PINDEX) {
        int off = 0;
        if (scan_index_form(node_rhs[node], &off))
            scan_add_base(1, node_val[node],
                          elem_esize(node));
        else
            scan_affine(1, node_val[node],
                        elem_esize(node),
                        node_rhs[node], -1);
    }
    if (scan_var >= 0 && k == NODE_INDEX_STORE) {
        int off = 0;
        if (arr_cols[node_val[node]] == 0 &&
            scan_index_form(node_lhs[node], &off))
            scan_add_base(0, node_val[node],
                          arr_esize[node_val[node]]);
        else if (arr_cols[node_val[node]] == 0)
            scan_affine(0, node_val[node],
                        arr_esize[node_val[node]],
                        node_lhs[node], -1);
    }
    if (scan_var >= 0 && k == NODE_MELEM) {
        int b = node_lhs[node];
        if (node_kind[b] == NODE_MEMBER &&
            node_rhs[b] == 1 &&
            node_kind[node_lhs[b]] == NODE_VAR)
            scan_affine(4, node_val[node_lhs[b]],
                        member_elem_size(node_val[node]),
                        node_rhs[node], node_val[node]);
    }
    if (scan_collect_base) {
        if ((k == NODE_INDEX || k == NODE_INDEX_STORE) &&
            arr_cols[node_val[node]] == 0 &&
            arr_owner[node_val[node]] < 0)
            scan_add_bbase(2, node_val[node], -1);
        if (k == NODE_MELEM) {
            int b = node_lhs[node];
            if (node_kind[b] == NODE_MEMBER &&
                node_rhs[b] == 1 &&
                node_kind[node_lhs[b]] == NODE_VAR)
                scan_add_bbase(3,
                               node_val[node_lhs[b]],
                               node_val[node]);
        }
        if (k == NODE_ASSIGN || k == NODE_PREINC ||
            k == NODE_POSTINC || k == NODE_PREDEC ||
            k == NODE_POSTDEC || k == NODE_VA_START ||
            k == NODE_VA_ARG)
            scan_add_cand(node_val[node]);
    }
    if (k == NODE_NUM || k == NODE_VAR || k == NODE_STR ||
        k == NODE_ARRAY || k == NODE_FADDR ||
        k == NODE_NUMFP || k == NODE_BREAK ||
        k == NODE_CONTINUE || k == NODE_DECL ||
        k == NODE_VDECL || k == NODE_PREINC ||
        k == NODE_POSTINC || k == NODE_PREDEC ||
        k == NODE_POSTDEC || k == NODE_VA_START ||
        k == NODE_VA_ARG || k == NODE_VA_END ||
        k == NODE_GOTO || k == NODE_LABEL ||
        k == NODE_ARR_INIT) {
        /* 葉と宣言: 子の欄は使われていない
         * (goto / ラベルは val がラベル番号、v68。
         * 配列初期化は val / lhs が配列番号、v69) */
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT || k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        loop_scan(node_lhs[node]);
    } else if (k == NODE_INDEX || k == NODE_ROWADDR ||
               k == NODE_PINDEX) {
        loop_scan(node_rhs[node]);
    } else if (k == NODE_FORSTEP) {
        loop_scan(node_val[node]);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        loop_scan(node_lhs[node]);
        loop_scan(node_rhs[node]);
        loop_scan(node_val[node]);
    } else {
        loop_scan(node_lhs[node]);
        loop_scan(node_rhs[node]);
    }
    loop_scan(node_next[node]);
}

/* 変数 v が帰納変数の候補かどうか */
static int loop_ind_eligible(int v, int f) {
    if (var_owner[v] != f)
        return 0;
    if (var_plevel[v] != 0)
        return 0;  /* ポインタ変数は ++ の歩幅が
                    * 値の変化量と一致しない */
    if (var_struct[v] > 0)
        return 0;  /* 構造体の値 */
    if (var_value_etype(v) & 64)
        return 0;  /* double */
    if (var_addrtaken[v])
        return 0;
    return 1;
}


/* ループ1つの基底席のステージ (LICM) */
static int st_nb;
static char st_bkind[12];
static int st_bbase[12];
static int st_bind[12];

/* ループ (node) の基底候補を集めてステージへ寄せ、
 * 数を返す。材料のポインタ変数がループの中で
 * 変更される・住所を取られる候補は落とす。
 * 参照が2回未満の基底は席の無駄なので落とす
 * (入口の組み立てと相殺される) */
static int loop_plan_bases(int node) {
    st_nb = 0;
    scan_nb = 0;
    scan_ncand = 0;
    scan_var = -2;
    scan_collect_base = 1;
    loop_scan(node_lhs[node]);
    loop_scan(node_rhs[node]);
    scan_collect_base = 0;
    for (int i = 0; i < scan_nb; i++) {
        if (scan_bbcount[i] < 2)
            continue;
        if (scan_bbkind[i] == 3) {
            int v = scan_bbid[i];
            int bad = 0;
            if (var_owner[v] != plan_f ||
                var_addrtaken[v])
                bad = 1;
            for (int c = 0; c < scan_ncand; c++) {
                if (scan_cand[c] == v)
                    bad = 1;
            }
            if (bad)
                continue;
        }
        st_bkind[st_nb] = scan_bbkind[i];
        st_bbase[st_nb] = scan_bbid[i];
        st_bind[st_nb] = scan_bbind[i];
        st_nb = st_nb + 1;
    }
    return st_nb;
}

/* ループ1つのポインタ表のステージ */
static int st_np;
static char st_pkind[24];
static int st_pbase[24];
static int st_pind[24];
static char st_pesz[24];
static char st_pcoef[24];
static char st_pmode[24];
static int st_prem[24];
static int st_pmem[24];

/* ループ (node) を調べ、ポインタの組をステージに
 * 寄せて数を返す。変更箇所の記録はその場で
 * 全体表へ入れる */
static int loop_plan_one(int node) {
    st_np = 0;
    scan_var = -1;
    scan_ncand = 0;
    loop_scan(node_lhs[node]);
    loop_scan(node_rhs[node]);
    plan_nmodvars = scan_ncand;
    for (int i = 0; i < scan_ncand; i++)
        plan_modvars[i] = scan_cand[i];
    for (int ci = 0; ci < scan_ncand; ci++) {
        int v = scan_cand[ci];
        if (!loop_ind_eligible(v, plan_f))
            continue;
        scan_var = v;
        scan_bad = 0;
        scan_nmod = 0;
        scan_nbase = 0;
        loop_scan(node_lhs[node]);
        loop_scan(node_rhs[node]);
        if (scan_bad || scan_nmod == 0 ||
            scan_nbase == 0)
            continue;
        if (xform_nmods + scan_nmod > cap_xmods)
            continue;  /* 記録が入り切らない候補は
                        * 諦める (安全側) */
        for (int m = 0; m < scan_nmod; m++) {
            int found = 0;
            for (int e = 0; e < xform_nmods; e++) {
                if (xform_mod_node[e] == scan_mnode[m] &&
                    xform_mod_var[e] == v &&
                    xform_mod_delta[e] == scan_mdelta[m])
                    found = 1;
            }
            if (!found) {
                xform_mod_node[xform_nmods] =
                    scan_mnode[m];
                xform_mod_var[xform_nmods] = v;
                xform_mod_delta[xform_nmods] =
                    scan_mdelta[m];
                xform_nmods = xform_nmods + 1;
            }
        }
        for (int b = 0; b < scan_nbase; b++) {
            int found = 0;
            for (int j = 0; j < st_np; j++) {
                if (st_pkind[j] == scan_bkind[b] &&
                    st_pbase[j] == scan_bid[b] &&
                    st_pind[j] == v &&
                    st_pcoef[j] == scan_bcoef[b] &&
                    st_pmode[j] == scan_bmode[b] &&
                    st_pmem[j] == scan_bmem[b] &&
                    node_equal(st_prem[j], scan_brem[b]))
                    found = 1;
            }
            if (!found && st_np < 24) {
                st_pkind[st_np] = scan_bkind[b];
                st_pbase[st_np] = scan_bid[b];
                st_pind[st_np] = v;
                st_pesz[st_np] = scan_besz[b];
                st_pcoef[st_np] = scan_bcoef[b];
                st_pmode[st_np] = scan_bmode[b];
                st_prem[st_np] = scan_brem[b];
                st_pmem[st_np] = scan_bmem[b];
                st_np = st_np + 1;
            }
        }
    }
    return st_np;
}

/* 文の並びを歩いてループを探す。enclosing は
 * 外側の有効なループが末尾の空き席に使っている
 * ポインタ数、lent_mask は外側のループが貸し出し
 * 中の席の印 (割り付け順のビット集合。見回りでは
 * 使わない) */
static int plan_assigned;
static int plan_max_end;
static int plan_seats;  /* 席の総数: 11 か、葉関数なら
                         * a2〜a7 を足して 17 (ステップ3) */
/* レジスタートレードオフ (v59): 見回りの状態。
 * 見回り中はポインタ表へ入れず、予算で落ちる
 * ループの不足分 (survey_need) だけを数える */
static int plan_survey;
static int survey_need;

/* レジスタ番号から割り付け順へ戻す
 * (s1=0、s2〜s11=1〜10、a2〜a7=11〜16) */
static int reg_slot_index(int reg) {
    if (reg == REG_S1)
        return 0;
    if (reg >= 18)
        return reg - 17;
    return reg - 1;
}

/* ループ (node) の中で参照される割り付け済み変数の
 * 席の印を返す (v62)。走査は loop_scan の見回りの
 * 印 (evict_hot_bits) を使い回す。歩くポインタの
 * 材料 (帰納変数と、基底になるポインタ変数) は
 * 入口の初期化で読むので、熱いものとして足す */
static int plan_loop_hotmask(int node) {
    for (int b = 0; b < 160; b++)
        evict_hot_bits[b] = 0;
    scan_mark_hot = 1;
    scan_mark_pindex = 1;
    loop_scan(node_lhs[node]);
    loop_scan(node_rhs[node]);
    scan_mark_hot = 0;
    scan_mark_pindex = 0;
    int mask = 0;
    for (int v = 0; v < nvar; v++) {
        if (var_owner[v] != plan_f || var_reg[v] == 0)
            continue;
        if (evict_is_hot(v))
            mask = mask | (1 << reg_slot_index(var_reg[v]));
    }
    for (int j = 0; j < st_np; j++) {
        if (var_reg[st_pind[j]] != 0)
            mask = mask |
                (1 << reg_slot_index(var_reg[st_pind[j]]));
        if (st_pkind[j] == 1 &&
            var_reg[st_pbase[j]] != 0)
            mask = mask |
                (1 << reg_slot_index(var_reg[st_pbase[j]]));
    }
    return mask;
}

/* 帰納変数の除去 (設計は doc/induction-elim.md):
 * 終了判定専用変数のカウントダウン化と、添字
 * 専用変数の更新除去。計画はここで作り、生成側
 * (03-gen.c / 03-genstmt.c) が表を見て従う */
int xform_cd_loop[256];
int xform_cd_var[256];
int xform_cd_bound[256];
int xform_cd_adj[256];
int xform_cd_slot[256];
int xform_cd_upd[256];
int xform_ncd;
int xform_el_loop[512];
int xform_el_node[512];
int xform_el_var[512];
int xform_el_step[512];
char xform_el_rest[512];
int xform_nel;

static int ie_var;
static int ie_reads;
static int ie_index_reads;
static int ie_bad;
static int ie_upd;
static int ie_step;

/* アクセスノード node (INDEX/PINDEX/INDEX_STORE/MELEM) の添字が、
 * 現ループで計画済みの歩くポインタ (st_p[]) に覆われているか判定する。
 * 1 = 添字全体が置換済み、2 = mode 2 で v 項のみ置換 (*out_rem を別途走査)、
 * 0 = 未置換 (自前判断: 覆われていない読みを見落とさないため厳密照合) */
static int ie_ptr_covers(int node, int v, int *out_rem) {
    int k = node_kind[node];
    int akind = -1;
    int abase = -1;
    int amem = -1;
    int aidx = -1;
    int aesz = 0;
    if (k == NODE_MELEM) {
        int b = node_lhs[node];
        if (node_kind[b] == NODE_MEMBER &&
            node_rhs[b] == 1 &&
            node_kind[node_lhs[b]] == NODE_VAR) {
            akind = 4;
            abase = node_val[node_lhs[b]];
            amem = node_val[node];
            aidx = node_rhs[node];
            aesz = member_elem_size(node_val[node]);
        }
    } else if (k == NODE_PINDEX) {
        akind = 1;
        abase = node_val[node];
        aidx = node_rhs[node];
        aesz = elem_esize(node);
    } else if (k == NODE_INDEX || k == NODE_INDEX_STORE) {
        if (arr_cols[node_val[node]] == 0) {
            akind = 0;
            abase = node_val[node];
            aidx = (k == NODE_INDEX) ? node_rhs[node]
                                     : node_lhs[node];
            aesz = elem_esize(node);
        }
    }
    if (akind < 0)
        return 0;
    for (int j = 0; j < st_np; j++) {
        if (st_pind[j] != v || st_pkind[j] != akind ||
            st_pbase[j] != abase || st_pmem[j] != amem ||
            st_pesz[j] != aesz)
            continue;
        if (st_pmode[j] == 0) {
            int saved_sv = scan_var;
            int off = 0;
            scan_var = v;
            int ok = scan_index_form(aidx, &off);
            scan_var = saved_sv;
            if (ok && off >= -262143 && off <= 262143) {
                int boff = off * aesz;
                if (boff >= -2048 && boff <= 2047)
                    return 1;
            }
            continue;
        }
        int coef = 0;
        int rem = -1;
        if (!affine_decomp(aidx, v, &coef, &rem))
            continue;
        if (coef != st_pcoef[j])
            continue;
        if (st_pmode[j] == 1) {
            if (node_equal(aidx, st_prem[j]))
                return 1;
        } else {
            if (node_equal(rem, st_prem[j])) {
                *out_rem = rem;
                return 2;
            }
        }
    }
    return 0;
}

static void ie_walk(int node, int in_index, int top) {
    if (node <= 0)
        return;
    int k = node_kind[node];
    if (k == NODE_BREAK || k == NODE_CONTINUE ||
        k == NODE_GOTO || k == NODE_LABEL)
        ie_bad = 1;
    if (k == NODE_VAR && node_val[node] == ie_var) {
        if (in_index)
            ie_index_reads = ie_index_reads + 1;
        else
            ie_reads = ie_reads + 1;
    }
    if (k == NODE_ASSIGN && node_val[node] == ie_var) {
        int r = node_lhs[node];
        if (top && ie_upd < 0 &&
            node_kind[r] == NODE_ADD &&
            node_kind[node_lhs[r]] == NODE_VAR &&
            node_val[node_lhs[r]] == ie_var &&
            node_kind[node_rhs[r]] == NODE_NUM) {
            ie_upd = node;
            ie_step = node_val[node_rhs[r]];
        } else if (top && ie_upd < 0 &&
                   node_kind[r] == NODE_SUB &&
                   node_kind[node_lhs[r]] == NODE_VAR &&
                   node_val[node_lhs[r]] == ie_var &&
                   node_kind[node_rhs[r]] == NODE_NUM) {
            ie_upd = node;
            ie_step = -node_val[node_rhs[r]];
        } else {
            ie_bad = 1;
        }
        /* 右辺の自分読みは更新の一部として数えない。
         * ただし後続の文は必ず見る: 更新の後の読み・
         * break・2つ目の更新を見落とすと、凍結した
         * 変数を読む形になってしまう */
        ie_walk(node_next[node], in_index, top);
        return;
    }
    if ((k == NODE_PREINC || k == NODE_POSTINC ||
         k == NODE_PREDEC || k == NODE_POSTDEC) &&
        node_val[node] == ie_var) {
        if (top && ie_upd < 0) {
            ie_upd = node;
            ie_step = (k == NODE_PREINC || k == NODE_POSTINC)
                      ? 1 : -1;
        } else {
            ie_bad = 1;
        }
        ie_walk(node_next[node], in_index, top);
        return;
    }
    if (k == NODE_ADDR &&
        node_kind[node_lhs[node]] == NODE_VAR &&
        node_val[node_lhs[node]] == ie_var)
        ie_bad = 1;
    /* 子の辿り方は loop_scan と同じ規則にする。
     * INDEX/PINDEX/INDEX_STORE/MELEM は歩くポインタに
     * 完全に覆われている場合だけ添字走査を省く */
    if (k == NODE_NUM || k == NODE_VAR ||
        k == NODE_STR || k == NODE_ARRAY ||
        k == NODE_FADDR || k == NODE_NUMFP ||
        k == NODE_BREAK || k == NODE_CONTINUE ||
        k == NODE_DECL || k == NODE_VDECL ||
        k == NODE_PREINC || k == NODE_POSTINC ||
        k == NODE_PREDEC || k == NODE_POSTDEC ||
        k == NODE_VA_START || k == NODE_VA_ARG ||
        k == NODE_VA_END || k == NODE_GOTO ||
        k == NODE_LABEL || k == NODE_ARR_INIT) {
        /* 葉と宣言: 子は無い */
    } else if (k == NODE_INDEX || k == NODE_PINDEX) {
        int rem = -1;
        int cov = ie_ptr_covers(node, ie_var, &rem);
        if (cov == 1)
            ie_index_reads = ie_index_reads + 1;
        else if (cov == 2) {
            ie_index_reads = ie_index_reads + 1;
            ie_walk(rem, 0, 0);
        } else
            ie_walk(node_rhs[node], 0, 0);
    } else if (k == NODE_INDEX_STORE) {
        int rem = -1;
        int cov = ie_ptr_covers(node, ie_var, &rem);
        if (cov == 1)
            ie_index_reads = ie_index_reads + 1;
        else if (cov == 2) {
            ie_index_reads = ie_index_reads + 1;
            ie_walk(rem, 0, 0);
        } else
            ie_walk(node_lhs[node], 0, 0);
        ie_walk(node_rhs[node], 0, 0);
    } else if (k == NODE_MELEM) {
        ie_walk(node_lhs[node], 0, 0);
        int rem = -1;
        int cov = ie_ptr_covers(node, ie_var, &rem);
        if (cov == 1)
            ie_index_reads = ie_index_reads + 1;
        else if (cov == 2) {
            ie_index_reads = ie_index_reads + 1;
            ie_walk(rem, 0, 0);
        } else
            ie_walk(node_rhs[node], 0, 0);
    } else if (k == NODE_ROWADDR) {
        ie_walk(node_rhs[node], 0, 0);
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT || k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        ie_walk(node_lhs[node], 0, 0);
    } else if (k == NODE_FORSTEP) {
        ie_walk(node_val[node], 0, top);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        ie_walk(node_lhs[node], 0, 0);
        ie_walk(node_rhs[node], 0, 0);
        ie_walk(node_val[node], 0, 0);
    } else {
        ie_walk(node_lhs[node], 0, 0);
        ie_walk(node_rhs[node], 0, 0);
    }
    ie_walk(node_next[node], in_index, top);
}

/* skip_loop の外側で変数 target_var が読まれる (または & 取得される) か調べる。
 * 読まれなければ 0 (出口復元不要の候補) */
static int ie_out_var;
static int ie_out_skip;
static int ie_out_used;

static void ie_walk_outside(int n) {
    if (n <= 0 || ie_out_used)
        return;
    if (n == ie_out_skip) {
        ie_walk_outside(node_next[n]);
        return;
    }
    int k = node_kind[n];
    if ((k == NODE_VAR || k == NODE_PINDEX ||
         k == NODE_PREINC || k == NODE_POSTINC ||
         k == NODE_PREDEC || k == NODE_POSTDEC ||
         k == NODE_VA_START || k == NODE_VA_ARG) &&
        node_val[n] == ie_out_var) {
        ie_out_used = 1;
        return;
    }
    if (k == NODE_ADDR && node_lhs[n] > 0 &&
        node_kind[node_lhs[n]] == NODE_VAR &&
        node_val[node_lhs[n]] == ie_out_var) {
        ie_out_used = 1;
        return;
    }
    if (k == NODE_NUM || k == NODE_VAR ||
        k == NODE_STR || k == NODE_ARRAY ||
        k == NODE_FADDR || k == NODE_NUMFP ||
        k == NODE_BREAK || k == NODE_CONTINUE ||
        k == NODE_DECL || k == NODE_VDECL ||
        k == NODE_PREINC || k == NODE_POSTINC ||
        k == NODE_PREDEC || k == NODE_POSTDEC ||
        k == NODE_VA_START || k == NODE_VA_ARG ||
        k == NODE_VA_END || k == NODE_GOTO ||
        k == NODE_LABEL || k == NODE_ARR_INIT) {
        /* 子なし */
    } else if (k == NODE_INDEX || k == NODE_PINDEX ||
               k == NODE_ROWADDR) {
        ie_walk_outside(node_rhs[n]);
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT || k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        ie_walk_outside(node_lhs[n]);
    } else if (k == NODE_FORSTEP) {
        ie_walk_outside(node_val[n]);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        ie_walk_outside(node_lhs[n]);
        ie_walk_outside(node_rhs[n]);
        ie_walk_outside(node_val[n]);
    } else if (k == NODE_SWITCH) {
        ie_walk_outside(node_lhs[n]);
        ie_walk_outside(node_rhs[n]);
    } else {
        ie_walk_outside(node_lhs[n]);
        ie_walk_outside(node_rhs[n]);
    }
    ie_walk_outside(node_next[n]);
}

/* for ループの初期化部 (node_val[loop]) が変数 v へ無条件代入するか */
static int ie_for_inits_var(int loop, int v) {
    if (node_kind[loop] != NODE_FOR)
        return 0;
    for (int s = node_val[loop]; s > 0; s = node_next[s]) {
        if (node_kind[s] == NODE_ASSIGN && node_val[s] == v)
            return 1;
    }
    return 0;
}

static int ie_needs_restore(int loop, int v, int in_outer_loop) {
    ie_out_var = v;
    ie_out_skip = loop;
    ie_out_used = 0;
    ie_walk_outside(func_body[plan_f]);
    if (ie_out_used)
        return 1;
    if (in_outer_loop && !ie_for_inits_var(loop, v))
        return 1;
    return 0;
}

/* ループのカウントダウン化と更新除去を計画する。
 * while と for、i++ / ++i、歩くポインタで覆われた
 * 終了判定変数、2 べき歩幅 (1/2/4/8) に対応する。
 * 席が要るのはカウントダウンの 1 本だけなので、
 * 追加で要る席の数を返す */
static int loop_plan_indelim(int node, int in_outer_loop) {
    if (node_kind[node] != NODE_WHILE &&
        node_kind[node] != NODE_FOR)
        return 0;
    if (xform_ncd >= 256)
        return 0;
    int cond = node_lhs[node];
    if (cond <= 0)
        return 0;
    int ck = node_kind[cond];
    if (ck != NODE_LT && ck != NODE_LE)
        return 0;
    if (node_kind[node_lhs[cond]] != NODE_VAR)
        return 0;
    int v = node_val[node_lhs[cond]];
    if (var_value_etype(v) & 16)
        return 0;  /* 符号なしは signed bge と意味が異なる */
    int bound = node_rhs[cond];
    if (node_kind[bound] != NODE_NUM &&
        node_kind[bound] != NODE_VAR)
        return 0;
    if (node_kind[bound] == NODE_VAR) {
        int bv = node_val[bound];
        if (var_addrtaken[bv] || (var_value_etype(bv) & 16))
            return 0;
        for (int i = 0; i < plan_nmodvars; i++) {
            if (plan_modvars[i] == bv)
                return 0;
        }
    }
    if (!loop_ind_eligible(v, plan_f))
        return 0;
    ie_var = v;
    ie_reads = 0;
    ie_index_reads = 0;
    ie_bad = 0;
    ie_upd = -1;
    ie_step = 0;
    ie_walk(node_rhs[node], 0, 1);
    int sh = -1;
    if (ie_step == 1) sh = 0;
    else if (ie_step == 2) sh = 1;
    else if (ie_step == 4) sh = 2;
    else if (ie_step == 8) sh = 3;
    if (ie_bad || ie_reads != 0 || ie_upd < 0 || sh < 0)
        return 0;
    int ci = xform_ncd;
    xform_cd_loop[ci] = node;
    xform_cd_var[ci] = v;
    xform_cd_bound[ci] = bound;
    /* bit0: LE 補正 (+1)、bit1..2: 歩幅のシフト量 (0..3)、bit4: 出口復元要否 */
    int v_rest = ie_needs_restore(node, v, in_outer_loop);
    xform_cd_adj[ci] = (v_rest ? 16 : 0) | (sh << 1) |
                       ((ck == NODE_LE) ? 1 : 0);
    xform_cd_slot[ci] = -1;
    xform_cd_upd[ci] = ie_upd;
    xform_ncd = xform_ncd + 1;
    /* 添字専用変数の更新除去 */
    for (int j = 0; j < st_np; j++) {
        int u = st_pind[j];
        if (u == v)
            continue;
        int dup = 0;
        for (int e = 0; e < xform_nel; e++) {
            if (xform_el_loop[e] == node &&
                xform_el_var[e] == u)
                dup = 1;
        }
        if (dup || xform_nel >= 512)
            continue;
        ie_var = u;
        ie_reads = 0;
        ie_index_reads = 0;
        ie_bad = 0;
        ie_upd = -1;
        ie_step = 0;
        ie_walk(node_rhs[node], 0, 1);
        if (ie_bad || ie_reads != 0 || ie_upd < 0)
            continue;
        xform_el_loop[xform_nel] = node;
        xform_el_node[xform_nel] = ie_upd;
        xform_el_var[xform_nel] = u;
        xform_el_step[xform_nel] = ie_step;
        xform_el_rest[xform_nel] =
            (char)ie_needs_restore(node, u, in_outer_loop);
        xform_nel = xform_nel + 1;
    }
    return 1;
}

static int plan_ldepth;

static void loop_plan_visit(int head, int enclosing,
                            int lent_mask) {
    for (int s = head; s != -1; s = node_next[s]) {
        int k = node_kind[s];
        if (k == NODE_IF) {
            loop_plan_visit(node_rhs[s], enclosing,
                            lent_mask);
            loop_plan_visit(node_val[s], enclosing,
                            lent_mask);
        } else if (k == NODE_SWITCH) {
            for (int g = node_rhs[s]; g != -1;
                 g = node_next[g])
                loop_plan_visit(node_lhs[g], enclosing,
                                lent_mask);
        } else if (k == NODE_WHILE ||
                   k == NODE_DOWHILE ||
                   k == NODE_FOR) {
            int np = loop_plan_one(s);
            int nb = loop_plan_bases(s);
            int cd_mark = xform_ncd;
            int el_mark = xform_nel;
            int cd = plan_survey ? 0 :
                     loop_plan_indelim(s, plan_ldepth > 0);
            int ntot = np + nb + cd;
            int add_tail = 0;
            int add_mask = 0;
            if (plan_survey) {
                /* 見回り (v59): 不足分 = そのループと
                 * 祖先の np の合計 - 空き席、の最大値。
                 * enclosing は祖先の np の合計として
                 * 渡ってくる (上限の見積もり) */
                if (ntot > 0) {
                    int need = enclosing + ntot -
                        (plan_seats - plan_assigned);
                    if (need > survey_need)
                        survey_need = need;
                    add_tail = ntot;
                }
            } else if (ntot > 0 &&
                xform_nloops < cap_xloops &&
                xform_nptrs + ntot <= cap_xptrs) {
                /* レジスタ圧の緩和 (v62): 末尾の空き席
                 * で足りなければ、本体で使われて
                 * いない割り付け済み変数を最大3個
                 * 退避して席を貸す */
                int freetail = plan_seats - plan_assigned -
                    enclosing;
                int tail_take = ntot;
                if (tail_take > freetail)
                    tail_take = freetail;
                if (cd && (ntot > tail_take ||
                           np + nb == 0)) {
                    /* カウントダウンの席が退避で
                     * 賄われる場合と、席不足で歩く
                     * ポインタごと計画が落ちる場合は
                     * 変換しない: synth 側で大きく
                     * 遅くなった (2026-12-14
                     * PERFSEC +15.5%) */
                    xform_ncd = cd_mark;
                    xform_nel = el_mark;
                    cd = 0;
                    ntot = np + nb;
                    tail_take = ntot;
                    if (tail_take > freetail)
                        tail_take = freetail;
                }
                int need = ntot - tail_take;
                int vict[3];
                int nvict = 0;
                int ok = 1;
                if (need > 3)
                    ok = 0;
                if (ok && need > 0) {
                    int hot = plan_loop_hotmask(s);
                    while (nvict < need) {
                        int best = -1;
                        for (int v = 0; v < nvar; v++) {
                            if (var_owner[v] != plan_f ||
                                var_reg[v] == 0)
                                continue;
                            int si =
                                reg_slot_index(var_reg[v]);
                            if (si < 0 || si >= plan_seats)
                                continue;
                            if ((hot >> si) & 1)
                                continue;
                            if ((lent_mask >> si) & 1)
                                continue;
                            if ((add_mask >> si) & 1)
                                continue;
                            if (best < 0 ||
                                var_refcount[v] <
                                    var_refcount[best])
                                best = v;
                        }
                        if (best < 0) {
                            ok = 0;
                            break;
                        }
                        vict[nvict] = best;
                        nvict = nvict + 1;
                        add_mask = add_mask |
                            (1 << reg_slot_index(
                                 var_reg[best]));
                    }
                    if (xform_nvict + nvict > cap_xloops)
                        ok = 0;
                }
                if (ok) {
                    int li = xform_nloops;
                    xform_nloops = xform_nloops + 1;
                    xform_loop_node[li] = s;
                    xform_loop_first[li] = xform_nptrs;
                    xform_loop_cnt[li] = np + nb;
                    xform_loop_vfirst[li] = xform_nvict;
                    xform_loop_vcnt[li] = nvict;
                    for (int j = 0; j < np; j++) {
                        xform_ptr_kind[xform_nptrs] =
                            st_pkind[j];
                        xform_ptr_base[xform_nptrs] =
                            st_pbase[j];
                        xform_ptr_ind[xform_nptrs] =
                            st_pind[j];
                        xform_ptr_esz[xform_nptrs] =
                            st_pesz[j];
                        xform_ptr_coef[xform_nptrs] =
                            st_pcoef[j];
                        xform_ptr_mode[xform_nptrs] =
                            st_pmode[j];
                        xform_ptr_rem[xform_nptrs] =
                            st_prem[j];
                        xform_ptr_mem[xform_nptrs] =
                            st_pmem[j];
                        if (j < tail_take)
                            xform_ptr_slot[xform_nptrs] =
                                plan_assigned +
                                enclosing + j;
                        else
                            xform_ptr_slot[xform_nptrs] =
                                reg_slot_index(var_reg[
                                    vict[j - tail_take]]);
                        xform_nptrs = xform_nptrs + 1;
                    }
                    /* 基底席 (LICM): ポインタの後ろの
                     * 席を使う。ind は kind 3 の
                     * メンバ番号 (kind 2 は -1) */
                    for (int j = 0; j < nb; j++) {
                        int jj = np + j;
                        xform_ptr_kind[xform_nptrs] =
                            st_bkind[j];
                        xform_ptr_base[xform_nptrs] =
                            st_bbase[j];
                        xform_ptr_ind[xform_nptrs] =
                            st_bind[j];
                        xform_ptr_esz[xform_nptrs] = 0;
                        xform_ptr_coef[xform_nptrs] = 1;
                        xform_ptr_mode[xform_nptrs] = 0;
                        xform_ptr_rem[xform_nptrs] = -1;
                        xform_ptr_mem[xform_nptrs] = -1;
                        if (jj < tail_take)
                            xform_ptr_slot[xform_nptrs] =
                                plan_assigned +
                                enclosing + jj;
                        else
                            xform_ptr_slot[xform_nptrs] =
                                reg_slot_index(var_reg[
                                    vict[jj - tail_take]]);
                        xform_nptrs = xform_nptrs + 1;
                    }
                    if (cd) {
                        int jj = np + nb;
                        if (jj < tail_take)
                            xform_cd_slot[cd_mark] =
                                plan_assigned +
                                enclosing + jj;
                        else
                            xform_cd_slot[cd_mark] =
                                reg_slot_index(var_reg[
                                    vict[jj - tail_take]]);
                    }
                    for (int j = 0; j < nvict; j++) {
                        xform_vict_var[xform_nvict] =
                            vict[j];
                        xform_nvict = xform_nvict + 1;
                    }
                    if (plan_assigned + enclosing +
                        tail_take > plan_max_end)
                        plan_max_end = plan_assigned +
                            enclosing + tail_take;
                    add_tail = tail_take;
                } else {
                    add_mask = 0;
                    xform_ncd = cd_mark;
                    xform_nel = el_mark;
                }
            } else if (cd) {
                /* 席の上限で計画に載らなかった場合も
                 * 戻す。残すと更新除去だけが効いて
                 * 出口復元が無くなる */
                xform_ncd = cd_mark;
                xform_nel = el_mark;
            }
            plan_ldepth = plan_ldepth + 1;
            loop_plan_visit(node_rhs[s],
                            enclosing + add_tail,
                            lent_mask | add_mask);
            plan_ldepth = plan_ldepth - 1;
        }
    }
}

/* 関数 f のループ最適化の計画。割り付け (assigned 本)
 * の後ろの s レジスタをポインタに使い、退避本数が
 * 増えたら func_saved_regs へ反映する */
static void loop_plan(int f, int assigned) {
    /* goto を含む関数ではループ変換を丸ごと切る
     * (v68、設計は doc/goto.md)。変換はループの
     * 出入口 (条件の偽と break) で状態を復帰する
     * 前提で、goto はその出入口を通らずに出入り
     * するため。計画に載せなければ、生成側の
     * begin / restore は何もしない */
    if (func_has_goto[f])
        return;
    plan_f = f;
    plan_assigned = assigned;
    plan_max_end = assigned;
    loop_plan_visit(func_body[f], 0, 0);
    if (plan_max_end > assigned) {
        /* 退避本数は s 分だけ (a の席は退避なし) */
        int sv = plan_max_end;
        if (sv > 11)
            sv = 11;
        func_saved_regs[f] = sv;
    }
}

/* 関数 f の割り付け計画 (一度だけ作り、使い回す) */
/* 定数伝播: 1回だけ定数を代入されるローカル
 * 変数の使用箇所を、その定数に置き換える。
 * 代入が関数本体の直下の文で、goto が無い場合
 * だけ (実行順序の保証のため)。置き換えた後は
 * 参照回数が減り、レジスタ割り付けの対象からも
 * 外れやすくなる。
 * 伝播するのは 0 以上の定数だけ。NODE_NUM の
 * 負値は符号なし32ビットとしてゼロ拡張されて
 * 生成されるので、-1 のような値は NODE_NEG で
 * 包んだ形でしか表せず、そのまま数ノードに
 * 置き換えると上位32ビットが変わる。変数の型
 * に収まらない値 (int16 への 40000 など) も、
 * 代入時の切り詰めと読み出し時の拡張を経た値
 * と食い違うので伝播しない。
 * 置き換えた数ノードには変数の型タグを持たせる。
 * 演算の幅や符号は被演算子の型タグで決まるため、
 * 型タグを落とすと int32 の折り返し (W 形式) や
 * uint64 の符号なし比較が 64 ビットの演算に
 * 化けてしまう (v60 の境界一式で発覚)。型付け
 * (type_node) は型タグのある数ノードをそのまま
 * 残し、インライン展開の複製も型タグを運ぶ */
static int cp_f;
static int cp_writes[1024];
static int cp_value[1024];
static int cp_assign[1024];
static int cp_top[1024];
static int cp_bad;

/* 子ノードの辿り方。reg_walk と同じく種類ごと
 * に決める (else の文や for の初期化は val に
 * 入るので、そこでの代入を見落とすと、書き
 * 換えられる変数を定数とみなしてしまう) */
static void cp_walk(int node, int top) {
    if (node < 0)
        return;
    int k = node_kind[node];
    if (k == NODE_GOTO || k == NODE_LABEL)
        cp_bad = 1;
    if (k == NODE_ASSIGN && node_val[node] < 1024) {
        int v = node_val[node];
        cp_writes[v] = cp_writes[v] + 1;
        cp_assign[v] = node;
        cp_top[v] = top;
        int r = node_lhs[node];
        if (node_kind[r] == NODE_NUM)
            cp_value[v] = node_val[r];
        else {
            /* NODE_NEG で包んだ負の定数も含め、
             * 数ノードそのものでない右辺は伝播
             * しない (書き込みを余分に数える) */
            cp_value[v] = 0;
            cp_writes[v] = cp_writes[v] + 1;
        }
    }
    if ((k == NODE_PREINC || k == NODE_POSTINC ||
         k == NODE_PREDEC || k == NODE_POSTDEC ||
         k == NODE_VA_START || k == NODE_VA_ARG) &&
        node_val[node] < 1024)
        cp_writes[node_val[node]] =
            cp_writes[node_val[node]] + 1;
    if (k == NODE_ADDR &&
        node_kind[node_lhs[node]] == NODE_VAR &&
        node_val[node_lhs[node]] < 1024)
        cp_writes[node_val[node_lhs[node]]] =
            cp_writes[node_val[node_lhs[node]]] + 1;
    if (k == NODE_NUM || k == NODE_VAR ||
        k == NODE_STR || k == NODE_ARRAY ||
        k == NODE_FADDR || k == NODE_NUMFP ||
        k == NODE_BREAK || k == NODE_CONTINUE ||
        k == NODE_DECL || k == NODE_VDECL ||
        k == NODE_PREINC || k == NODE_POSTINC ||
        k == NODE_PREDEC || k == NODE_POSTDEC ||
        k == NODE_VA_START || k == NODE_VA_ARG ||
        k == NODE_VA_END || k == NODE_GOTO ||
        k == NODE_LABEL || k == NODE_ARR_INIT) {
        /* 葉と宣言: 子の欄は使われていない */
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT ||
               k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        cp_walk(node_lhs[node], 0);
    } else if (k == NODE_INDEX ||
               k == NODE_ROWADDR ||
               k == NODE_PINDEX) {
        cp_walk(node_rhs[node], 0);
    } else if (k == NODE_FORSTEP) {
        cp_walk(node_val[node], 0);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        cp_walk(node_lhs[node], 0);
        cp_walk(node_rhs[node], 0);
        cp_walk(node_val[node], 0);
    } else {
        cp_walk(node_lhs[node], 0);
        cp_walk(node_rhs[node], 0);
    }
    cp_walk(node_next[node], top);
}

/* 定数が変数の型にそのまま収まるか。収まらない
 * 値は代入で切り詰められ、読み出しで符号拡張
 * (符号なし型ではゼロ拡張) されるため、元の
 * 数ノードの値とは食い違う */
static int cp_fits(int v) {
    int et = var_etype[v];
    int size = et & 15;
    int val = cp_value[v];
    if (val < 0)
        return 0;
    if (size == 1)
        return val <= ((et & 16) ? 255 : 127);
    if (size == 2)
        return val <= ((et & 16) ? 65535 : 32767);
    return 1;
}

static void cp_replace(int node) {
    if (node < 0)
        return;
    int k = node_kind[node];
    if (k == NODE_VAR) {
        int v = node_val[node];
        /* var_qual の 1 (static) と 4 (volatile)
         * は対象外: 前者は呼び出しをまたいで値が
         * 残り、後者は読み出し自体に意味がある */
        if (v < 1024 && var_owner[v] == cp_f &&
            cp_writes[v] == 1 && cp_top[v] &&
            cp_assign[v] < node &&
            var_struct[v] == 0 &&
            var_plevel[v] == 0 &&
            !(var_etype[v] & 64) &&
            !(var_qual[v] & 5) &&
            cp_fits(v)) {
            node_kind[node] = NODE_NUM;
            node_val[node] = cp_value[v];
            node_etype[node] = var_etype[v];
        }
        return;
    }
    if (k == NODE_NUM || k == NODE_STR ||
        k == NODE_ARRAY || k == NODE_FADDR ||
        k == NODE_NUMFP || k == NODE_BREAK ||
        k == NODE_CONTINUE || k == NODE_DECL ||
        k == NODE_VDECL || k == NODE_PREINC ||
        k == NODE_POSTINC || k == NODE_PREDEC ||
        k == NODE_POSTDEC || k == NODE_VA_START ||
        k == NODE_VA_ARG || k == NODE_VA_END ||
        k == NODE_GOTO || k == NODE_LABEL ||
        k == NODE_ARR_INIT) {
        /* 葉と宣言: 子の欄は使われていない */
    } else if (k == NODE_DEREF || k == NODE_ASSIGN ||
               k == NODE_PUTC || k == NODE_CALL ||
               k == NODE_NOT || k == NODE_NEG ||
               k == NODE_RETURN || k == NODE_ADDR ||
               k == NODE_EPRE || k == NODE_EPOST ||
               k == NODE_BITNOT ||
               k == NODE_SYSCALL3 ||
               k == NODE_CAST || k == NODE_MEMBER ||
               k == NODE_CASE) {
        cp_replace(node_lhs[node]);
    } else if (k == NODE_INDEX ||
               k == NODE_ROWADDR ||
               k == NODE_PINDEX) {
        cp_replace(node_rhs[node]);
    } else if (k == NODE_FORSTEP) {
        cp_replace(node_val[node]);
    } else if (k == NODE_IF || k == NODE_FOR ||
               k == NODE_COND) {
        cp_replace(node_lhs[node]);
        cp_replace(node_rhs[node]);
        cp_replace(node_val[node]);
    } else {
        cp_replace(node_lhs[node]);
        cp_replace(node_rhs[node]);
    }
    cp_replace(node_next[node]);
}

static void const_prop(int f) {
    if (func_body[f] < 0)
        return;
    cp_f = f;
    cp_bad = 0;
    for (int v = 0; v < 1024; v++) {
        cp_writes[v] = 0;
        cp_value[v] = 0;
        cp_assign[v] = -1;
        cp_top[v] = 0;
    }
    cp_walk(func_body[f], 1);
    if (cp_bad)
        return;
    cp_replace(func_body[f]);
}

void func_reg_plan(int f) {
    if (f < 0 || reg_plan_done[f])
        return;
    reg_plan_done[f] = 1;
    /* インライン化 (v58): 複製変数でフレームが
     * 増えるので、割り付けより先に計画する */
    inline_plan(f);
    const_prop(f);
    func_saved_regs[f] = 0;
    func_saved_fregs[f] = 0;
    if (func_body[f] < 0)
        return;  /* 宣言だけの関数 */
    int v;
    for (v = 0; v < nvar; v++) {
        if (var_owner[v] == f) {
            var_refcount[v] = 0;
            var_addrtaken[v] = 0;
            var_reg[v] = 0;
            var_freg[v] = 0;
        }
    }
    plan_leaf = 1;
    reg_walk_loop = 0;
    reg_walk(func_body[f]);
    plan_seats = plan_leaf ? 17 : 11;
    /* 参照の多い順に席の数まで。同数なら変数番号の
     * 小さい方を先に (決定的にするため) */
    int assigned = 0;
    while (assigned < plan_seats) {
        int best = -1;
        for (v = 0; v < nvar; v++) {
            if (!reg_eligible(v, f) || var_reg[v] != 0)
                continue;
            if (best < 0 ||
                var_refcount[v] > var_refcount[best])
                best = v;
        }
        if (best < 0)
            break;
        var_reg[best] = saved_reg_no(assigned);
        assigned = assigned + 1;
    }
    func_saved_regs[f] = assigned > 11 ? 11 : assigned;
    /* レジスタートレードオフ (v59、設計は
     * doc/reg-tradeoff.md): 割り付けが場所を
     * 使い切って歩くポインタが入らないとき、
     * 帰納変数ではない割り付けを参照の少ない
     * 順に最大2個外し、席を詰め直してポインタに
     * 明け渡す。まず見回りで不足分を数える
     * (変更箇所の記録は見回りの副作用で残り、
     * 外す相手の判定に使う)。goto を含む関数では
     * ループ変換自体を切るので、見回りもしない
     * (v68、loop_plan の頭と同じ割り切り) */
    if (assigned > 0 && !func_has_goto[f]) {
        int mark = xform_nmods;
        plan_f = f;
        plan_assigned = assigned;
        plan_survey = 1;
        survey_need = 0;
        for (int b = 0; b < 160; b++)
            evict_hot_bits[b] = 0;
        scan_mark_hot = 1;
        loop_plan_visit(func_body[f], 0, 0);
        scan_mark_hot = 0;
        plan_survey = 0;
        if (survey_need > 0) {
            int want = survey_need;
            if (want > 2)
                want = 2;
            int evicted = 0;
            while (evicted < want) {
                int best = -1;
                for (v = 0; v < nvar; v++) {
                    if (var_owner[v] != f ||
                        var_reg[v] == 0)
                        continue;
                    /* 帰納変数は外さない (ループの
                     * 中で毎周触るので、メモリへ
                     * 落とす損がポインタの得を
                     * 食い潰す) */
                    int is_ind = 0;
                    for (int e = mark;
                         e < xform_nmods; e++) {
                        if (xform_mod_var[e] == v)
                            is_ind = 1;
                    }
                    if (is_ind)
                        continue;
                    /* ループの中で参照される変数も
                     * 外さない (v59 の実測の教訓:
                     * 静的な参照回数が少なくても、
                     * 参照がループの中にあれば動的な
                     * 交通が多く、メモリへ落とす損が
                     * ポインタの得を食い潰す。
                     * doc/reg-tradeoff.md の実測節) */
                    if (evict_is_hot(v))
                        continue;
                    if (best < 0 ||
                        var_refcount[v] <
                            var_refcount[best] ||
                        (var_refcount[v] ==
                             var_refcount[best] &&
                         var_reg[v] > var_reg[best]))
                        best = v;
                }
                if (best < 0)
                    break;
                var_reg[best] = 0;
                evicted = evicted + 1;
            }
            if (evicted > 0) {
                /* 席を詰め直す: 序文・終文は
                 * saved_reg_no(0..本数-1) を連続で
                 * 退避する決まりなので、穴を残せない。
                 * レジスタ番号の大小は割り付け順と
                 * 一致する (s1=9、s2..s11=18..27) ので、
                 * 番号の小さい順に詰めれば順序が保てる */
                int slot = 0;
                for (int s2 = 0; s2 < assigned; s2++) {
                    for (v = 0; v < nvar; v++) {
                        if (var_owner[v] == f &&
                            var_reg[v] ==
                                saved_reg_no(s2)) {
                            var_reg[v] =
                                saved_reg_no(slot);
                            slot = slot + 1;
                        }
                    }
                }
                assigned = slot;
                func_saved_regs[f] =
                    assigned > 11 ? 11 : assigned;
            }
        }
    }
    /* ループ最適化 (v57): 歩くポインタの計画。
     * 退避本数が増えることがある */
    loop_plan(f, assigned);
    /* FP レジスタ割り付け (float最適化段2): 整数とは別枠で
     * callee-saved FP レジスタ fs0..fs7 (最大 8 本、RISC-V psABI §2.1 /
     * Arm64 AAPCS64 §6.1.2 d8..d15) を参照重みの大きい順に割り当てる */
    {
        int fassigned = 0;
        while (fassigned < 8) {
            int best = -1;
            for (v = 0; v < nvar; v++) {
                if (!freg_eligible(v, f) || var_freg[v] != 0)
                    continue;
                if (best < 0 ||
                    var_refcount[v] > var_refcount[best])
                    best = v;
            }
            if (best < 0)
                break;
            var_freg[best] = saved_freg_no(fassigned);
            fassigned = fassigned + 1;
        }
        func_saved_fregs[f] = fassigned;
    }
}
