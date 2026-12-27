#include "iwac.h"

/* ================================================================
 * 03b-genfp.c -- 浮動小数点 (float / double) のコード生成
 *
 * float (4 + 64) と double (8 + 64) の値を作る・変換する・
 * 演算する命令列を出す部分。案B (完全単精度 FLT_EVAL_METHOD=0):
 * float は単精度命令 (flw/fsw/fadd.s/feq.s/fmv.w.x 等)、
 * double は倍精度命令 (fld/fsd/fadd.d/feq.d/fmv.d.x 等) を使う。
 * 設計は doc/float.md および doc/handoff/2026-12-27-float-stage2-plan.md。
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
 * (float は fmv.w.x で RISC-V NaN-boxing も自動成立) */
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

/* ft0 の float ↔ double 変換 */
void emit_cvt_fp_to_fp(int dst_et, int src_et) {
    int d32 = et_is_f32(dst_et);
    int s32 = et_is_f32(src_et);
    if (d32 && !s32)
        asm_push(OP_FCVT_S_D, REG_FT0, REG_FT0, 0, 0);
    else if (!d32 && s32)
        asm_push(OP_FCVT_D_S, REG_FT0, REG_FT0, 0, 0);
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

/* 式を受け側の型タグに合わせて生成する:
 * 受け側が float / double なら値は ft0 へ、整数なら t1 へ。
 * 型や精度が跨ぐときは fcvt で変換する */
int gen_value_as(int node, int dst) {
    int src = node_etype[node];
    if (dst & 64) {
        if (src & 64) {
            if (!gen_expr(node))
                return 0;
            emit_cvt_fp_to_fp(dst, src);
            return 1;
        }
        if (!gen_expr(node))
            return 0;
        emit_cvt_fp(REG_FT0, REG_T1, src, dst);
        return 1;
    }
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

/* 浮動小数点の二項演算の生成:
 * 共通型 (double があれば double、無ければ float) の精度で
 * 単精度または倍精度の命令を出す */
int gen_fp_binop(int node) {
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
    if (!gen_value_as(lhs, cet))
        return 0;
    if (is_leaf(rhs)) {
        gen_load_leaf(REG_T2, rhs);
        int ret = node_etype[rhs];
        if (ret & 64) {
            emit_fmv_from_x(REG_FT1, REG_T2, ret);
            if (!f32 && et_is_f32(ret))
                asm_push(OP_FCVT_D_S, REG_FT1, REG_FT1, 0, 0);
            else if (f32 && !et_is_f32(ret))
                asm_push(OP_FCVT_S_D, REG_FT1, REG_FT1, 0, 0);
        } else {
            emit_cvt_fp(REG_FT1, REG_T2, ret, cet);
        }
    } else {
        asm_push(OP_ADDI, REG_SP, REG_SP, 0, -16);
        emit_fstore(REG_SP, REG_FT0, 0, cet);
        if (!gen_value_as(rhs, cet))
            return 0;
        asm_push(f32 ? OP_FMV_S : OP_FMV_D,
                 REG_FT1, REG_FT0, REG_FT0, 0);
        emit_fload(REG_FT0, REG_SP, 0, cet);
        asm_push(OP_ADDI, REG_SP, REG_SP, 0, 16);
    }
    if (k == NODE_ADD)
        asm_push(f32 ? OP_FADD_S : OP_FADD_D, REG_FT0, REG_FT0, REG_FT1, 0);
    else if (k == NODE_SUB)
        asm_push(f32 ? OP_FSUB_S : OP_FSUB_D, REG_FT0, REG_FT0, REG_FT1, 0);
    else if (k == NODE_MUL)
        asm_push(f32 ? OP_FMUL_S : OP_FMUL_D, REG_FT0, REG_FT0, REG_FT1, 0);
    else if (k == NODE_DIV)
        asm_push(f32 ? OP_FDIV_S : OP_FDIV_D, REG_FT0, REG_FT0, REG_FT1, 0);
    else if (k == NODE_EQ)
        asm_push(f32 ? OP_FEQ_S : OP_FEQ_D, REG_T1, REG_FT0, REG_FT1, 0);
    else if (k == NODE_NE) {
        asm_push(f32 ? OP_FEQ_S : OP_FEQ_D, REG_T1, REG_FT0, REG_FT1, 0);
        asm_push(OP_XORI, REG_T1, REG_T1, 0, 1);
    }
    else if (k == NODE_LT)
        asm_push(f32 ? OP_FLT_S : OP_FLT_D, REG_T1, REG_FT0, REG_FT1, 0);
    else if (k == NODE_GT)
        asm_push(f32 ? OP_FLT_S : OP_FLT_D, REG_T1, REG_FT1, REG_FT0, 0);
    else if (k == NODE_LE)
        asm_push(f32 ? OP_FLE_S : OP_FLE_D, REG_T1, REG_FT0, REG_FT1, 0);
    else if (k == NODE_GE)
        asm_push(f32 ? OP_FLE_S : OP_FLE_D, REG_T1, REG_FT1, REG_FT0, 0);
    else {
        errmsg = "内部エラー: 浮動小数点にできない演算です";
        return 0;
    }
    return 1;
}
