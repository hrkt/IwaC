#include "iwac.h"

/* ================================================================
 * 03b-genfp.c -- 浮動小数点 (float / double) のコード生成
 *
 * 参照仕様 (doc/clean-room.md 準拠):
 *   - RISC-V Unprivileged ISA v20191213 §11 (F 拡張) / §12 (D 拡張、§12.2 NaN-boxing)
 *   - RISC-V ELF psABI Specification §2.1 (Calling Convention: caller-saved ft0..ft7)
 *   - ARMv8-A Architecture Reference Manual (C6.2 / C7.2 Scalar FP Load/Store・演算)
 *   - AAPCS64 §6.1.2 (SIMD and Floating-Point registers: caller-saved v0..v7)
 *   - ISO C17 (WG14 N2176) §6.3.1.8 (通常算術変換)
 *
 * float (4 + 64) と double (8 + 64) の値を作る・変換する・
 * 演算する命令列を出す部分。案B (完全単精度 FLT_EVAL_METHOD=0):
 * float は単精度命令 (flw/fsw/fadd.s/feq.s/fmv.w.x 等)、
 * double は倍精度命令 (fld/fsd/fadd.d/feq.d/fmv.d.x 等) を使う。
 * 設計は doc/float.md・doc/handoff/2026-12-27-float-stage2-plan.md・
 * doc/handoff/2026-12-29-float-optimization.md。
 * ================================================================ */

static int et_is_f32(int et) {
    return (et & 64) != 0 && (et & 15) == 4;
}

/* 64ビットのビットパターンをレジスタに作る (v46) */
void emit_load_i64(int reg, long v) {
    long hi = (v >> 32) & 0xFFFFFFFFL;
    long lo = v & 0xFFFFFFFFL;
    if (hi == 0) {
        gen_load_u32(reg, (int)lo);
        return;
    }
    gen_load_u32(reg, (int)hi);
    if (lo == 0) {
        asm_push(OP_SLLI, reg, reg, 0, 32);
        return;
    }
    asm_push(OP_SLLI, reg, reg, 0, 11);
    asm_push(OP_ADDI, reg, reg, 0, (int)((lo >> 21) & 0x7FF));
    asm_push(OP_SLLI, reg, reg, 0, 11);
    asm_push(OP_ADDI, reg, reg, 0, (int)((lo >> 10) & 0x7FF));
    asm_push(OP_SLLI, reg, reg, 0, 10);
    asm_push(OP_ADDI, reg, reg, 0, (int)(lo & 0x3FF));
}

/* 整数レジスタのビットパターンを浮動小数点レジスタへ移す
 * (float は fmv.w.x で RISC-V §12.2 NaN-boxing も自動成立) */
void emit_fmv_from_x(int freg, int greg, int et) {
    asm_push(et_is_f32(et) ? OP_FMV_W_X : OP_FMV_D_X,
             freg, greg, 0, 0);
}

/* 浮動小数点レジスタのビットパターンを整数レジスタへ移す */
void emit_fmv_to_x(int greg, int freg, int et) {
    asm_push(et_is_f32(et) ? OP_FMV_X_W : OP_FMV_X_D,
             greg, freg, 0, 0);
}

/* メモリから float / double を浮動小数点レジスタへ読む */
void emit_fload(int freg, int base, int off, int et) {
    asm_push(et_is_f32(et) ? OP_FLW : OP_FLD,
             freg, base, 0, off);
}

/* 浮動小数点レジスタからメモリへ float / double を書く */
void emit_fstore(int base, int freg, int off, int et) {
    asm_push(et_is_f32(et) ? OP_FSW : OP_FSD,
             0, base, freg, off);
}

/* FP スカラー変数 v へ freg (型 et) を書き込む (レジスタ割り付け対応) */
void gen_store_fp_var(int v, int freg, int et) {
    if (var_owner[v] >= 0 && var_freg[v] != 0) {
        if (var_freg[v] != freg)
            asm_push(et_is_f32(et) ? OP_FMV_S : OP_FMV_D,
                     var_freg[v], freg, freg, 0);
        return;
    }
    if (var_owner[v] >= 0) {
        int off = var_frame_off(v);
        if (off >= -2048 && off <= 2047) {
            emit_fstore(REG_FP, freg, off, et);
            return;
        }
    }
    gen_var_addr(REG_T2, v);
    emit_fstore(REG_T2, freg, 0, et);
}

/* FP スカラー変数 v から freg (型 et) へ読む (レジスタ割り付け対応) */
void gen_load_fp_var(int freg, int v, int et) {
    if (var_owner[v] >= 0 && var_freg[v] != 0) {
        if (var_freg[v] != freg)
            asm_push(et_is_f32(et) ? OP_FMV_S : OP_FMV_D,
                     freg, var_freg[v], var_freg[v], 0);
        return;
    }
    if (var_owner[v] < 0) {
        gen_load_addr_sym(REG_T1, RLOC_VAR, v);
        emit_fload(freg, REG_T1, 0, et);
        return;
    }
    int off = var_frame_off(v);
    if (off >= -2048 && off <= 2047) {
        emit_fload(freg, REG_FP, off, et);
    } else {
        gen_var_addr(REG_T1, v);
        emit_fload(freg, REG_T1, 0, et);
    }
}

/* 整数レジスタ greg (src_et) を浮動小数点 (dst_et) へ変換 */
void emit_cvt_fp(int freg, int greg, int src_et, int dst_et) {
    if (et_is_f32(dst_et)) {
        asm_push((src_et & 16) ? OP_FCVT_S_LU : OP_FCVT_S_L,
                 freg, greg, 0, 0);
    } else {
        asm_push((src_et & 16) ? OP_FCVT_D_LU : OP_FCVT_D_L,
                 freg, greg, 0, 0);
    }
}

/* 指定 FP レジスタ freg 上での float ↔ double 変換 */
void emit_cvt_fp_to_fp_r(int freg, int dst_et, int src_et) {
    int d32 = et_is_f32(dst_et);
    int s32 = et_is_f32(src_et);
    if (d32 && !s32)
        asm_push(OP_FCVT_S_D, freg, freg, 0, 0);
    else if (!d32 && s32)
        asm_push(OP_FCVT_D_S, freg, freg, 0, 0);
}

/* ft0 の float ↔ double 変換 */
void emit_cvt_fp_to_fp(int dst_et, int src_et) {
    emit_cvt_fp_to_fp_r(REG_FT0, dst_et, src_et);
}

/* 既存互換ラッパ: 整数 → double */
void emit_cvt_d(int freg, int greg, int src_et) {
    emit_cvt_fp(freg, greg, src_et, 8 + 64);
}

/* ft0 の float / double を整数 (dst_et) へ切り捨て変換して t1 へ */
void emit_cvt_int(int dst_et, int src_et) {
    if (et_is_f32(src_et)) {
        asm_push((dst_et & 16) ? OP_FCVT_LU_S : OP_FCVT_L_S,
                 REG_T1, REG_FT0, 0, 0);
    } else {
        asm_push((dst_et & 16) ? OP_FCVT_LU_D : OP_FCVT_L_D,
                 REG_T1, REG_FT0, 0, 0);
    }
}

/* 既存互換ラッパ: double → 整数 */
void emit_cvt_l(int dst_et) {
    emit_cvt_int(dst_et, 8 + 64);
}

/* ft0 の float / double を「0 でないか」の整数 0/1 (t1) に直す */
void emit_fp_bool(int et) {
    if (et_is_f32(et)) {
        asm_push(OP_FMV_W_X, REG_FT1, REG_ZERO, 0, 0);
        asm_push(OP_FEQ_S, REG_T1, REG_FT0, REG_FT1, 0);
    } else {
        asm_push(OP_FMV_D_X, REG_FT1, REG_ZERO, 0, 0);
        asm_push(OP_FEQ_D, REG_T1, REG_FT0, REG_FT1, 0);
    }
    asm_push(OP_XORI, REG_T1, REG_T1, 0, 1);
}

/* 浮動小数点の葉を、整数レジスタを経由せず直接 freg へ読む (段1)。
 * リテラル (+0.0 は x0 から 1 命令) 以外は直接 flw / fld を出す */
void gen_load_fp_leaf(int freg, int leaf) {
    int k = node_kind[leaf];
    int et = node_etype[leaf];
    if (k == NODE_NUMFP) {
        long bits = fp_bits[node_val[leaf]];
        if (bits == 0) {
            /* IEEE 754-2019 §3.4: +0.0 は全ビット 0 (-0.0 は符号ビット 1 のため除外) */
            emit_fmv_from_x(freg, REG_ZERO, et);
        } else {
            emit_load_i64(REG_T1, bits);
            emit_fmv_from_x(freg, REG_T1, et);
        }
        return;
    }
    if (k == NODE_VAR) {
        int v = node_val[leaf];
        if (var_owner[v] >= 0 && var_freg[v] != 0) {
            /* FP レジスタ割り付け変数 (段2): メモリへ出ず fs* から読む */
            if (var_freg[v] != freg)
                asm_push(et_is_f32(et) ? OP_FMV_S : OP_FMV_D,
                         freg, var_freg[v], var_freg[v], 0);
            return;
        }
        if (var_owner[v] < 0) {
            gen_load_addr_sym(REG_T1, RLOC_VAR, v);
            emit_fload(freg, REG_T1, 0, et);
            return;
        }
        int off = var_frame_off(v);
        if (off >= -2048 && off <= 2047) {
            emit_fload(freg, REG_FP, off, et);
        } else {
            gen_var_addr(REG_T1, v);
            emit_fload(freg, REG_T1, 0, et);
        }
        return;
    }
    if (k == NODE_DEREF) {
        int operand = node_lhs[leaf];
        int ok = node_kind[operand];
        if (ok == NODE_VAR)
            gen_load_var(REG_T1, node_val[operand]);
        else if (ok == NODE_NUM)
            gen_load_addr_sym(REG_T1, 0, node_val[operand]);
        else if (ok == NODE_ARRAY)
            gen_load_arr_base(REG_T1, node_val[operand]);
        else
            gen_load_addr_sym(REG_T1, RLOC_STR, node_val[operand]);
        emit_fload(freg, REG_T1, 0, deref_etype(operand));
        return;
    }
    /* フォールバック (想定外の葉) */
    gen_load_leaf(REG_T1, leaf);
    emit_fmv_from_x(freg, REG_T1, et);
}

/* FP 式の評価中、整数側の部分式 (配列添字など) が FP レジスタ
 * f0..f7 を破壊しうるかどうかを保守的に判定する (自前判断)。
 * 呼び出し・副作用・FP 演算/キャストを含むなら 1 (危険) */
static int fp_int_clobbers_fp(int node) {
    if (node <= 0)
        return 0;
    if (node_etype[node] & 64)
        return 1;
    int k = node_kind[node];
    if (k == NODE_NUM || k == NODE_VAR || k == NODE_STR ||
        k == NODE_ARRAY || k == NODE_FADDR ||
        k == NODE_GOTO || k == NODE_LABEL)
        return 0;
    if (k == NODE_NUMFP || k == NODE_CALL || k == NODE_ICALL ||
        k == NODE_SYSCALL3 || k == NODE_PUTC ||
        k == NODE_VA_START || k == NODE_VA_ARG || k == NODE_VA_END ||
        k == NODE_ASSIGN || k == NODE_CASSIGN ||
        k == NODE_STORE || k == NODE_INDEX_STORE ||
        k == NODE_ELEM_STORE || k == NODE_COMMA ||
        k == NODE_COND || k == NODE_ARR_INIT)
        return 1;
    if (k == NODE_CAST)
        return fp_int_clobbers_fp(node_lhs[node]);
    if (k == NODE_MEMBER || k == NODE_DEREF || k == NODE_NEG ||
        k == NODE_NOT || k == NODE_BITNOT || k == NODE_ADDR ||
        k == NODE_PREINC || k == NODE_POSTINC ||
        k == NODE_PREDEC || k == NODE_POSTDEC ||
        k == NODE_EPRE || k == NODE_EPOST)
        return fp_int_clobbers_fp(node_lhs[node]);
    if (k == NODE_INDEX || k == NODE_PINDEX || k == NODE_ROWADDR)
        return fp_int_clobbers_fp(node_rhs[node]);
    if (fp_int_clobbers_fp(node_lhs[node]))
        return 1;
    return fp_int_clobbers_fp(node_rhs[node]);
}

/* 純粋 FP 部分木をスタック退避なしで評価するのに必要な
 * スクラッチ FP レジスタ本数 (f0..f7、最大 8 本、自前判断)。
 * 呼び出し・副作用・条件式・FP 添字等を含む場合は 99 を返し、
 * スタック退避フォールバックへ落とす */
static int fp_reg_need(int node) {
    if (node <= 0)
        return 99;
    if (!(node_etype[node] & 64))
        return fp_int_clobbers_fp(node) ? 99 : 1;
    if (is_leaf(node))
        return 1;
    int k = node_kind[node];
    if (k == NODE_DEREF)
        return fp_int_clobbers_fp(node_lhs[node]) ? 99 : 1;
    if (k == NODE_INDEX || k == NODE_PINDEX)
        return fp_int_clobbers_fp(node_rhs[node]) ? 99 : 1;
    if (k == NODE_INDEX2 || k == NODE_MELEM) {
        if (fp_int_clobbers_fp(node_lhs[node]) ||
            fp_int_clobbers_fp(node_rhs[node]))
            return 99;
        return 1;
    }
    if (k == NODE_MEMBER)
        return fp_int_clobbers_fp(node_lhs[node]) ? 99 : 1;
    if (k == NODE_NEG)
        return fp_reg_need(node_lhs[node]);
    if (k == NODE_CAST) {
        if (node_etype[node_lhs[node]] & 64)
            return fp_reg_need(node_lhs[node]);
        return fp_int_clobbers_fp(node_lhs[node]) ? 99 : 1;
    }
    if (k == NODE_ADD || k == NODE_SUB ||
        k == NODE_MUL || k == NODE_DIV) {
        int nl = fp_reg_need(node_lhs[node]);
        int nr = fp_reg_need(node_rhs[node]);
        if (nl >= 99 || nr >= 99)
            return 99;
        int need = nl > (nr + 1) ? nl : (nr + 1);
        return need > 99 ? 99 : need;
    }
    return 99;
}

/* 現在保持中のスクラッチ FP レジスタの先頭番号 (0..7)。
 * f0 .. f(freg_top-1) は上位の式が保持中で破壊禁止、
 * f(freg_top) .. f7 が自由なスクラッチ枠 (RISC-V psABI §2.1 /
 * AAPCS64 §6.1.2 共通で caller-saved) */
static int freg_top;

/* gen_elem_addr の直後で、歩くポインタ等が出した
 * `addi t2, base, off` (AUIPC+ADDI ペアでない純粋な加算) を
 * flw / fld の即値オフセットへ畳み込む (段2、自前判断) */
static void emit_fload_from_elem(int dst, int et) {
    if (nasm >= 2 && asm_op[nasm - 1] == OP_ADDI &&
        asm_rd[nasm - 1] == REG_T2 &&
        asm_rs1[nasm - 1] != REG_T2 &&
        asm_op[nasm - 2] != OP_AUIPC &&
        asm_imm[nasm - 1] >= -2048 && asm_imm[nasm - 1] <= 2047) {
        int base = asm_rs1[nasm - 1];
        int off = asm_imm[nasm - 1];
        nasm = nasm - 1;
        emit_fload(dst, base, off, et);
        return;
    }
    emit_fload(dst, REG_T2, 0, et);
}

/* node が型 want_et と一致する FP レジスタ割り付け変数なら
 * そのレジスタ番号 (fs0..fs7) を返す (違えば 0) */
static int fp_var_reg(int node, int want_et) {
    if (node_kind[node] != NODE_VAR)
        return 0;
    int v = node_val[node];
    if (var_owner[v] < 0 || var_freg[v] == 0)
        return 0;
    if (var_value_etype(v) != want_et)
        return 0;
    return var_freg[v];
}

/* 積和融合 (FMA) の対象になる同精度乗算ノードか判定 (ISO C17 §6.5 ¶8、自前判断) */
static int fp_is_mul_same(int n, int cet) {
    if (node_kind[n] != NODE_MUL || node_etype[n] != cet)
        return 0;
    if (fp_operand_is_ptr(node_lhs[n]) || fp_operand_is_ptr(node_rhs[n]))
        return 0;
    return 1;
}

/* FMA 3 入力 (a, b, c) を評価して fma_op dst, a, b, c (rs3=imm) を出す。
 * 参照仕様: RISC-V Unprivileged ISA v20191213 §11.6 / §12.5、ARMv8-A ARM C7.2。
 * 戻り値: 1 = FMA 生成成功、0 = 枠不足/副作用で非適用、-1 = 生成エラー */
static int try_emit_fp_fma(int fma_op, int a, int b, int c, int cet, int dst) {
    if (subtree_has_sidefx(a) || subtree_has_sidefx(b) ||
        subtree_has_sidefx(c))
        return 0;
    int afr = fp_var_reg(a, cet);
    int bfr = fp_var_reg(b, cet);
    int cfr = fp_var_reg(c, cet);
    int aneed = afr ? 0 : fp_reg_need(a);
    int bneed = bfr ? 0 : fp_reg_need(b);
    int cneed = cfr ? 0 : fp_reg_need(c);
    if (aneed >= 99 || bneed >= 99 || cneed >= 99)
        return 0;
    int top = freg_top;
    int creg = cfr;
    if (creg == 0) {
        if (top > 7 || cneed > (8 - top))
            return 0;
        creg = top;
        top++;
    }
    int areg = afr;
    if (areg == 0) {
        if (top > 7 || aneed > (8 - top))
            return 0;
        areg = top;
        top++;
    }
    int breg = bfr;
    if (breg == 0) {
        if (top > 7 || bneed > (8 - top))
            return 0;
        breg = top;
    }
    int saved_top = freg_top;
    if (cfr == 0) {
        if (!gen_fp_value_as_dst(c, cet, creg))
            return -1;
        freg_top = creg + 1;
    }
    if (afr == 0) {
        if (!gen_fp_value_as_dst(a, cet, areg)) {
            freg_top = saved_top;
            return -1;
        }
        freg_top = areg + 1;
    }
    if (bfr == 0) {
        if (!gen_fp_value_as_dst(b, cet, breg)) {
            freg_top = saved_top;
            return -1;
        }
    }
    freg_top = saved_top;
    asm_push(fma_op, dst, areg, breg, creg);
    return 1;
}

static int try_gen_fp_fma_addsub(int k, int lhs, int rhs, int cet, int dst) {
    int f32 = et_is_f32(cet);
    if (k == NODE_ADD) {
        if (fp_is_mul_same(rhs, cet))
            return try_emit_fp_fma(f32 ? OP_FMADD_S : OP_FMADD_D,
                                   node_lhs[rhs], node_rhs[rhs], lhs, cet, dst);
        if (fp_is_mul_same(lhs, cet))
            return try_emit_fp_fma(f32 ? OP_FMADD_S : OP_FMADD_D,
                                   node_lhs[lhs], node_rhs[lhs], rhs, cet, dst);
        if (node_kind[rhs] == NODE_NEG &&
            fp_is_mul_same(node_lhs[rhs], cet)) {
            int m = node_lhs[rhs];
            return try_emit_fp_fma(f32 ? OP_FNMSUB_S : OP_FNMSUB_D,
                                   node_lhs[m], node_rhs[m], lhs, cet, dst);
        }
        if (node_kind[lhs] == NODE_NEG &&
            fp_is_mul_same(node_lhs[lhs], cet)) {
            int m = node_lhs[lhs];
            return try_emit_fp_fma(f32 ? OP_FNMSUB_S : OP_FNMSUB_D,
                                   node_lhs[m], node_rhs[m], rhs, cet, dst);
        }
        return 0;
    }
    if (k == NODE_SUB) {
        if (fp_is_mul_same(rhs, cet)) {
            if (node_kind[lhs] == NODE_NEG &&
                node_etype[node_lhs[lhs]] == cet &&
                !fp_operand_is_ptr(node_lhs[lhs]))
                return try_emit_fp_fma(f32 ? OP_FNMADD_S : OP_FNMADD_D,
                                       node_lhs[rhs], node_rhs[rhs],
                                       node_lhs[lhs], cet, dst);
            return try_emit_fp_fma(f32 ? OP_FNMSUB_S : OP_FNMSUB_D,
                                   node_lhs[rhs], node_rhs[rhs], lhs, cet, dst);
        }
        if (fp_is_mul_same(lhs, cet))
            return try_emit_fp_fma(f32 ? OP_FMSUB_S : OP_FMSUB_D,
                                   node_lhs[lhs], node_rhs[lhs], rhs, cet, dst);
        if (node_kind[lhs] == NODE_NEG &&
            fp_is_mul_same(node_lhs[lhs], cet)) {
            int m = node_lhs[lhs];
            return try_emit_fp_fma(f32 ? OP_FNMADD_S : OP_FNMADD_D,
                                   node_lhs[m], node_rhs[m], rhs, cet, dst);
        }
        return 0;
    }
    return 0;
}

/* FP 型 (node_etype[node] & 64) の式を指定 FP レジスタ dst へ
 * 直接生成する (行き先指定、段1)。f0..f(freg_top-1) は壊さない */
int gen_fp_expr_dst(int node, int dst) {
    int k = node_kind[node];
    int et = node_etype[node];
    if (is_leaf(node)) {
        gen_load_fp_leaf(dst, node);
        return 1;
    }
    if (k == NODE_DEREF) {
        if (!gen_expr(node_lhs[node]))
            return 0;
        emit_fload(dst, REG_T1, 0, deref_etype(node_lhs[node]));
        return 1;
    }
    if (k == NODE_INDEX || k == NODE_INDEX2 || k == NODE_PINDEX ||
        k == NODE_MEMBER || k == NODE_MELEM) {
        if (!gen_elem_addr(node))
            return 0;
        emit_fload_from_elem(dst, elem_etype(node));
        return 1;
    }
    if (k == NODE_NEG) {
        int inner = node_lhs[node];
        int ik = node_kind[inner];
        if ((ik == NODE_ADD || ik == NODE_SUB) && node_etype[inner] == et) {
            int il = node_lhs[inner];
            int ir = node_rhs[inner];
            if (!fp_operand_is_ptr(il) && !fp_operand_is_ptr(ir)) {
                int f32 = et_is_f32(et);
                int r = 0;
                if (ik == NODE_ADD) {
                    if (fp_is_mul_same(ir, et))
                        r = try_emit_fp_fma(f32 ? OP_FNMADD_S : OP_FNMADD_D,
                                            node_lhs[ir], node_rhs[ir], il, et, dst);
                    else if (fp_is_mul_same(il, et))
                        r = try_emit_fp_fma(f32 ? OP_FNMADD_S : OP_FNMADD_D,
                                            node_lhs[il], node_rhs[il], ir, et, dst);
                } else {
                    if (fp_is_mul_same(ir, et))
                        r = try_emit_fp_fma(f32 ? OP_FMSUB_S : OP_FMSUB_D,
                                            node_lhs[ir], node_rhs[ir], il, et, dst);
                    else if (fp_is_mul_same(il, et))
                        r = try_emit_fp_fma(f32 ? OP_FNMSUB_S : OP_FNMSUB_D,
                                            node_lhs[il], node_rhs[il], ir, et, dst);
                }
                if (r < 0)
                    return 0;
                if (r > 0)
                    return 1;
            }
        }
        if (!gen_fp_expr_dst(inner, dst))
            return 0;
        asm_push(et_is_f32(et) ? OP_FNEG_S : OP_FNEG_D,
                 dst, dst, dst, 0);
        return 1;
    }
    if (k == NODE_CAST) {
        int src = node_etype[node_lhs[node]];
        if (src & 64) {
            if (!gen_fp_expr_dst(node_lhs[node], dst))
                return 0;
            emit_cvt_fp_to_fp_r(dst, et, src);
            return 1;
        }
        if (is_leaf(node_lhs[node]))
            gen_load_leaf(REG_T1, node_lhs[node]);
        else if (!gen_expr(node_lhs[node]))
            return 0;
        emit_cvt_fp(dst, REG_T1, src, et);
        return 1;
    }
    if (k == NODE_ADD || k == NODE_SUB ||
        k == NODE_MUL || k == NODE_DIV)
        return gen_fp_binop_dst(node, dst);
    /* 呼び出し・三項演算子・代入式等のフォールバック (freg_top == 0 のみ到達) */
    if (!gen_expr(node))
        return 0;
    if (dst != REG_FT0)
        asm_push(et_is_f32(et) ? OP_FMV_S : OP_FMV_D,
                 dst, REG_FT0, REG_FT0, 0);
    return 1;
}

/* 式を受け側の FP 型タグ dst_et に変換しつつ指定 FP レジスタ dst へ生成 */
int gen_fp_value_as_dst(int node, int dst_et, int dst) {
    int src = node_etype[node];
    if (src & 64) {
        if (!gen_fp_expr_dst(node, dst))
            return 0;
        emit_cvt_fp_to_fp_r(dst, dst_et, src);
        return 1;
    }
    if (is_leaf(node))
        gen_load_leaf(REG_T1, node);
    else if (!gen_expr(node))
        return 0;
    emit_cvt_fp(dst, REG_T1, src, dst_et);
    return 1;
}

/* 式を受け側の型タグに合わせて生成する:
 * 受け側が float / double なら値は ft0 へ、整数なら t1 へ。
 * 型や精度が跨ぐときは fcvt で変換する (C17 §6.3.1.8) */
int gen_value_as(int node, int dst) {
    int src = node_etype[node];
    if (dst & 64)
        return gen_fp_value_as_dst(node, dst, REG_FT0);
    if (src & 64) {
        if (!gen_expr(node))
            return 0;
        emit_cvt_int(dst, src);
        emit_canon(dst);
        return 1;
    }
    return gen_expr(node);
}

/* 式の値がポインタや住所か (v46) */
int fp_operand_is_ptr(int node) {
    int k = node_kind[node];
    if (k == NODE_STR || k == NODE_ARRAY || k == NODE_ADDR ||
        k == NODE_FADDR || k == NODE_ROWADDR)
        return 1;
    if (k == NODE_VAR)
        return var_plevel[node_val[node]] > 0 ||
               var_fsig[node_val[node]] != 0;
    if (k == NODE_MEMBER || k == NODE_MELEM)
        return smem_plevel[node_val[node]] > 0 ||
               smem_fsig[node_val[node]] != 0;
    if (k == NODE_INDEX || k == NODE_INDEX2)
        return arr_plevel[node_val[node]] > 0 ||
               arr_fsig[node_val[node]] != 0;
    return 0;
}

static int emit_fp_binop_inst(int k, int f32, int dst, int lreg, int rreg) {
    if (k == NODE_ADD)
        asm_push(f32 ? OP_FADD_S : OP_FADD_D, dst, lreg, rreg, 0);
    else if (k == NODE_SUB)
        asm_push(f32 ? OP_FSUB_S : OP_FSUB_D, dst, lreg, rreg, 0);
    else if (k == NODE_MUL)
        asm_push(f32 ? OP_FMUL_S : OP_FMUL_D, dst, lreg, rreg, 0);
    else if (k == NODE_DIV)
        asm_push(f32 ? OP_FDIV_S : OP_FDIV_D, dst, lreg, rreg, 0);
    else if (k == NODE_EQ)
        asm_push(f32 ? OP_FEQ_S : OP_FEQ_D, REG_T1, lreg, rreg, 0);
    else if (k == NODE_NE) {
        asm_push(f32 ? OP_FEQ_S : OP_FEQ_D, REG_T1, lreg, rreg, 0);
        asm_push(OP_XORI, REG_T1, REG_T1, 0, 1);
    }
    else if (k == NODE_LT)
        asm_push(f32 ? OP_FLT_S : OP_FLT_D, REG_T1, lreg, rreg, 0);
    else if (k == NODE_GT)
        asm_push(f32 ? OP_FLT_S : OP_FLT_D, REG_T1, rreg, lreg, 0);
    else if (k == NODE_LE)
        asm_push(f32 ? OP_FLE_S : OP_FLE_D, REG_T1, lreg, rreg, 0);
    else if (k == NODE_GE)
        asm_push(f32 ? OP_FLE_S : OP_FLE_D, REG_T1, rreg, lreg, 0);
    else {
        errmsg = "内部エラー: 浮動小数点にできない演算です";
        return 0;
    }
    return 1;
}

/* 浮動小数点の二項演算を指定行き先 dst へ生成する (段1)。
 * 共通型 (C17 §6.3.1.8: double 優先、無ければ float) の精度で計算し、
 * 右辺が純粋部分木でスクラッチ FP 枠 (f0..f7) に収まるときは
 * スタック退避を一切出さずレジスタ間で完結させる */
int gen_fp_binop_dst(int node, int dst) {
    int k = node_kind[node];
    if (k == NODE_MOD || k == NODE_AND || k == NODE_OR ||
        k == NODE_XOR || k == NODE_SHL || k == NODE_SHR) {
        errmsg = "浮動小数点に % やビット演算・シフトは使えません";
        return 0;
    }
    int lhs = node_lhs[node];
    int rhs = node_rhs[node];
    if (fp_operand_is_ptr(lhs) || fp_operand_is_ptr(rhs)) {
        errmsg = "浮動小数点の演算にポインタや住所は使えません";
        return 0;
    }
    int cet = common_etype(node_etype[lhs], node_etype[rhs]);
    int f32 = et_is_f32(cet);
    if (k == NODE_ADD || k == NODE_SUB) {
        int fr = try_gen_fp_fma_addsub(k, lhs, rhs, cet, dst);
        if (fr < 0)
            return 0;
        if (fr > 0)
            return 1;
    }
    /* FP レジスタ割り付け変数の直接オペランド化 (段2):
     * callee-saved fs* をそのまま rs1/rs2 に使い、fmv/スタック退避を省く */
    int lfr = fp_var_reg(lhs, cet);
    int rfr = fp_var_reg(rhs, cet);
    if (lfr != 0 && rfr != 0)
        return emit_fp_binop_inst(k, f32, dst, lfr, rfr);
    if (lfr != 0 && !subtree_has_sidefx(rhs)) {
        int rreg = freg_top;
        if (!gen_fp_value_as_dst(rhs, cet, rreg))
            return 0;
        return emit_fp_binop_inst(k, f32, dst, lfr, rreg);
    }
    if (rfr != 0 && !subtree_has_sidefx(lhs)) {
        int lreg = freg_top;
        if (!gen_fp_value_as_dst(lhs, cet, lreg))
            return 0;
        return emit_fp_binop_inst(k, f32, dst, lreg, rfr);
    }
    int lreg = freg_top;
    if (!gen_fp_value_as_dst(lhs, cet, lreg))
        return 0;
    int rneed = fp_reg_need(rhs);
    if (freg_top + 1 <= 7 && rneed <= (7 - freg_top)) {
        int rreg = freg_top + 1;
        freg_top++;
        int ok = gen_fp_value_as_dst(rhs, cet, rreg);
        freg_top--;
        if (!ok)
            return 0;
        return emit_fp_binop_inst(k, f32, dst, lreg, rreg);
    }
    /* スタック退避フォールバック (呼び出しあり・副作用あり・深さ > 7) */
    asm_push(OP_ADDI, REG_SP, REG_SP, 0, -16);
    emit_fstore(REG_SP, lreg, 0, cet);
    int saved_top = freg_top;
    freg_top = 0;
    int ok = gen_value_as(rhs, cet);
    freg_top = saved_top;
    if (!ok)
        return 0;
    asm_push(f32 ? OP_FMV_S : OP_FMV_D, REG_FT1, REG_FT0, REG_FT0, 0);
    emit_fload(REG_FT0, REG_SP, 0, cet);
    asm_push(OP_ADDI, REG_SP, REG_SP, 0, 16);
    return emit_fp_binop_inst(k, f32, dst, REG_FT0, REG_FT1);
}

/* 従来入口: 結果を ft0 (比較は t1) へ生成 */
int gen_fp_binop(int node) {
    return gen_fp_binop_dst(node, REG_FT0);
}
