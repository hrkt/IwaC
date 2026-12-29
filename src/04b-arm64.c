#include "iwac.h"

/* ================================================================
 * 第3層 encode (AArch64): 命令列 → AArch64 機械語 → ELF 出力
 *
 * 設計:
 *   - 03*.c が生成した仮想命令列 (asm_op[0..nasm-1]) を 2 パスで
 *     AArch64 (ARMv8-A) の 32 ビット機械語へ展開する。
 *   - パス 1 (emit=0) で各命令の展開先バイト位置 arm_inst_off[i] を
 *     確定し、パス 2 (emit=1) で分岐・呼び出し・ADRP+ADD の
 *     実オフセットを確定して書き出す。
 *   - プリプロセッサ行は先頭の #include "iwac.h" のみ (src/ の約束)。
 *   - 仕様の根拠: ARMv8-A Architecture Reference Manual / AAELF64。
 * ================================================================ */

int default_target_arch = 0;  /* 0 = riscv64, 1 = arm64 */
int target_arch = 0;  /* 0 = riscv64, 1 = arm64 */

/* 仮想命令番号 → AArch64 コード先頭からのバイトオフセット */
static int *arm_inst_off;
static int *a_gvar_ord;
static int *a_garr_ord;
static int arm_cur_off;
static long arm_elf_off;

/* AArch64 固定スクラッチ / 特殊レジスタ番号 */
static int ARM_SYSNO = 8;   /* x8: KosabaOS arm64 syscall 番号 */
static int ARM_IP0 = 16;    /* x16: エンコーダ用スクラッチ 0 */
static int ARM_SP = 31;     /* sp (ADD/SUB 即値・LD/ST ベース用) */

/* 仮想 FP レジスタ番号 (RISC-V psABI §2.1) → AArch64 V0..V31 (AAPCS64 §6.1.2):
 *   f0..f7   (ft0..ft7) -> v0..v7   (caller-saved)
 *   f8..f9   (fs0..fs1) -> d8..d9   (callee-saved)
 *   f18..f23 (fs2..fs7) -> d10..d15 (callee-saved)
 *   f10..f15            -> v18..v23 (衝突回避の全単射、自前判断) */
static int arm_freg(int r) {
    r = r & 31;
    if (r >= 18 && r <= 23)
        return r - 8;
    if (r >= 10 && r <= 15)
        return r + 8;
    return r;
}

/* 仮想レジスタ番号 (01-head.c / saved_reg_no) → AArch64 X0..X30/XZR */
static int arm_reg(int r) {
    if (r == 0)
        return 31;        /* REG_ZERO -> xzr */
    if (r == 1)
        return 30;        /* REG_RA -> x30 (lr) */
    if (r == 2)
        return 31;        /* REG_SP -> sp (呼び出し元で明示区別) */
    if (r == 5)
        return 9;         /* REG_T0 -> x9 */
    if (r == 6)
        return 10;        /* REG_T1 -> x10 */
    if (r == 7)
        return 11;        /* REG_T2 -> x11 */
    if (r == 8)
        return 29;        /* REG_FP -> x29 (fp) */
    if (r == 9)
        return 19;        /* REG_S1 -> x19 */
    if (r >= 10 && r <= 17)
        return r - 10;    /* REG_A0..A7 -> x0..x7 */
    if (r >= 18 && r <= 26)
        return r + 2;     /* s2..s10 -> x20..x28 */
    if (r == 27)
        return 18;        /* s11 -> x18 */
    if (r >= 28 && r <= 31)
        return r - 16;    /* REG_T3..T6 -> x12..x15 */
    return 31;
}

static void a_byte(int b) {
    out_byte(b);
    arm_elf_off = arm_elf_off + 1;
}

static void a_u16(int v) {
    a_byte(v & 0xff);
    a_byte((v >> 8) & 0xff);
}

static void a_u32(unsigned int v) {
    a_byte((int)(v & 0xffu));
    a_byte((int)((v >> 8) & 0xffu));
    a_byte((int)((v >> 16) & 0xffu));
    a_byte((int)((v >> 24) & 0xffu));
}

static void a_u64(long v) {
    for (int k = 0; k < 8; k++)
        a_byte((int)((v >> (k * 8)) & 0xff));
}

static void a_pad(long align) {
    while (arm_elf_off % align != 0)
        a_byte(0);
}

static void a_bytes(char *p, long n) {
    for (long i = 0; i < n; i++)
        a_byte(p[i] & 0xff);
}

static void a_emit(unsigned int w, int emit) {
    if (emit)
        a_u32(w);
    arm_cur_off = arm_cur_off + 4;
}

/* 符号付き 32 ビット範囲の定数を Xd へロード (最大 2 命令) */
static void a_load_s32(int rd, long v, int emit) {
    if (v >= 0 && v <= 65535L) {
        /* MOVZ Xd, #v */
        a_emit(0xD2800000u | ((unsigned int)(v & 0xFFFFL) << 5) |
               (unsigned int)rd, emit);
        return;
    }
    if (v < 0 && v >= -65536L) {
        /* MOVN Xd, #(~v) */
        unsigned int inv = (unsigned int)((~v) & 0xFFFFL);
        a_emit(0x92800000u | (inv << 5) | (unsigned int)rd, emit);
        return;
    }
    if (v >= 0) {
        unsigned int lo = (unsigned int)(v & 0xFFFFL);
        unsigned int hi = (unsigned int)((v >> 16) & 0xFFFFL);
        if (lo == 0u) {
            a_emit(0xD2A00000u | (hi << 5) | (unsigned int)rd, emit);
        } else {
            a_emit(0xD2800000u | (lo << 5) | (unsigned int)rd, emit);
            a_emit(0xF2A00000u | (hi << 5) | (unsigned int)rd, emit);
        }
        return;
    }
    {
        /* 負の 32 ビット符号拡張値: 上位 32 ビットは全部 1 */
        unsigned int lo = (unsigned int)(v & 0xFFFFL);
        unsigned int hi = (unsigned int)((v >> 16) & 0xFFFFL);
        unsigned int inv_hi = (~hi) & 0xFFFFu;
        a_emit(0x92A00000u | (inv_hi << 5) | (unsigned int)rd, emit);
        if (lo != 0xFFFFu)
            a_emit(0xF2800000u | (lo << 5) | (unsigned int)rd, emit);
    }
}

/* ロード / ストアの 1 命令または 2 命令展開。
 *   unscaled_op: LDUR/STUR のベース (符号付き 9-bit: -256..255)
 *   scaled_op  : LDR/STR のベース (符号なし 12-bit、size 倍数)
 *   shift      : 0=1B, 1=2B, 2=4B, 3=8B */
static void a_mem_op(unsigned int unscaled_op, unsigned int scaled_op,
                     int shift, int rt, int base_r, int imm, int emit) {
    int size = 1 << shift;
    int rn = (base_r == REG_SP) ? ARM_SP : arm_reg(base_r);
    if (imm >= -256 && imm <= 255) {
        a_emit(unscaled_op |
               (((unsigned int)imm & 0x1FFu) << 12) |
               ((unsigned int)rn << 5) | (unsigned int)rt, emit);
        return;
    }
    if (imm >= 0 && (imm & (size - 1)) == 0 &&
        (imm >> shift) < 4096) {
        a_emit(scaled_op |
               (((unsigned int)(imm >> shift) & 0xFFFu) << 10) |
               ((unsigned int)rn << 5) | (unsigned int)rt, emit);
        return;
    }
    if (imm > 0 && imm < 4096) {
        /* ADD X16, Xn/SP, #imm */
        a_emit(0x91000000u | ((unsigned int)imm << 10) |
               ((unsigned int)rn << 5) | (unsigned int)ARM_IP0, emit);
    } else if (imm < 0 && -imm < 4096) {
        /* SUB X16, Xn/SP, #(-imm) */
        a_emit(0xD1000000u | ((unsigned int)(-imm) << 10) |
               ((unsigned int)rn << 5) | (unsigned int)ARM_IP0, emit);
    } else {
        a_load_s32(ARM_IP0, (long)imm, emit);
        if (base_r == REG_SP) {
            /* ADD X16, SP, X16, UXTX */
            a_emit(0x8B206000u | ((unsigned int)ARM_IP0 << 16) |
                   ((unsigned int)ARM_SP << 5) | (unsigned int)ARM_IP0,
                   emit);
        } else {
            a_emit(0x8B000000u | ((unsigned int)ARM_IP0 << 16) |
                   ((unsigned int)rn << 5) | (unsigned int)ARM_IP0, emit);
        }
    }
    a_emit(scaled_op | ((unsigned int)ARM_IP0 << 5) |
           (unsigned int)rt, emit);
}

/* 一括モードで AUIPC 位置 site の最終ターゲットアドレスを引く */
static long a_resolve_auipc(int site) {
    if (obj_nreloc > 0) {
        for (int r = 0; r < obj_nreloc; r++) {
            if (obj_reloc_site[r] == site) {
                int kind = obj_reloc_kind[r];
                int idx = obj_reloc_idx[r];
                if (kind == RLOC_STR)
                    return (long)str_addr[idx];
                if (kind == RLOC_VAR)
                    return (long)globals_base + (long)var_slot[idx] * 8L;
                if (kind == 3)
                    return (long)arr_addr[idx];
                return (long)(unsigned int)idx;
            }
        }
    }
    if (dfaddr_n > 0) {
        for (int r = 0; r < dfaddr_n; r++) {
            if (dfaddr_site[r] == site) {
                int f = dfaddr_func[r];
                return (long)LOAD_BASE +
                       (long)arm_inst_off[func_entry[f]];
            }
        }
    }
    /* フォールバック (gen_load_addr 直呼び等): RISC-V 焼き込みから復元 */
    {
        long rv_pc = (long)LOAD_BASE + (long)site * 4L;
        long hi = (long)asm_imm[site];
        long lo = (long)asm_imm[site + 1];
        return rv_pc + (hi << 12) + lo;
    }
}

/* 1 仮想命令 (または AUIPC+ADDI ペア) を展開。消費した仮想命令数を返す (1 or 2) */
static int a_emit_inst(int i, int emit) {
    int op = asm_op[i];
    int rd = asm_rd[i];
    int rs1 = asm_rs1[i];
    int rs2 = asm_rs2[i];
    int imm = asm_imm[i];
    int ard = arm_reg(rd);
    int an = arm_reg(rs1);
    int am = arm_reg(rs2);

    /* AUIPC + ADDI の組 → ADRP + ADD (2 命令固定) */
    if (op == OP_AUIPC) {
        int tmp = (rd == REG_SP) ? ARM_IP0 : ard;
        int dst = (rd == REG_SP) ? ARM_SP : ard;
        if (elf_mode) {
            a_emit(0x90000000u | (unsigned int)tmp, emit);
            if (!emit && i + 1 < nasm)
                arm_inst_off[i + 1] = arm_cur_off;
            a_emit(0x91000000u | ((unsigned int)tmp << 5) |
                   (unsigned int)dst, emit);
        } else {
            long target = emit ? a_resolve_auipc(i) : 0L;
            long pc = (long)LOAD_BASE + (long)arm_cur_off;
            long pgr = ((target & ~4095L) - (pc & ~4095L)) >> 12;
            unsigned int immlo = (unsigned int)(pgr & 3L);
            unsigned int immhi = (unsigned int)((pgr >> 2) & 0x7FFFFL);
            unsigned int lo12 = (unsigned int)(target & 4095L);
            a_emit(0x90000000u | (immlo << 29) | (immhi << 5) |
                   (unsigned int)tmp, emit);
            if (!emit && i + 1 < nasm)
                arm_inst_off[i + 1] = arm_cur_off;
            a_emit(0x91000000u | (lo12 << 10) |
                   ((unsigned int)tmp << 5) | (unsigned int)dst, emit);
        }
        return 2;
    }

    if (op == OP_LUI) {
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
            return 1;
        }
        /* RISC-V lui: (imm << 12) を 32 ビット符号拡張 */
        long v = (long)(int)((unsigned int)imm << 12);
        a_load_s32(ard, v, emit);
        return 1;
    }

    if (op == OP_ADDI) {
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
            return 1;
        }
        if (rs1 == REG_ZERO) {
            a_load_s32(ard, (long)imm, emit);
            return 1;
        }
        if (rd == REG_SP || rs1 == REG_SP) {
            int dr = (rd == REG_SP) ? ARM_SP : ard;
            int sr = (rs1 == REG_SP) ? ARM_SP : an;
            if (imm >= 0 && imm < 4096) {
                a_emit(0x91000000u | ((unsigned int)imm << 10) |
                       ((unsigned int)sr << 5) | (unsigned int)dr, emit);
            } else if (imm < 0 && -imm < 4096) {
                a_emit(0xD1000000u | ((unsigned int)(-imm) << 10) |
                       ((unsigned int)sr << 5) | (unsigned int)dr, emit);
            } else {
                a_load_s32(ARM_IP0, (long)imm, emit);
                /* ADD Xd/SP, Xn/SP, X16, UXTX */
                a_emit(0x8B206000u | ((unsigned int)ARM_IP0 << 16) |
                       ((unsigned int)sr << 5) | (unsigned int)dr, emit);
            }
            return 1;
        }
        if (imm == 0) {
            /* MOV Xd, Xn (ORR Xd, XZR, Xn) */
            a_emit(0xAA0003E0u | ((unsigned int)an << 16) |
                   (unsigned int)ard, emit);
        } else if (imm > 0 && imm < 4096) {
            a_emit(0x91000000u | ((unsigned int)imm << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        } else if (imm < 0 && -imm < 4096) {
            a_emit(0xD1000000u | ((unsigned int)(-imm) << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        } else {
            a_load_s32(ARM_IP0, (long)imm, emit);
            a_emit(0x8B000000u | ((unsigned int)ARM_IP0 << 16) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        }
        return 1;
    }

    if (op == OP_ADDIW) {
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
            return 1;
        }
        if (rs1 == REG_ZERO) {
            a_load_s32(ard, (long)imm, emit);
            return 1;
        }
        if (imm == 0) {
            /* SXTW Xd, Wn */
            a_emit(0x93407C00u | ((unsigned int)an << 5) |
                   (unsigned int)ard, emit);
            return 1;
        }
        if (imm > 0 && imm < 4096) {
            a_emit(0x11000000u | ((unsigned int)imm << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        } else if (imm < 0 && -imm < 4096) {
            a_emit(0x51000000u | ((unsigned int)(-imm) << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        } else {
            a_load_s32(ARM_IP0, (long)imm, emit);
            a_emit(0x0B000000u | ((unsigned int)ARM_IP0 << 16) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        }
        a_emit(0x93407C00u | ((unsigned int)ard << 5) |
               (unsigned int)ard, emit);
        return 1;
    }

    if (op == OP_SLLI) {
        int sh = imm & 63;
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
        } else if (sh == 0) {
            a_emit(0xAA0003E0u | ((unsigned int)an << 16) |
                   (unsigned int)ard, emit);
        } else {
            unsigned int immr = (unsigned int)((64 - sh) & 63);
            unsigned int imms = (unsigned int)((63 - sh) & 63);
            a_emit(0xD3400000u | (immr << 16) | (imms << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        }
        return 1;
    }

    if (op == OP_SRLI) {
        int sh = imm & 63;
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
        } else {
            a_emit(0xD340FC00u | ((unsigned int)sh << 16) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        }
        return 1;
    }

    if (op == OP_SRAI) {
        int sh = imm & 63;
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
        } else {
            a_emit(0x9340FC00u | ((unsigned int)sh << 16) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
        }
        return 1;
    }

    if (op == OP_SLLIW) {
        int sh = imm & 31;
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
            return 1;
        }
        if (sh == 0) {
            a_emit(0x93407C00u | ((unsigned int)an << 5) |
                   (unsigned int)ard, emit);
        } else {
            unsigned int immr = (unsigned int)((32 - sh) & 31);
            unsigned int imms = (unsigned int)((31 - sh) & 31);
            a_emit(0x53000000u | (immr << 16) | (imms << 10) |
                   ((unsigned int)an << 5) | (unsigned int)ard, emit);
            a_emit(0x93407C00u | ((unsigned int)ard << 5) |
                   (unsigned int)ard, emit);
        }
        return 1;
    }

    if (op == OP_SRAIW) {
        int sh = imm & 31;
        if (rd == REG_ZERO) {
            a_emit(0xD503201Fu, emit);
            return 1;
        }
        a_emit(0x13007C00u | ((unsigned int)sh << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        a_emit(0x93407C00u | ((unsigned int)ard << 5) |
               (unsigned int)ard, emit);
        return 1;
    }

    /* 64 ビットレジスタ間算術・論理・シフト */
    if (op == OP_ADD) {
        a_emit(0x8B000000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_SUB) {
        a_emit(0xCB000000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_AND) {
        a_emit(0x8A000000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_OR) {
        a_emit(0xAA000000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_XOR) {
        a_emit(0xCA000000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_SLL) {
        a_emit(0x9AC02000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_SRL) {
        a_emit(0x9AC02400u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_SRA) {
        a_emit(0x9AC02800u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_MUL) {
        a_emit(0x9B007C00u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_DIV) {
        a_emit(0x9AC00C00u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_DIVU) {
        a_emit(0x9AC00800u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_REM) {
        a_emit(0x9AC00C00u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ARM_IP0, emit);
        a_emit(0x9B008000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 10) | ((unsigned int)ARM_IP0 << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_REMU) {
        a_emit(0x9AC00800u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ARM_IP0, emit);
        a_emit(0x9B008000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 10) | ((unsigned int)ARM_IP0 << 5) |
               (unsigned int)ard, emit);
        return 1;
    }

    /* 32 ビット W 形式演算 (+ SXTW で 64 ビット符号拡張) */
    if (op == OP_ADDW || op == OP_SUBW || op == OP_MULW ||
        op == OP_DIVW || op == OP_SLLW || op == OP_SRAW) {
        unsigned int base = 0x0B000000u;
        if (op == OP_SUBW)
            base = 0x4B000000u;
        else if (op == OP_MULW)
            base = 0x1B007C00u;
        else if (op == OP_DIVW)
            base = 0x1AC00C00u;
        else if (op == OP_SLLW)
            base = 0x1AC02000u;
        else if (op == OP_SRAW)
            base = 0x1AC02800u;
        a_emit(base | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        if (rd != REG_ZERO)
            a_emit(0x93407C00u | ((unsigned int)ard << 5) |
                   (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_REMW) {
        a_emit(0x1AC00C00u | ((unsigned int)am << 16) |
               ((unsigned int)an << 5) | (unsigned int)ARM_IP0, emit);
        a_emit(0x1B008000u | ((unsigned int)am << 16) |
               ((unsigned int)an << 10) | ((unsigned int)ARM_IP0 << 5) |
               (unsigned int)ard, emit);
        if (rd != REG_ZERO)
            a_emit(0x93407C00u | ((unsigned int)ard << 5) |
                   (unsigned int)ard, emit);
        return 1;
    }

    /* 論理即値 (X16 経由で 12-bit 符号付き即値をそのまま扱う) */
    if (op == OP_ANDI || op == OP_ORI || op == OP_XORI) {
        unsigned int base = op == OP_ANDI ? 0x8A000000u :
                            op == OP_ORI ? 0xAA000000u : 0xCA000000u;
        a_load_s32(ARM_IP0, (long)imm, emit);
        a_emit(base | ((unsigned int)ARM_IP0 << 16) |
               ((unsigned int)an << 5) | (unsigned int)ard, emit);
        return 1;
    }

    /* 比較セット (SLT / SLTU / SLTI / SLTIU) */
    if (op == OP_SLT || op == OP_SLTU) {
        unsigned int inv = op == OP_SLT ? 0xAu : 0x2u;  /* GE / HS */
        a_emit(0xEB00001Fu | ((unsigned int)am << 16) |
               ((unsigned int)an << 5), emit);
        a_emit(0x9A9F07E0u | (inv << 12) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_SLTI || op == OP_SLTIU) {
        unsigned int inv = op == OP_SLTI ? 0xAu : 0x2u;
        a_load_s32(ARM_IP0, (long)imm, emit);
        a_emit(0xEB00001Fu | ((unsigned int)ARM_IP0 << 16) |
               ((unsigned int)an << 5), emit);
        a_emit(0x9A9F07E0u | (inv << 12) | (unsigned int)ard, emit);
        return 1;
    }

    /* メモリ読み書き (符号拡張 / ゼロ拡張 / ストア) */
    if (op == OP_LD) {
        a_mem_op(0xF8400000u, 0xF9400000u, 3, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_SD) {
        a_mem_op(0xF8000000u, 0xF9000000u, 3, am, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LW) {
        a_mem_op(0xB8800000u, 0xB9800000u, 2, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LWU) {
        a_mem_op(0xB8400000u, 0xB9400000u, 2, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_SW) {
        a_mem_op(0xB8000000u, 0xB9000000u, 2, am, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LH) {
        a_mem_op(0x78800000u, 0x79800000u, 1, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LHU) {
        a_mem_op(0x78400000u, 0x79400000u, 1, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_SH) {
        a_mem_op(0x78000000u, 0x79000000u, 1, am, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LB) {
        a_mem_op(0x38800000u, 0x39800000u, 0, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_LBU) {
        a_mem_op(0x38400000u, 0x39400000u, 0, ard, rs1, imm, emit);
        return 1;
    }
    if (op == OP_SB) {
        a_mem_op(0x38000000u, 0x39000000u, 0, am, rs1, imm, emit);
        return 1;
    }

    /* 条件分岐 (CMP + B.<cond>) */
    if (is_cbranch(op)) {
        unsigned int cond = 0x0u;  /* EQ */
        if (op == OP_BNE)
            cond = 0x1u;
        else if (op == OP_BLT)
            cond = 0xBu;
        else if (op == OP_BGE)
            cond = 0xAu;
        else if (op == OP_BLTU)
            cond = 0x3u;
        else if (op == OP_BGEU)
            cond = 0x2u;
        a_emit(0xEB00001Fu | ((unsigned int)am << 16) |
               ((unsigned int)an << 5), emit);
        {
            int off = emit ? (arm_inst_off[imm] - arm_cur_off) : 0;
            a_emit(0x54000000u |
                   ((((unsigned int)(off >> 2)) & 0x7FFFFu) << 5) | cond,
                   emit);
        }
        return 1;
    }

    /* 無条件ジャンプ / 関数呼び出し (B / BL) */
    if (op == OP_JAL) {
        unsigned int base = (rd == REG_ZERO) ? 0x14000000u : 0x94000000u;
        if (imm < 0) {
            a_emit(base, emit);
        } else {
            int off = emit ? (arm_inst_off[imm] - arm_cur_off) : 0;
            a_emit(base | (((unsigned int)(off >> 2)) & 0x03FFFFFFu), emit);
        }
        return 1;
    }

    /* 間接ジャンプ / 関数戻り (RET / BLR / BR) */
    if (op == OP_JALR) {
        if (rd == REG_ZERO && rs1 == REG_RA && imm == 0) {
            a_emit(0xD65F03C0u, emit);  /* RET */
        } else if (rd != REG_ZERO) {
            a_emit(0xD63F0000u | ((unsigned int)an << 5), emit);  /* BLR Xn */
        } else {
            a_emit(0xD61F0000u | ((unsigned int)an << 5), emit);  /* BR Xn */
        }
        return 1;
    }

    /* システムコール (x8 = x7; svc #0) */
    if (op == OP_ECALL) {
        /* MOV X8, X7 (REG_A7 -> x7) */
        a_emit(0xAA0703E0u | (unsigned int)ARM_SYSNO, emit);
        a_emit(0xD4000001u, emit);  /* SVC #0 */
        return 1;
    }

    /* 浮動小数点 (double: d0..d31) */
    if (op == OP_FLD) {
        a_mem_op(0xFC400000u, 0xFD400000u, 3, arm_freg(rd), rs1, imm, emit);
        return 1;
    }
    if (op == OP_FSD) {
        a_mem_op(0xFC000000u, 0xFD000000u, 3, arm_freg(rs2), rs1, imm, emit);
        return 1;
    }
    if (op == OP_FADD_D || op == OP_FSUB_D ||
        op == OP_FMUL_D || op == OP_FDIV_D) {
        unsigned int base = op == OP_FADD_D ? 0x1E602800u :
                            op == OP_FSUB_D ? 0x1E603800u :
                            op == OP_FMUL_D ? 0x1E600800u : 0x1E601800u;
        a_emit(base | ((unsigned int)arm_freg(rs2) << 16) |
               ((unsigned int)arm_freg(rs1) << 5) | (unsigned int)arm_freg(rd),
               emit);
        return 1;
    }
    if (op == OP_FEQ_D || op == OP_FLT_D || op == OP_FLE_D) {
        /* FCMP Dn, Dm → CSET Xd, EQ(0) / MI(4) / LS(9) */
        unsigned int inv = op == OP_FEQ_D ? 0x1u :
                           op == OP_FLT_D ? 0x5u : 0x8u;
        a_emit(0x1E602000u | ((unsigned int)arm_freg(rs2) << 16) |
               ((unsigned int)arm_freg(rs1) << 5), emit);
        a_emit(0x9A9F07E0u | (inv << 12) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FMV_D_X) {
        a_emit(0x9E670000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FMV_X_D) {
        a_emit(0x9E660000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FCVT_D_L) {
        a_emit(0x9E620000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_D_LU) {
        a_emit(0x9E630000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_L_D) {
        a_emit(0x9E780000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FCVT_LU_D) {
        a_emit(0x9E790000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FNEG_D) {
        a_emit(0x1E614000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FMV_D) {
        a_emit(0x1E604000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    /* 単精度浮動小数点 (float: s0..s31) */
    if (op == OP_FLW) {
        a_mem_op(0xBC400000u, 0xBD400000u, 2, arm_freg(rd), rs1, imm, emit);
        return 1;
    }
    if (op == OP_FSW) {
        a_mem_op(0xBC000000u, 0xBD000000u, 2, arm_freg(rs2), rs1, imm, emit);
        return 1;
    }
    if (op == OP_FADD_S || op == OP_FSUB_S ||
        op == OP_FMUL_S || op == OP_FDIV_S) {
        unsigned int base = op == OP_FADD_S ? 0x1E202800u :
                            op == OP_FSUB_S ? 0x1E203800u :
                            op == OP_FMUL_S ? 0x1E200800u : 0x1E201800u;
        a_emit(base | ((unsigned int)arm_freg(rs2) << 16) |
               ((unsigned int)arm_freg(rs1) << 5) | (unsigned int)arm_freg(rd),
               emit);
        return 1;
    }
    if (op == OP_FEQ_S || op == OP_FLT_S || op == OP_FLE_S) {
        unsigned int inv = op == OP_FEQ_S ? 0x1u :
                           op == OP_FLT_S ? 0x5u : 0x8u;
        a_emit(0x1E202000u | ((unsigned int)arm_freg(rs2) << 16) |
               ((unsigned int)arm_freg(rs1) << 5), emit);
        a_emit(0x9A9F07E0u | (inv << 12) | (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FMV_W_X) {
        a_emit(0x1E270000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FMV_X_W) {
        a_emit(0x1E260000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FCVT_S_L) {
        a_emit(0x9E220000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_S_LU) {
        a_emit(0x9E230000u | ((unsigned int)an << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_L_S) {
        a_emit(0x9E380000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FCVT_LU_S) {
        a_emit(0x9E390000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)ard, emit);
        return 1;
    }
    if (op == OP_FNEG_S) {
        a_emit(0x1E214000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FMV_S) {
        a_emit(0x1E204000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_S_D) {
        a_emit(0x1E624000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_FCVT_D_S) {
        a_emit(0x1E22C000u | ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    /* 積和融合 (ARMv8-A ARM C7.2 Floating-point data-processing 3 source):
     * 注意: RISC-V と AArch64 で fmsub / fnmsub の符号定義が逆のため対応させる:
     *   OP_FMADD  (+(a*b)+c) -> AArch64 FMADD  (Ra + Rn*Rm, o1=0 o0=0)
     *   OP_FMSUB  (+(a*b)-c) -> AArch64 FNMSUB (-Ra + Rn*Rm, o1=1 o0=1)
     *   OP_FNMSUB (-(a*b)+c) -> AArch64 FMSUB  (Ra - Rn*Rm, o1=0 o0=1)
     *   OP_FNMADD (-(a*b)-c) -> AArch64 FNMADD (-Ra - Rn*Rm, o1=1 o0=0) */
    if (op >= OP_FMADD_S && op <= OP_FNMADD_D) {
        unsigned int base =
            op == OP_FMADD_S  ? 0x1F000000u :
            op == OP_FMSUB_S  ? 0x1F208000u :
            op == OP_FNMSUB_S ? 0x1F008000u :
            op == OP_FNMADD_S ? 0x1F200000u :
            op == OP_FMADD_D  ? 0x1F400000u :
            op == OP_FMSUB_D  ? 0x1F608000u :
            op == OP_FNMSUB_D ? 0x1F408000u : 0x1F600000u;
        a_emit(base | ((unsigned int)arm_freg(rs2) << 16) |
               ((unsigned int)arm_freg(imm) << 10) |
               ((unsigned int)arm_freg(rs1) << 5) |
               (unsigned int)arm_freg(rd), emit);
        return 1;
    }
    if (op == OP_CSRS) {
        a_emit(0xD503201Fu, emit);  /* NOP (EL1 起動時に FPEN 有効済み) */
        return 1;
    }
    /* OP_WFI: EL0 安全な YIELD */
    a_emit(0xD503203Fu, emit);
    return 1;
}

/* パス 1: 全命令のバイトオフセット表 arm_inst_off[0..nasm] を構築 */
static void a_measure_all(void) {
    arm_inst_off = (int *)xalloc((long)(nasm + 1) * 4L);
    arm_cur_off = 0;
    for (int i = 0; i < nasm; ) {
        arm_inst_off[i] = arm_cur_off;
        i = i + a_emit_inst(i, 0);
    }
    arm_inst_off[nasm] = arm_cur_off;
}

/* パス 2: [start, nasm) の AArch64 機械語を出力 */
static void a_emit_range(int start) {
    arm_cur_off = arm_inst_off[start];
    for (int i = start; i < nasm; )
        i = i + a_emit_inst(i, 1);
}

/* ---- 共有補助 (配列・変数の補助は 04-encode.c と同じ規則) ---- */

static int a_name_len(char *s) {
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static int a_var_slots(int v) {
    int ns = var_nglobal - var_slot[v];
    for (int w = 0; w < nvar; w++) {
        if (var_owner[w] >= 0 || var_slot[w] <= var_slot[v])
            continue;
        if (var_slot[w] - var_slot[v] < ns)
            ns = var_slot[w] - var_slot[v];
    }
    return ns;
}

static long a_arr_bytes(int a) {
    long bytes = (long)arr_used - (long)arr_off[a];
    for (int b = 0; b < narr; b++) {
        if (arr_owner[b] >= 0 || b == a)
            continue;
        if (arr_off[b] > arr_off[a] &&
            (long)arr_off[b] - (long)arr_off[a] < bytes)
            bytes = (long)arr_off[b] - (long)arr_off[a];
    }
    return bytes;
}

static int a_is_flush(int f) {
    char *want = "kosaba_flush";
    if (func_name_len[f] != 12)
        return 0;
    for (int k = 0; k < 12; k++)
        if (func_names[f * 32 + k] != want[k])
            return 0;
    return 1;
}

static int a_flush_in_table(void) {
    for (int f = 0; f < nfunc; f++)
        if (a_is_flush(f))
            return 1;
    return 0;
}

static int a_nglob_var(void) {
    int n = 0;
    for (int v = 0; v < nvar; v++)
        if (var_owner[v] < 0)
            n++;
    return n;
}

static int a_nglob_arr(void) {
    int n = 0;
    for (int a = 0; a < narr; a++)
        if (arr_owner[a] < 0)
            n++;
    return n;
}

static int a_var_symidx(int v, int base) {
    int rank = 0;
    for (int u = 0; u < nvar; u++)
        if (var_owner[u] < 0 && var_slot[u] < var_slot[v])
            rank++;
    return base + rank;
}

static int a_arr_symidx(int a, int base) {
    int rank = 0;
    for (int u = 0; u < a; u++)
        if (arr_owner[u] < 0)
            rank++;
    return base + rank;
}

static long a_fref_byte_off(int pool_idx) {
    for (int a = 0; a < narr; a++) {
        if (arr_owner[a] >= 0 || arr_init_cnt[a] <= 0)
            continue;
        if (pool_idx >= arr_init_off[a] &&
            pool_idx < arr_init_off[a] + arr_init_cnt[a])
            return (long)arr_off[a] +
                   (long)(pool_idx - arr_init_off[a]) * arr_esize[a];
    }
    return 0;
}

/* ---- ET_REL オブジェクト出力 (EM_AARCH64 = 183) ---- */

static char *a_d_name;
static int a_d_info;
static int a_d_shndx;
static long a_d_value;
static long a_d_size;

static void a_describe_local(int i) {
    a_d_name = "";
    a_d_info = 0;
    a_d_shndx = 0;
    a_d_value = 0;
    a_d_size = 0;
    if (i == 0)
        return;
    if (i <= 5) {
        a_d_info = 3;  /* LOCAL / SECTION */
        a_d_shndx = i;
        return;
    }
    {
        int r = i - 6;
        a_d_shndx = 0xfff1;  /* SHN_ABS */
        a_d_value = (long)(unsigned int)obj_abs_val[r];
    }
}

static void a_describe_global(int g, int has_entry, int start) {
    int off0 = has_entry ? 1 : 0;
    long base_off = (long)arm_inst_off[start];
    a_d_name = "";
    a_d_info = 0x10;
    a_d_shndx = 0;
    a_d_value = 0;
    a_d_size = 0;
    if (has_entry && g == 0) {
        a_d_name = "iwac_entry";
        a_d_shndx = 1;
        a_d_size = (long)arm_inst_off[obj_prefix_insts];
        return;
    }
    if (g < off0 + nfunc) {
        int f = g - off0;
        a_d_name = func_names + f * 32;
        if (func_has_body[f]) {
            int next_i = nasm;
            for (int h = f + 1; h < nfunc; h++) {
                if (func_has_body[h]) {
                    next_i = func_entry[h];
                    break;
                }
            }
            a_d_info = func_static[f] ? 0x02 : 0x12;
            a_d_shndx = 1;
            a_d_value = (long)arm_inst_off[func_entry[f]] - base_off;
            a_d_size = (long)arm_inst_off[next_i] -
                       (long)arm_inst_off[func_entry[f]];
        } else if (func_static[f]) {
            a_d_info = 0;
        } else if (a_is_flush(f)) {
            a_d_info = 0x20;
        }
        return;
    }
    if (g < off0 + nfunc + a_nglob_var()) {
        int want = g - off0 - nfunc;
        int v = a_gvar_ord[want];
        a_d_name = var_names + v * 32;
        a_d_info = (var_qual[v] & 1) ? 0x01 : 0x11;
        if (var_qual[v] & 64) {
            a_d_shndx = 0;
            a_d_value = 0;
        } else if (var_init_kind[v] != 0) {
            a_d_shndx = 2;
            a_d_value = (long)var_slot[v] * 8L;
        } else {
            a_d_shndx = 0xfff2;
            a_d_value = 8;
        }
        a_d_size = (long)a_var_slots(v) * 8L;
        return;
    }
    if (g < off0 + nfunc + a_nglob_var() + a_nglob_arr()) {
        int want = g - off0 - nfunc - a_nglob_var();
        int a = a_garr_ord[want];
        a_d_name = arr_names + a * 32;
        a_d_info = (arr_qual[a] & 1) ? 0x01 : 0x11;
        a_d_shndx = 5;
        a_d_value = arr_off[a];
        a_d_size = a_arr_bytes(a);
        return;
    }
    a_d_name = "kosaba_flush";
    a_d_info = 0x20;
}

static char *a_sym_name(int s, int nlocals, int has_entry, int start) {
    if (s < nlocals)
        a_describe_local(s);
    else
        a_describe_global(s - nlocals, has_entry, start);
    return a_d_name;
}

static char *a_sec_name(int i) {
    if (i == 1) return ".text";
    if (i == 2) return ".data";
    if (i == 3) return ".bss";
    if (i == 4) return ".iwac.strings";
    if (i == 5) return ".iwac.arrays";
    if (i == 6) return ".rela.text";
    if (i == 7) return ".rela.data";
    if (i == 8) return ".rela.iwac.arrays";
    if (i == 9) return ".symtab";
    if (i == 10) return ".strtab";
    if (i == 11) return ".shstrtab";
    return "";
}

static int a_sh_link;
static int a_sh_info;
static long a_sh_entsize;

static void a_shdr(int name, int type, long flags, long off,
                   long size, long align) {
    a_u32((unsigned int)name);
    a_u32((unsigned int)type);
    a_u64(flags);
    a_u64(0);
    a_u64(off);
    a_u64(size);
    a_u32((unsigned int)a_sh_link);
    a_u32((unsigned int)a_sh_info);
    a_u64(align);
    a_u64(a_sh_entsize);
    a_sh_link = 0;
    a_sh_info = 0;
    a_sh_entsize = 0;
}

static void a_elf_arr_image(void) {
    long pos = 0;
    for (int a = 0; a < narr; a++) {
        if (arr_owner[a] >= 0 || arr_init_cnt[a] <= 0)
            continue;
        for (; pos < arr_off[a]; pos++)
            a_byte(0);
        for (int e = 0; e < arr_init_cnt[a]; e++) {
            unsigned long v =
                (unsigned long)arr_init_pool[arr_init_off[a] + e];
            for (int b = 0; b < arr_esize[a]; b++) {
                a_byte((int)(v & 0xff));
                v >>= 8;
            }
        }
        pos = (long)arr_off[a] + (long)arr_init_cnt[a] * arr_esize[a];
    }
    for (; pos < arr_used; pos++)
        a_byte(0);
}

static void write_elf_object_arm64(void) {
    int has_entry = (prog_main >= 0 || prog_stmts != -1 || prog_has_final);
    int start = has_entry ? 0 : obj_prefix_insts;
    int off0 = has_entry ? 1 : 0;
    long base_off = (long)arm_inst_off[start];

    int ncalls = 0;
    for (int i = start; i < nasm; i++)
        if (asm_op[i] == OP_JAL && asm_imm[i] < 0)
            ncalls++;
    int flush_extra = (obj_flush_site >= 0 && !a_flush_in_table()) ? 1 : 0;
    int ngvar = a_nglob_var();
    int ngarr = a_nglob_arr();
    a_gvar_ord = (int *)xalloc((long)(ngvar + 1) * 4L);
    a_garr_ord = (int *)xalloc((long)(ngarr + 1) * 4L);
    for (int u = 0; u < nvar; u++) {
        if (var_owner[u] >= 0)
            continue;
        int rank = 0;
        for (int w = 0; w < nvar; w++)
            if (var_owner[w] < 0 && var_slot[w] < var_slot[u])
                rank++;
        a_gvar_ord[rank] = u;
    }
    {
        int seen = 0;
        for (int u = 0; u < narr; u++) {
            if (arr_owner[u] >= 0)
                continue;
            a_garr_ord[seen] = u;
            seen++;
        }
    }
    int nlocals = 6 + obj_nabs;
    int nglob = off0 + nfunc + ngvar + ngarr + flush_extra;
    int nsym = nlocals + nglob;
    int nrela_text = ncalls + 2 * obj_nreloc + 2 * obj_nabs;
    int nrela_data = 0;
    for (int v = 0; v < nvar; v++)
        if (var_owner[v] < 0 &&
            (var_init_kind[v] == 2 || var_init_kind[v] == 3))
            nrela_data++;
    int nrela_arrays = arr_nfref;
    int img_slots = 0;
    for (int v = 0; v < nvar; v++) {
        if (var_owner[v] >= 0 || var_init_kind[v] == 0)
            continue;
        int end = var_slot[v] + a_var_slots(v);
        if (end > img_slots)
            img_slots = end;
    }
    long text_size = (long)arm_inst_off[nasm] - base_off;
    long data_size = (long)img_slots * 8L;
    long bss_size = (long)var_nglobal * 8L - data_size;
    long strings_size = str_used;
    long arrays_size = arr_used;
    long strtab_size = 1;
    for (int s2 = 0; s2 < nsym; s2++)
        strtab_size += a_name_len(a_sym_name(s2, nlocals,
                                             has_entry, start)) + 1;
    long shstrtab_size = 0;
    for (int i = 0; i < 12; i++)
        shstrtab_size += a_name_len(a_sec_name(i)) + 1;

    long text_off = 64;
    long strings_off = text_off + text_size;
    long arrays_off = strings_off + strings_size;
    long data_off = (strings_off + strings_size + 7) & ~7L;
    if (arr_init_end > 0)
        data_off = (arrays_off + arrays_size + 7) & ~7L;
    long rela_text_off = (data_off + data_size + 7) & ~7L;
    long rela_data_off = rela_text_off + (long)nrela_text * 24L;
    long rela_arrays_off = rela_data_off + (long)nrela_data * 24L;
    long symtab_off = (rela_arrays_off + (long)nrela_arrays * 24L + 7) & ~7L;
    long strtab_off = symtab_off + (long)nsym * 24L;
    long shstrtab_off = strtab_off + strtab_size;
    long shoff = (shstrtab_off + shstrtab_size + 7) & ~7L;

    arm_elf_off = 0;
    a_byte(0x7f); a_byte('E'); a_byte('L'); a_byte('F');
    a_byte(2); a_byte(1); a_byte(1); a_byte(0);
    for (int k = 0; k < 8; k++)
        a_byte(0);
    a_u16(1);       /* ET_REL */
    a_u16(183);     /* EM_AARCH64 */
    a_u32(1);
    a_u64(0);
    a_u64(0);
    a_u64(shoff);
    a_u32(0);
    a_u16(64);
    a_u16(0);
    a_u16(0);
    a_u16(64);
    a_u16(12);
    a_u16(11);

    /* .text */
    a_emit_range(start);
    /* .iwac.strings */
    a_bytes((char *)str_pool, str_used);
    /* .iwac.arrays */
    if (arr_init_end > 0)
        a_elf_arr_image();
    /* .data */
    a_pad(8);
    for (int slot = 0; slot < img_slots; slot++) {
        long val = 0;
        for (int v = 0; v < nvar; v++) {
            if (var_owner[v] >= 0 || var_slot[v] != slot)
                continue;
            if (var_init_kind[v] == 1)
                val = var_init_val[v];
            else if (var_init_kind[v] == 2)
                val = str_off[var_init_val[v]];
            break;
        }
        a_u64(val);
    }
    /* .rela.text */
    a_pad(8);
    for (int i = start; i < nasm; i++) {
        if (asm_op[i] != OP_JAL || asm_imm[i] >= 0)
            continue;
        int sym;
        if (i == obj_flush_site || asm_imm[i] == -1000003) {
            if (a_flush_in_table()) {
                int f = 0;
                while (!a_is_flush(f))
                    f++;
                sym = nlocals + off0 + f;
            } else {
                sym = nlocals + off0 + nfunc + a_nglob_var() + a_nglob_arr();
            }
        } else {
            sym = nlocals + off0 + (-asm_imm[i] - 1);
        }
        a_u64((long)arm_inst_off[i] - base_off);
        a_u64(((long)sym << 32) | 283L);  /* R_AARCH64_CALL26 */
        a_u64(0);
    }
    for (int r = 0; r < obj_nreloc; r++) {
        int sym;
        long add = 0;
        long site_off = (long)arm_inst_off[obj_reloc_site[r]] - base_off;
        if (obj_reloc_kind[r] == RLOC_STR) {
            sym = 4;
            add = str_off[obj_reloc_idx[r]];
        } else if (obj_reloc_kind[r] == RLOC_VAR) {
            sym = a_var_symidx(obj_reloc_idx[r], nlocals + off0 + nfunc);
        } else if (obj_reloc_kind[r] == RLOC_FUNC) {
            sym = nlocals + off0 + obj_reloc_idx[r];
        } else {
            sym = a_arr_symidx(obj_reloc_idx[r],
                               nlocals + off0 + nfunc + a_nglob_var());
        }
        a_u64(site_off);
        a_u64(((long)sym << 32) | 275L);  /* R_AARCH64_ADR_PREL_PG_HI21 */
        a_u64(add);
        a_u64(site_off + 4L);
        a_u64(((long)sym << 32) | 277L);  /* R_AARCH64_ADD_ABS_LO12_NC */
        a_u64(add);
    }
    for (int r = 0; r < obj_nabs; r++) {
        int sym = 6 + r;
        long site_off = (long)arm_inst_off[obj_abs_site[r]] - base_off;
        a_u64(site_off);
        a_u64(((long)sym << 32) | 275L);  /* R_AARCH64_ADR_PREL_PG_HI21 */
        a_u64(0);
        a_u64(site_off + 4L);
        a_u64(((long)sym << 32) | 277L);  /* R_AARCH64_ADD_ABS_LO12_NC */
        a_u64(0);
    }
    /* .rela.data (R_AARCH64_ABS64 = 257) */
    for (int v = 0; v < nvar; v++) {
        if (var_owner[v] >= 0 ||
            (var_init_kind[v] != 2 && var_init_kind[v] != 3))
            continue;
        a_u64((long)var_slot[v] * 8L);
        if (var_init_kind[v] == 2) {
            a_u64(((long)4 << 32) | 257L);
            a_u64(str_off[var_init_val[v]]);
        } else {
            int sym = nlocals + off0 + (int)var_init_val[v];
            a_u64(((long)sym << 32) | 257L);
            a_u64(0);
        }
    }
    /* .rela.iwac.arrays (R_AARCH64_ABS64 = 257) */
    for (int i = 0; i < arr_nfref; i++) {
        int sym = nlocals + off0 + arr_fref_func[i];
        a_u64(a_fref_byte_off(arr_fref_off[i]));
        a_u64(((long)sym << 32) | 257L);
        a_u64(0);
    }
    /* .symtab */
    a_pad(8);
    {
        long name_off = 1;
        for (int s2 = 0; s2 < nsym; s2++) {
            if (s2 < nlocals)
                a_describe_local(s2);
            else
                a_describe_global(s2 - nlocals, has_entry, start);
            a_u32((unsigned int)name_off);
            a_byte(a_d_info);
            a_byte(0);
            a_u16(a_d_shndx);
            a_u64(a_d_value);
            a_u64(a_d_size);
            name_off += a_name_len(a_d_name) + 1;
        }
    }
    /* .strtab */
    a_byte(0);
    for (int s2 = 0; s2 < nsym; s2++) {
        char *nm = a_sym_name(s2, nlocals, has_entry, start);
        a_bytes(nm, a_name_len(nm));
        a_byte(0);
    }
    /* .shstrtab */
    for (int i = 0; i < 12; i++) {
        a_bytes(a_sec_name(i), a_name_len(a_sec_name(i)));
        a_byte(0);
    }
    /* セクションヘッダ */
    a_pad(8);
    a_sh_link = 0;
    a_sh_info = 0;
    a_sh_entsize = 0;
    a_shdr(0, 0, 0, 0, 0, 0);
    {
        long noff[12];
        long acc = 0;
        for (int i = 0; i < 12; i++) {
            noff[i] = acc;
            acc += a_name_len(a_sec_name(i)) + 1;
        }
        a_shdr((int)noff[1], 1, 6, text_off, text_size, 4);
        a_shdr((int)noff[2], 1, 3, data_off, data_size, 8);
        a_shdr((int)noff[3], 8, 3, data_off + data_size, bss_size, 8);
        a_shdr((int)noff[4], 1, 3, strings_off, strings_size, 1);
        if (arr_init_end > 0)
            a_shdr((int)noff[5], 1, 3, arrays_off, arrays_size, 8);
        else
            a_shdr((int)noff[5], 8, 3, strings_off + strings_size,
                   arrays_size, 8);
        a_sh_link = 9;
        a_sh_info = 1;
        a_sh_entsize = 24;
        a_shdr((int)noff[6], 4, 0, rela_text_off,
               (long)nrela_text * 24L, 8);
        a_sh_link = 9;
        a_sh_info = 2;
        a_sh_entsize = 24;
        a_shdr((int)noff[7], 4, 0, rela_data_off,
               (long)nrela_data * 24L, 8);
        a_sh_link = 9;
        a_sh_info = 5;
        a_sh_entsize = 24;
        a_shdr((int)noff[8], 4, 0, rela_arrays_off,
               (long)nrela_arrays * 24L, 8);
        a_sh_link = 10;
        a_sh_info = nlocals;
        a_sh_entsize = 24;
        a_shdr((int)noff[9], 2, 0, symtab_off, (long)nsym * 24L, 8);
        a_shdr((int)noff[10], 3, 0, strtab_off, strtab_size, 1);
        a_shdr((int)noff[11], 3, 0, shstrtab_off, shstrtab_size, 1);
    }
}

/* ---- 一括 ET_EXEC ELF 出力 (EM_AARCH64 = 183) ---- */

static void a_write_arr_image(long end) {
    long pos = 0;
    for (int a = 0; a < narr; a++) {
        if (arr_owner[a] >= 0 || arr_init_cnt[a] <= 0)
            continue;
        long nb = (long)arr_init_cnt[a] * arr_esize[a];
        if ((long)arr_off[a] + nb > end)
            nb = end - (long)arr_off[a];
        if (nb < 0)
            nb = 0;
        for (; pos < arr_off[a] && pos < end; pos++)
            a_byte(0);
        for (long k = 0; k < nb; k++) {
            int e = (int)(k / arr_esize[a]);
            int b = (int)(k % arr_esize[a]);
            unsigned long v =
                (unsigned long)arr_init_pool[arr_init_off[a] + e];
            int fr = (arr_nfref > 0) ? fref_at(arr_init_off[a] + e) : -1;
            if (fr >= 0)
                v = (unsigned long)LOAD_BASE +
                    (unsigned long)arm_inst_off[func_entry[fr]];
            a_byte((int)((v >> (8 * b)) & 0xff));
        }
        pos = (long)arr_off[a] + nb;
    }
    for (; pos < end; pos++)
        a_byte(0);
}

static void a_write_var_image(void) {
    for (int s = 0; s < var_nglobal; s++) {
        long val = 0;
        for (int v = 0; v < nvar; v++) {
            if (var_owner[v] < 0 && var_slot[v] == s) {
                if (var_init_kind[v] == 1)
                    val = var_init_val[v];
                else if (var_init_kind[v] == 2)
                    val = (long)str_addr[var_init_val[v]];
                else if (var_init_kind[v] == 3)
                    val = (long)LOAD_BASE +
                          (long)arm_inst_off[func_entry[var_init_val[v]]];
                break;
            }
        }
        a_u64(val);
    }
}

void write_binary_arm64(void) {
    a_measure_all();
    if (elf_mode) {
        write_elf_object_arm64();
        return;
    }
    {
        long code_filesz = (long)arm_inst_off[nasm];
        long data_off = (4096L + code_filesz + 4095L) & ~4095L;
        long str_padded = ((long)str_used + 7L) & ~7L;
        long data_filesz = str_padded + (long)arr_init_end;
        long data_memsz = str_padded + (((long)arr_used + 7L) & ~7L);
        long gbl_filesz = has_var_inits ? (long)var_nglobal * 8L : 0L;
        long gbl_memsz = (long)var_nglobal * 8L;

        arm_elf_off = 0;
        /* ELF64 ヘッダ (ET_EXEC / EM_AARCH64) */
        a_byte(0x7f); a_byte('E'); a_byte('L'); a_byte('F');
        a_byte(2); a_byte(1); a_byte(1); a_byte(0);
        for (int i = 0; i < 8; i++)
            a_byte(0);
        a_u16(2);              /* ET_EXEC */
        a_u16(183);            /* EM_AARCH64 */
        a_u32(1);
        a_u64(0x40000000L);
        a_u64(64);
        a_u64(0);
        a_u32(0);
        a_u16(64);
        a_u16(56);
        a_u16(3);
        a_u16(0);
        a_u16(0);
        a_u16(0);
        /* PT_LOAD 1: コード (R+X) */
        a_u32(1); a_u32(5); a_u64(4096);
        a_u64(0x40000000L); a_u64(0x40000000L);
        a_u64(code_filesz); a_u64(code_filesz); a_u64(0x1000);
        /* PT_LOAD 2: 文字列と配列 (R+W) */
        a_u32(1); a_u32(6); a_u64(data_off);
        a_u64(0x40200000L); a_u64(0x40200000L);
        a_u64(data_filesz); a_u64(data_memsz); a_u64(0x1000);
        /* PT_LOAD 3: グローバル (R+W) */
        a_u32(1); a_u32(6); a_u64(data_off + data_filesz);
        a_u64(0x40200000L + data_memsz);
        a_u64(0x40200000L + data_memsz);
        a_u64(gbl_filesz); a_u64(gbl_memsz); a_u64(1);
        for (int i = 232; i < 4096; i++)
            a_byte(0);

        a_emit_range(0);
        for (long i = 4096L + code_filesz; i < data_off; i++)
            a_byte(0);
        for (int i = 0; i < str_used; i++)
            a_byte(str_pool[i] & 0xff);
        for (long i = str_used; i < str_padded; i++)
            a_byte(0);
        if (has_var_inits || arr_init_end > 0) {
            if (arr_init_end > 0)
                a_write_arr_image(arr_init_end);
            if (has_var_inits)
                a_write_var_image();
        }
    }
}
