/* ================================================================
 * Asari: iwac の第3層 (encode) の独立プログラム
 *
 * 入力は iwac --asari が出す命令列のテキスト (.ias)、
 * 出力は ELF オブジェクトで、標準出力へ書く
 * (v42 で .iwo から切替。決定の記録は
 * doc/iwo-retirement.md)。
 * 設計は doc/asari.md。仕事は3つ:
 *   1. 命令列を読む (op は名前、穴は注記で別に来る)
 *   2. 命令を符号化する (RISC-V。ここだけがビット列を
 *      知っている。iwac 本体の src/04-encode.c の移植)
 *   3. データ側のレコードから ELF オブジェクトを
 *      組む (iwac 本体の write_elf_object の移植)
 * 物差しは、iwac が出す ELF オブジェクトとの
 * バイト一致。
 *
 * このプログラムも iwac の言語の範囲で書いてあり、
 * ホストの gcc でも、iwac --kosaba でも訳せる
 * (nori と同じ作り)。外に頼るのは write / open /
 * read / close の4つだけ
 * ================================================================ */

/* 外部関数の宣言 (ヘッダの代わりに自分で書く) */
long write(int fd, char *buf, long len);
int open(char *path, int flags);
long read(int fd, char *buf, long len);
int close(int fd);

/* libdashi (共通関数の束、doc/libdashi.md) */
int ds_streq(char *a, char *b);
int ds_strcpy(char *dst, char *src);
void ds_puts(int fd, char *s);
int ds_hexval(int c);
int ds_strlen(char *s);

/* ================= 大きさの約束 ================= */
static int MAX_INST = 40960;   /* 命令の数 (iwac 本体と同じ) */
static int MAX_CALL = 8192;    /* call / callopt 注記の数 */
static int MAX_ADDR = 8192;    /* addr 注記の数 */
static int MAX_ABS = 256;      /* addabs 注記の数 */
static int MAX_REC = 8192;     /* データ側レコードの数 */
static int MAX_UNDEF = 1024;   /* undef の数 */

/* ================= 命令の番号 =================
 * .ias では op は名前で来る。番号は iwac 本体の
 * OP_* と同じ値にしておく (符号化の移植を素直に
 * するため。外に出るのは名前だけ) */
static int OP_LUI = 0;
static int OP_ADDI = 1;
static int OP_ADD = 2;
static int OP_SUB = 3;
static int OP_SB = 4;
static int OP_WFI = 5;
static int OP_LBU = 6;
static int OP_AUIPC = 7;
static int OP_BEQ = 8;
static int OP_JAL = 9;
static int OP_SD = 10;
static int OP_LD = 11;
static int OP_JALR = 12;
static int OP_SLTU = 13;
static int OP_SLTIU = 14;
static int OP_AND = 15;
static int OP_MUL = 16;
static int OP_DIV = 17;
static int OP_SLT = 18;
static int OP_XORI = 19;
static int OP_ECALL = 20;
static int OP_SLL = 21;
static int OP_SRA = 22;
static int OP_OR = 23;
static int OP_XOR = 24;
static int OP_REM = 25;
static int OP_SLLI = 26;
static int OP_BNE = 27;
static int OP_ADDIW = 28;
static int OP_SRLI = 29;
static int OP_LH = 30;
static int OP_LHU = 31;
static int OP_LW = 32;
static int OP_LWU = 33;
static int OP_SH = 34;
static int OP_SW = 35;
static int OP_DIVU = 36;
static int OP_REMU = 37;
static int OP_SRL = 38;
static int OP_SRAI = 39;
static int OP_FLD = 40;
static int OP_FSD = 41;
static int OP_FADD_D = 42;
static int OP_FSUB_D = 43;
static int OP_FMUL_D = 44;
static int OP_FDIV_D = 45;
static int OP_FEQ_D = 46;
static int OP_FLT_D = 47;
static int OP_FLE_D = 48;
static int OP_FMV_D_X = 49;
static int OP_FMV_X_D = 50;
static int OP_FCVT_D_L = 51;
static int OP_FCVT_D_LU = 52;
static int OP_FCVT_L_D = 53;
static int OP_FCVT_LU_D = 54;
static int OP_FNEG_D = 55;
static int OP_FMV_D = 56;
static int OP_CSRS = 57;
static int OP_BLT = 58;
static int OP_BGE = 59;
static int OP_BLTU = 60;
static int OP_BGEU = 61;
static int OP_ANDI = 62;
static int OP_ORI = 63;
static int OP_SLTI = 64;
static int OP_ADDW = 65;
static int OP_SUBW = 66;
static int OP_MULW = 67;
static int OP_DIVW = 68;
static int OP_REMW = 69;
static int OP_SLLW = 70;
static int OP_SRAW = 71;
static int OP_SLLIW = 72;
static int OP_SRAIW = 73;
static int OP_LB = 74;
static int OP_FLW = 75;
static int OP_FSW = 76;
static int OP_FADD_S = 77;
static int OP_FSUB_S = 78;
static int OP_FMUL_S = 79;
static int OP_FDIV_S = 80;
static int OP_FEQ_S = 81;
static int OP_FLT_S = 82;
static int OP_FLE_S = 83;
static int OP_FMV_W_X = 84;
static int OP_FMV_X_W = 85;
static int OP_FCVT_S_L = 86;
static int OP_FCVT_S_LU = 87;
static int OP_FCVT_L_S = 88;
static int OP_FCVT_LU_S = 89;
static int OP_FNEG_S = 90;
static int OP_FMV_S = 91;
static int OP_FCVT_S_D = 92;
static int OP_FCVT_D_S = 93;
static int OP_FMADD_S = 94;
static int OP_FMSUB_S = 95;
static int OP_FNMSUB_S = 96;
static int OP_FNMADD_S = 97;
static int OP_FMADD_D = 98;
static int OP_FMSUB_D = 99;
static int OP_FNMSUB_D = 100;
static int OP_FNMADD_D = 101;

/* op の名前 → 番号。名前の表は iwac 本体の
 * op_name (src/04-encode.c) と対になる */
static char *op_names[112];  /* OP の最大 (101 = OP_FNMADD_D) + 余り */
static int op_inited;
static void op_init(void) {
    op_names[OP_LUI] = "lui";
    op_names[OP_ADDI] = "addi";
    op_names[OP_ADD] = "add";
    op_names[OP_SUB] = "sub";
    op_names[OP_SB] = "sb";
    op_names[OP_WFI] = "wfi";
    op_names[OP_LBU] = "lbu";
    op_names[OP_AUIPC] = "auipc";
    op_names[OP_BEQ] = "beq";
    op_names[OP_JAL] = "jal";
    op_names[OP_SD] = "sd";
    op_names[OP_LD] = "ld";
    op_names[OP_JALR] = "jalr";
    op_names[OP_SLTU] = "sltu";
    op_names[OP_SLTIU] = "sltiu";
    op_names[OP_AND] = "and";
    op_names[OP_MUL] = "mul";
    op_names[OP_DIV] = "div";
    op_names[OP_SLT] = "slt";
    op_names[OP_XORI] = "xori";
    op_names[OP_ECALL] = "ecall";
    op_names[OP_SLL] = "sll";
    op_names[OP_SRA] = "sra";
    op_names[OP_OR] = "or";
    op_names[OP_XOR] = "xor";
    op_names[OP_REM] = "rem";
    op_names[OP_SLLI] = "slli";
    op_names[OP_BNE] = "bne";
    op_names[OP_ADDIW] = "addiw";
    op_names[OP_SRLI] = "srli";
    op_names[OP_LH] = "lh";
    op_names[OP_LHU] = "lhu";
    op_names[OP_LW] = "lw";
    op_names[OP_LWU] = "lwu";
    op_names[OP_SH] = "sh";
    op_names[OP_SW] = "sw";
    op_names[OP_DIVU] = "divu";
    op_names[OP_REMU] = "remu";
    op_names[OP_SRL] = "srl";
    op_names[OP_SRAI] = "srai";
    op_names[OP_FLD] = "fld";
    op_names[OP_FSD] = "fsd";
    op_names[OP_FADD_D] = "fadd.d";
    op_names[OP_FSUB_D] = "fsub.d";
    op_names[OP_FMUL_D] = "fmul.d";
    op_names[OP_FDIV_D] = "fdiv.d";
    op_names[OP_FEQ_D] = "feq.d";
    op_names[OP_FLT_D] = "flt.d";
    op_names[OP_FLE_D] = "fle.d";
    op_names[OP_FMV_D_X] = "fmv.d.x";
    op_names[OP_FMV_X_D] = "fmv.x.d";
    op_names[OP_FCVT_D_L] = "fcvt.d.l";
    op_names[OP_FCVT_D_LU] = "fcvt.d.lu";
    op_names[OP_FCVT_L_D] = "fcvt.l.d";
    op_names[OP_FCVT_LU_D] = "fcvt.lu.d";
    op_names[OP_FNEG_D] = "fneg.d";
    op_names[OP_FMV_D] = "fmv.d";
    op_names[OP_CSRS] = "csrs";
    op_names[OP_BLT] = "blt";
    op_names[OP_BGE] = "bge";
    op_names[OP_BLTU] = "bltu";
    op_names[OP_BGEU] = "bgeu";
    op_names[OP_ANDI] = "andi";
    op_names[OP_ORI] = "ori";
    op_names[OP_SLTI] = "slti";
    op_names[OP_ADDW] = "addw";
    op_names[OP_SUBW] = "subw";
    op_names[OP_MULW] = "mulw";
    op_names[OP_DIVW] = "divw";
    op_names[OP_REMW] = "remw";
    op_names[OP_SLLW] = "sllw";
    op_names[OP_SRAW] = "sraw";
    op_names[OP_SLLIW] = "slliw";
    op_names[OP_SRAIW] = "sraiw";
    op_names[OP_LB] = "lb";
    op_names[OP_FLW] = "flw";
    op_names[OP_FSW] = "fsw";
    op_names[OP_FADD_S] = "fadd.s";
    op_names[OP_FSUB_S] = "fsub.s";
    op_names[OP_FMUL_S] = "fmul.s";
    op_names[OP_FDIV_S] = "fdiv.s";
    op_names[OP_FEQ_S] = "feq.s";
    op_names[OP_FLT_S] = "flt.s";
    op_names[OP_FLE_S] = "fle.s";
    op_names[OP_FMV_W_X] = "fmv.w.x";
    op_names[OP_FMV_X_W] = "fmv.x.w";
    op_names[OP_FCVT_S_L] = "fcvt.s.l";
    op_names[OP_FCVT_S_LU] = "fcvt.s.lu";
    op_names[OP_FCVT_L_S] = "fcvt.l.s";
    op_names[OP_FCVT_LU_S] = "fcvt.lu.s";
    op_names[OP_FNEG_S] = "fneg.s";
    op_names[OP_FMV_S] = "fmv.s";
    op_names[OP_FCVT_S_D] = "fcvt.s.d";
    op_names[OP_FCVT_D_S] = "fcvt.d.s";
    op_names[OP_FMADD_S] = "fmadd.s";
    op_names[OP_FMSUB_S] = "fmsub.s";
    op_names[OP_FNMSUB_S] = "fnmsub.s";
    op_names[OP_FNMADD_S] = "fnmadd.s";
    op_names[OP_FMADD_D] = "fmadd.d";
    op_names[OP_FMSUB_D] = "fmsub.d";
    op_names[OP_FNMSUB_D] = "fnmsub.d";
    op_names[OP_FNMADD_D] = "fnmadd.d";
    op_inited = 1;
}

static int op_lookup(char *name) {
    for (int i = 0; i < 112; i++)
        if (ds_streq(op_names[i], name))
            return i;
    return -1;
}

char *kosaba_out_name;  /* --out の名前。rt が読む (nori と同じ受け口) */

/* ================= エラー ================= */
static char *errmsg;
static int fail(char *msg) {
    errmsg = msg;
    return 0;
}

/* ================= 読んだものの置き場 ================= */
static char in_buf[1048576];   /* 入力 (.ias) の全文 */
static long in_len;
static long in_pos;
static char tok_buf[128];

/* 命令列 */
static int iop[40960];
static int ird[40960];
static int irs1[40960];
static int irs2[40960];
static long iimm[40960];
static char is_call[40960];    /* 呼び出しの jal の印 */
static int ninst;

/* 入口の情報 */
static int prefix_n;
static int has_entry;
static int asari_arch;         /* 0 = riscv64, 1 = arm64 */
static int a_inst_off[40961];  /* Arm64 各命令の展開先バイト位置 */
static int a_cur_off;
static int a_do_emit;

/* 呼び出しの注記 (来た順) */
static int call_site[8192];
static int call_kind[8192];    /* 1 = call、2 = callopt */
static int call_name[8192];    /* name_pool へのずれ */
static int ncall;

/* 住所作りの注記 (来た順) */
static int addr_site[8192];
static int addr_kind[8192];    /* 1 = addrstr、2 = var、
                                * 3 = arr、4 = func (v44) */
static int addr_name[8192];    /* var / arr の名前 (pool へのずれ) */
static long addr_val[8192];    /* addrstr のオフセット */
static int naddr;

/* 絶対アドレスの注記 (来た順) */
static int abs_site[256];
static long abs_val[256];
static int nabs;

/* データ側のレコード (来た順)。
 * 種類: f = func、d = decl、v = var、c = varc、
 * e = vare (extern 宣言のみ、未定義シンボル)、
 * a = arr、A = ainit (v40)、i = init、p = iptr、
 * F = fptr (v44、n1 は関数名の置き場) */
static char rec_kind[8192];
static char rec_local[8192];   /* ファイル範囲 static なら 1
                                * (v64。funcl 等のレコードで
                                * 運び、bind だけ変える) */
static int rec_local_flag;     /* add_rec への受け渡し */
static int rec_name[8192];     /* name_pool へのずれ */
static long rec_n1[8192];      /* func: 入口の命令番号、
                                * var/varc: 枠数、arr: オフセット、
                                * init: 値、iptr: 文字列の位置 */
static long rec_n2[8192];      /* func: 大きさ (命令数)、
                                * arr: バイト数 */
static int nrec;

/* undef (出す順序が最後なので分けて持つ) */
static int undef_name[1024];
static int nundef;

/* 関数ポインタ配列の初期値の注記 (v44、afref) */
static int af_arr[1024];       /* 配列名 (pool へのずれ) */
static long af_off[1024];      /* 節の中でのバイト位置 */
static int af_func[1024];      /* 関数名 (pool へのずれ) */
static int naf;

/* 文字列の実体と、名前の置き場 */
static char str_bytes[16384];
static int str_len;
static long arrays_n;
/* 配列の初期値のバイト列 (v40、ainit レコードの素通し) */
static char ainit_bytes[262144];
static int ainit_len;
static char name_pool[131072];
static int name_used;

static int put_name(char *s) {
    int off = name_used;
    int i = 0;
    while (s[i] != '\0') {
        if (name_used >= 131072)
            return -1;
        name_pool[name_used] = s[i];
        name_used++;
        i++;
    }
    if (name_used >= 131072)
        return -1;
    name_pool[name_used] = '\0';
    name_used++;
    return off;
}

/* ================= 読む道具 (nori と同じ作り) ================= */
static void skip_space(void) {
    while (in_pos < in_len) {
        char c = in_buf[in_pos];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
            break;
        in_pos++;
    }
}

static void read_tok(void) {
    skip_space();
    int n = 0;
    while (in_pos < in_len) {
        char c = in_buf[in_pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            break;
        if (n < 127)
            tok_buf[n++] = c;
        in_pos++;
    }
    tok_buf[n] = '\0';
}

static int expect_tok(char *want) {
    read_tok();
    if (!ds_streq(tok_buf, want))
        return fail("入力の形が違います");
    return 1;
}

static long read_num(void) {
    read_tok();
    long v = 0;
    int i = 0;
    int neg = 0;
    if (tok_buf[0] == '-') {
        neg = 1;
        i = 1;
    }
    while (tok_buf[i] >= '0' && tok_buf[i] <= '9') {
        v = v * 10 + (tok_buf[i] - '0');
        i++;
    }
    return neg ? -v : v;
}

/* 16進数のバイト列を n バイト読む (nori と同じ) */
static int read_hex_bytes(char *pool, int *used, int max, long n) {
    for (long i = 0; i < n; i++) {
        int hi = -1;
        int lo = -1;
        while (hi < 0) {
            if (in_pos >= in_len)
                return fail("16進数が途中で終わっています");
            char c = in_buf[in_pos++];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                continue;
            hi = ds_hexval(c);
            if (hi < 0)
                return fail("16進数でない文字があります");
        }
        while (lo < 0) {
            if (in_pos >= in_len)
                return fail("16進数が途中で終わっています");
            char c = in_buf[in_pos++];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                continue;
            lo = ds_hexval(c);
            if (lo < 0)
                return fail("16進数でない文字があります");
        }
        if (*used >= max)
            return fail("置き場が足りません");
        pool[*used] = (char)(hi * 16 + lo);
        *used = *used + 1;
    }
    return 1;
}

/* ================= 入力を読む ================= */
static int add_rec(int kind, char *name, long n1, long n2) {
    if (nrec >= MAX_REC)
        return fail("レコードが多すぎます");
    int off = put_name(name);
    if (off < 0)
        return fail("名前の置き場が足りません");
    rec_kind[nrec] = (char)kind;
    rec_local[nrec] = (char)rec_local_flag;
    rec_local_flag = 0;
    rec_name[nrec] = off;
    rec_n1[nrec] = n1;
    rec_n2[nrec] = n2;
    nrec++;
    return 1;
}

static int read_input(char *path) {
    /* 名前の退避場所。iwac のローカルは関数単位で
     * 名前が付くので、分岐ごとに宣言せず1つを使い回す */
    char nm[128];
    int fd = open(path, 0);
    if (fd < 0)
        return fail("ファイルが開けません");
    in_len = 0;
    for (;;) {
        long r = read(fd, in_buf + in_len, 1048576 - in_len);
        if (r < 0) {
            close(fd);
            return fail("ファイルが読めません");
        }
        if (r == 0)
            break;
        in_len += r;
        if (in_len >= 1048576) {
            close(fd);
            return fail("入力が大きすぎます");
        }
    }
    close(fd);
    in_pos = 0;

    if (!expect_tok("asari"))
        return 0;
    if (read_num() != 1)
        return fail("asari の版が違います");
    if (!expect_tok("target"))
        return 0;
    read_tok();  /* kosaba (今は1つだけ) */

    for (;;) {
        read_tok();
        if (tok_buf[0] == '\0')
            return fail("end がありません");
        if (ds_streq(tok_buf, "end"))
            break;
        if (ds_streq(tok_buf, "arch")) {
            read_tok();
            asari_arch = ds_streq(tok_buf, "arm64") ? 1 : 0;
        } else if (ds_streq(tok_buf, "prefix")) {
            prefix_n = (int)read_num();
        } else if (ds_streq(tok_buf, "flush")) {
            read_num();  /* 振り分けは書き手が済ませている */
        } else if (ds_streq(tok_buf, "entry")) {
            has_entry = (int)read_num();
        } else if (ds_streq(tok_buf, "i")) {
            if (ninst >= MAX_INST)
                return fail("命令が多すぎます");
            read_tok();
            int op = op_lookup(tok_buf);
            if (op < 0)
                return fail("知らない op です");
            iop[ninst] = op;
            ird[ninst] = (int)read_num();
            irs1[ninst] = (int)read_num();
            irs2[ninst] = (int)read_num();
            iimm[ninst] = read_num();
            ninst++;
        } else if (ds_streq(tok_buf, "call") ||
                   ds_streq(tok_buf, "callopt")) {
            if (ncall >= MAX_CALL)
                return fail("call 注記が多すぎます");
            int kind = ds_streq(tok_buf, "call") ? 1 : 2;
            call_site[ncall] = (int)read_num();
            read_tok();
            int off = put_name(tok_buf);
            if (off < 0)
                return fail("名前の置き場が足りません");
            call_kind[ncall] = kind;
            call_name[ncall] = off;
            if (call_site[ncall] >= 0 && call_site[ncall] < MAX_INST)
                is_call[call_site[ncall]] = 1;
            ncall++;
        } else if (ds_streq(tok_buf, "addrstr")) {
            if (naddr >= MAX_ADDR)
                return fail("addr 注記が多すぎます");
            addr_site[naddr] = (int)read_num();
            addr_kind[naddr] = 1;
            addr_val[naddr] = read_num();
            naddr++;
        } else if (ds_streq(tok_buf, "addr")) {
            if (naddr >= MAX_ADDR)
                return fail("addr 注記が多すぎます");
            addr_site[naddr] = (int)read_num();
            read_tok();
            if (ds_streq(tok_buf, "var"))
                addr_kind[naddr] = 2;
            else if (ds_streq(tok_buf, "func"))
                addr_kind[naddr] = 4;
            else
                addr_kind[naddr] = 3;
            read_tok();
            int off = put_name(tok_buf);
            if (off < 0)
                return fail("名前の置き場が足りません");
            addr_name[naddr] = off;
            naddr++;
        } else if (ds_streq(tok_buf, "addabs")) {
            if (nabs >= MAX_ABS)
                return fail("addabs 注記が多すぎます");
            abs_site[nabs] = (int)read_num();
            abs_val[nabs] = read_num();
            nabs++;
        } else if (ds_streq(tok_buf, "strings")) {
            long n = read_num();
            str_len = 0;
            if (!read_hex_bytes(str_bytes, &str_len, 16384, n))
                return 0;
        } else if (ds_streq(tok_buf, "arrays")) {
            arrays_n = read_num();
        } else if (ds_streq(tok_buf, "func") ||
                   ds_streq(tok_buf, "funcl")) {
            rec_local_flag = ds_streq(tok_buf, "funcl");
            read_tok();
            ds_strcpy(nm, tok_buf);
            long e = read_num();
            long sz = read_num();
            if (!add_rec('f', nm, e, sz))
                return 0;
        } else if (ds_streq(tok_buf, "decl") ||
                   ds_streq(tok_buf, "decll")) {
            rec_local_flag = ds_streq(tok_buf, "decll");
            read_tok();
            if (!add_rec('d', tok_buf, 0, 0))
                return 0;
        } else if (ds_streq(tok_buf, "var") ||
                   ds_streq(tok_buf, "varc") ||
                   ds_streq(tok_buf, "varl") ||
                   ds_streq(tok_buf, "varcl") ||
                   ds_streq(tok_buf, "vare")) {
            int kind = (ds_streq(tok_buf, "var") ||
                        ds_streq(tok_buf, "varl")) ? 'v' :
                       ds_streq(tok_buf, "vare") ? 'e' : 'c';
            rec_local_flag = (ds_streq(tok_buf, "varl") ||
                              ds_streq(tok_buf, "varcl"));
            read_tok();
            ds_strcpy(nm, tok_buf);
            long slots = read_num();
            if (!add_rec(kind, nm, slots, 0))
                return 0;
        } else if (ds_streq(tok_buf, "arr") ||
                   ds_streq(tok_buf, "arrl")) {
            rec_local_flag = ds_streq(tok_buf, "arrl");
            read_tok();
            ds_strcpy(nm, tok_buf);
            long off = read_num();
            long bytes = read_num();
            if (!add_rec('a', nm, off, bytes))
                return 0;
        } else if (ds_streq(tok_buf, "ainit")) {
            /* 配列の初期値 (v40): バイト列を貯めて、
             * レコードには置き場と長さを控える */
            read_tok();
            ds_strcpy(nm, tok_buf);
            long n = read_num();
            int astart = ainit_len;
            if (!read_hex_bytes(ainit_bytes, &ainit_len, 262144, n))
                return 0;
            if (!add_rec('A', nm, astart, n))
                return 0;
        } else if (ds_streq(tok_buf, "init")) {
            read_tok();
            ds_strcpy(nm, tok_buf);
            long v = read_num();
            if (!add_rec('i', nm, v, 0))
                return 0;
        } else if (ds_streq(tok_buf, "iptr")) {
            read_tok();
            ds_strcpy(nm, tok_buf);
            if (!expect_tok("str"))
                return 0;
            long off = read_num();
            if (!add_rec('p', nm, off, 0))
                return 0;
        } else if (ds_streq(tok_buf, "fptr")) {
            /* 関数へのポインタの初期値 (v44) */
            read_tok();
            ds_strcpy(nm, tok_buf);
            if (!expect_tok("func"))
                return 0;
            read_tok();
            int off = put_name(tok_buf);
            if (off < 0)
                return fail("名前の置き場が足りません");
            if (!add_rec('F', nm, off, 0))
                return 0;
        } else if (ds_streq(tok_buf, "afref")) {
            /* 関数ポインタ配列の初期値の要素 (v44) */
            if (naf >= 1024)
                return fail("afref 注記が多すぎます");
            read_tok();
            int aoff = put_name(tok_buf);
            if (aoff < 0)
                return fail("名前の置き場が足りません");
            af_arr[naf] = aoff;
            af_off[naf] = read_num();
            read_tok();
            int foff = put_name(tok_buf);
            if (foff < 0)
                return fail("名前の置き場が足りません");
            af_func[naf] = foff;
            naf++;
        } else if (ds_streq(tok_buf, "undef")) {
            if (nundef >= MAX_UNDEF)
                return fail("undef が多すぎます");
            read_tok();
            int off = put_name(tok_buf);
            if (off < 0)
                return fail("名前の置き場が足りません");
            undef_name[nundef] = off;
            nundef++;
        } else {
            return fail("知らないレコードです");
        }
    }
    return 1;
}

/* ================= 符号化 =================
 * iwac 本体の encode_inst (src/04-encode.c) の移植。
 * 違いは2つだけ:
 * - 計算は long で行い、最後に32ビットに丸める
 *   (本体は unsigned int の回り込みに頼っている)
 * - 呼び出しの jal は「オフセット 0」で符号化する
 *   (本体のオブジェクト書き手が揃えた正規形。
 *   doc/asari.md) */
static long encode_inst(int i) {
    int op = iop[i];
    long rd = ird[i];
    long rs1 = irs1[i];
    long rs2 = irs2[i];
    long imm = iimm[i];
    long w = 0;

    if (op == OP_JAL && is_call[i])
        imm = i;  /* 呼び出しの穴: オフセット 0 が正規形 */
    if (op == OP_LUI) {
        w = (imm << 12) | (rd << 7) | 0x37;
    } else if (op == OP_ADDI) {
        w = (imm << 20) | (rs1 << 15) | (rd << 7) | 0x13;
    } else if (op == OP_ADDIW) {
        w = (imm << 20) | (rs1 << 15) | (rd << 7) | 0x1B;
    } else if (op == OP_SLLI) {
        w = ((imm & 63) << 20) | (rs1 << 15) | (1 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_SRLI) {
        w = ((imm & 63) << 20) | (rs1 << 15) | (5 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_SRAI) {
        w = ((0x400 | (imm & 63)) << 20) | (rs1 << 15) |
            (5 << 12) | (rd << 7) | 0x13;
    } else if (op == OP_ADD) {
        w = (rs2 << 20) | (rs1 << 15) | (rd << 7) | 0x33;
    } else if (op == OP_SUB) {
        w = (0x20 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x33;
    } else if (op == OP_ADDW) {
        w = (rs2 << 20) | (rs1 << 15) | (rd << 7) | 0x3B;
    } else if (op == OP_SUBW) {
        w = (0x20 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x3B;
    } else if (op == OP_MULW) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x3B;
    } else if (op == OP_DIVW) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (4 << 12) | (rd << 7) | 0x3B;
    } else if (op == OP_REMW) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (6 << 12) | (rd << 7) | 0x3B;
    } else if (op == OP_SLLW) {
        w = (rs2 << 20) | (rs1 << 15) | (1 << 12) |
            (rd << 7) | 0x3B;
    } else if (op == OP_SRAW) {
        w = (0x20 << 25) | (rs2 << 20) | (rs1 << 15) |
            (5 << 12) | (rd << 7) | 0x3B;
    } else if (op == OP_SLLIW) {
        w = ((imm & 31) << 20) | (rs1 << 15) | (1 << 12) |
            (rd << 7) | 0x1B;
    } else if (op == OP_SRAIW) {
        w = ((0x400 | (imm & 31)) << 20) | (rs1 << 15) |
            (5 << 12) | (rd << 7) | 0x1B;
    } else if (op == OP_AND) {
        w = (rs2 << 20) | (rs1 << 15) | (7 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_OR) {
        w = (rs2 << 20) | (rs1 << 15) | (6 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_XOR) {
        w = (rs2 << 20) | (rs1 << 15) | (4 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_SLL) {
        w = (rs2 << 20) | (rs1 << 15) | (1 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_SRA) {
        w = (0x20 << 25) | (rs2 << 20) | (rs1 << 15) |
            (5 << 12) | (rd << 7) | 0x33;
    } else if (op == OP_SRL) {
        w = (rs2 << 20) | (rs1 << 15) | (5 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_MUL) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x33;
    } else if (op == OP_DIV) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (4 << 12) | (rd << 7) | 0x33;
    } else if (op == OP_DIVU) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (5 << 12) | (rd << 7) | 0x33;
    } else if (op == OP_REM) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (6 << 12) | (rd << 7) | 0x33;
    } else if (op == OP_REMU) {
        w = (1 << 25) | (rs2 << 20) | (rs1 << 15) |
            (7 << 12) | (rd << 7) | 0x33;
    } else if (op == OP_SLT) {
        w = (rs2 << 20) | (rs1 << 15) | (2 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_SLTU) {
        w = (rs2 << 20) | (rs1 << 15) | (3 << 12) |
            (rd << 7) | 0x33;
    } else if (op == OP_XORI) {
        w = (imm << 20) | (rs1 << 15) | (4 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_SLTIU) {
        w = (imm << 20) | (rs1 << 15) | (3 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_ANDI) {
        w = (imm << 20) | (rs1 << 15) | (7 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_ORI) {
        w = (imm << 20) | (rs1 << 15) | (6 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_SLTI) {
        w = (imm << 20) | (rs1 << 15) | (2 << 12) |
            (rd << 7) | 0x13;
    } else if (op == OP_SB) {
        w = ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) |
            ((imm & 31) << 7) | 0x23;
    } else if (op == OP_SH || op == OP_SW) {
        long f3 = op == OP_SH ? 1 : 2;
        w = ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) |
            (f3 << 12) | ((imm & 31) << 7) | 0x23;
    } else if (op == OP_SD) {
        w = ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) |
            (3 << 12) | ((imm & 31) << 7) | 0x23;
    } else if (op == OP_LBU || op == OP_LB) {
        long f3 = op == OP_LBU ? 4 : 0;
        w = (imm << 20) | (rs1 << 15) | (f3 << 12) |
            (rd << 7) | 0x03;
    } else if (op == OP_LH || op == OP_LHU || op == OP_LW ||
               op == OP_LWU) {
        long f3 = op == OP_LH ? 1 : op == OP_LW ? 2 :
                  op == OP_LHU ? 5 : 6;
        w = (imm << 20) | (rs1 << 15) | (f3 << 12) |
            (rd << 7) | 0x03;
    } else if (op == OP_LD) {
        w = (imm << 20) | (rs1 << 15) | (3 << 12) |
            (rd << 7) | 0x03;
    } else if (op == OP_AUIPC) {
        w = (imm << 12) | (rd << 7) | 0x17;
    } else if (op == OP_JALR) {
        w = (imm << 20) | (rs1 << 15) | (rd << 7) | 0x67;
    } else if (op == OP_BEQ || op == OP_BNE || op == OP_BLT ||
               op == OP_BGE || op == OP_BLTU || op == OP_BGEU) {
        long off = (imm - i) * 4;
        long f3 = 0;
        if (op == OP_BNE)
            f3 = 1;
        else if (op == OP_BLT)
            f3 = 4;
        else if (op == OP_BGE)
            f3 = 5;
        else if (op == OP_BLTU)
            f3 = 6;
        else if (op == OP_BGEU)
            f3 = 7;
        w = (((off >> 12) & 1) << 31) | (((off >> 5) & 0x3f) << 25) |
            (rs2 << 20) | (rs1 << 15) | (f3 << 12) |
            (((off >> 1) & 0xf) << 8) | (((off >> 11) & 1) << 7) |
            0x63;
    } else if (op == OP_JAL) {
        long off = (imm - i) * 4;
        w = (((off >> 20) & 1) << 31) | (((off >> 1) & 0x3ff) << 21) |
            (((off >> 11) & 1) << 20) | (((off >> 12) & 0xff) << 12) |
            (rd << 7) | 0x6f;
    } else if (op == OP_ECALL) {
        w = 0x73;
    } else if (op == OP_FLD) {
        /* fld (v46): 本体の符号化と同じ並び */
        w = (imm << 20) | (rs1 << 15) | (3 << 12) |
            (rd << 7) | 0x07;
    } else if (op == OP_FSD) {
        w = ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) |
            (3 << 12) | ((imm & 31) << 7) | 0x27;
    } else if (op == OP_FADD_D || op == OP_FSUB_D ||
               op == OP_FMUL_D || op == OP_FDIV_D) {
        long f7 = op == OP_FADD_D ? 1 : op == OP_FSUB_D ? 5 :
                  op == OP_FMUL_D ? 9 : 0x0D;
        w = (f7 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x53;
    } else if (op == OP_FEQ_D || op == OP_FLT_D ||
               op == OP_FLE_D) {
        long f3 = op == OP_FLE_D ? 0 : op == OP_FLT_D ? 1 : 2;
        w = (0x51 << 25) | (rs2 << 20) | (rs1 << 15) |
            (f3 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FMV_D_X) {
        w = (0x79 << 25) | (rs1 << 15) | (rd << 7) | 0x53;
    } else if (op == OP_FMV_X_D) {
        w = (0x71 << 25) | (rs1 << 15) | (rd << 7) | 0x53;
    } else if (op == OP_FCVT_D_L || op == OP_FCVT_D_LU) {
        long src = op == OP_FCVT_D_L ? 2 : 3;
        w = (0x69 << 25) | (src << 20) | (rs1 << 15) |
            (rd << 7) | 0x53;
    } else if (op == OP_FCVT_L_D || op == OP_FCVT_LU_D) {
        long dst = op == OP_FCVT_L_D ? 2 : 3;
        w = (0x61 << 25) | (dst << 20) | (rs1 << 15) |
            (1 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FNEG_D || op == OP_FMV_D) {
        long f3 = op == OP_FNEG_D ? 1 : 0;
        w = (0x11 << 25) | (rs2 << 20) | (rs1 << 15) |
            (f3 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FLW) {
        w = (imm << 20) | (rs1 << 15) | (2 << 12) |
            (rd << 7) | 0x07;
    } else if (op == OP_FSW) {
        w = ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) |
            (2 << 12) | ((imm & 31) << 7) | 0x27;
    } else if (op == OP_FADD_S || op == OP_FSUB_S ||
               op == OP_FMUL_S || op == OP_FDIV_S) {
        long f7 = op == OP_FADD_S ? 0 : op == OP_FSUB_S ? 4 :
                  op == OP_FMUL_S ? 8 : 0x0C;
        w = (f7 << 25) | (rs2 << 20) | (rs1 << 15) |
            (rd << 7) | 0x53;
    } else if (op == OP_FEQ_S || op == OP_FLT_S ||
               op == OP_FLE_S) {
        long f3 = op == OP_FLE_S ? 0 : op == OP_FLT_S ? 1 : 2;
        w = (0x50 << 25) | (rs2 << 20) | (rs1 << 15) |
            (f3 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FMV_W_X) {
        w = (0x78 << 25) | (rs1 << 15) | (rd << 7) | 0x53;
    } else if (op == OP_FMV_X_W) {
        w = (0x70 << 25) | (rs1 << 15) | (rd << 7) | 0x53;
    } else if (op == OP_FCVT_S_L || op == OP_FCVT_S_LU) {
        long src = op == OP_FCVT_S_L ? 2 : 3;
        w = (0x68 << 25) | (src << 20) | (rs1 << 15) |
            (rd << 7) | 0x53;
    } else if (op == OP_FCVT_L_S || op == OP_FCVT_LU_S) {
        long dst = op == OP_FCVT_L_S ? 2 : 3;
        w = (0x60 << 25) | (dst << 20) | (rs1 << 15) |
            (1 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FNEG_S || op == OP_FMV_S) {
        long f3 = op == OP_FNEG_S ? 1 : 0;
        w = (0x10 << 25) | (rs2 << 20) | (rs1 << 15) |
            (f3 << 12) | (rd << 7) | 0x53;
    } else if (op == OP_FCVT_S_D) {
        w = (0x20 << 25) | (1 << 20) | (rs1 << 15) |
            (rd << 7) | 0x53;
    } else if (op == OP_FCVT_D_S) {
        w = (0x21 << 25) | (rs1 << 15) | (rd << 7) | 0x53;
    } else if (op >= OP_FMADD_S && op <= OP_FNMADD_D) {
        long fmt = op >= OP_FMADD_D ? 1 : 0;
        long opc = (op == OP_FMADD_S || op == OP_FMADD_D) ? 0x43 :
                   (op == OP_FMSUB_S || op == OP_FMSUB_D) ? 0x47 :
                   (op == OP_FNMSUB_S || op == OP_FNMSUB_D) ? 0x4B : 0x4F;
        w = ((imm & 31) << 27) | (fmt << 25) | (rs2 << 20) |
            (rs1 << 15) | (rd << 7) | opc;
    } else if (op == OP_CSRS) {
        w = (imm << 20) | (rs1 << 15) | (2 << 12) | 0x73;
    } else {
        /* OP_WFI */
        w = 0x10500073;
    }
    return w & 0xffffffff;
}

/* ================= 書く道具 =================
 * 出力は小さな置き場に溜めて write で流す
 * (iwac 本体の obj_* と同じ字面になるよう揃える) */
static char obuf[8192];
static int olen;

static void oflush(void) {
    if (olen > 0) {
        write(1, obuf, olen);
        olen = 0;
    }
}

static void out_ch(int c) {
    if (olen >= 8192)
        oflush();
    obuf[olen] = (char)c;
    olen++;
}

/* ================= ELF の書き道具 =================
 * 出力先は out_ch と共通で、こちらは書いたバイト数を
 * 数える (置き場所の計算に使う)。iwac 本体の ebyte
 * 系 (src/04-encode.c) の移植 */
static long eoff;

static void ebyte(int b) {
    out_ch(b);
    eoff++;
}

static void eu16(int v) {
    ebyte(v & 0xff);
    ebyte((v >> 8) & 0xff);
}

static void eu32(long v) {
    ebyte((int)(v & 0xff));
    ebyte((int)((v >> 8) & 0xff));
    ebyte((int)((v >> 16) & 0xff));
    ebyte((int)((v >> 24) & 0xff));
}

static void eu64(long v) {
    for (int k = 0; k < 8; k++)
        ebyte((int)((v >> (k * 8)) & 0xff));
}

static void epad8(void) {
    while (eoff % 8 != 0)
        ebyte(0);
}

static void ebytes(char *p, long n) {
    for (long i = 0; i < n; i++)
        ebyte(p[i] & 0xff);
}

/* ================= AArch64 エンコーダ (src/04b-arm64.c と対) ================= */
/* mode 0: raw, 1: R, 2: I12, 3: U, 4: LDUR/STUR, 5: 32bit定数ロード */
static void a_enc(int mode, unsigned int b, int d, int n, int m) {
    if (mode == 5) {
        long v = (long)m;
        int lo = (int)(v & 0xFFFFL);
        int hi = (int)((v >> 16) & 0xFFFFL);
        if (v >= 0 && v <= 65535L) { a_enc(3, 0xD2800000u, d, lo, 0); return; }
        if (v < 0 && v >= -65536L) { a_enc(3, 0x92800000u, d, (~lo) & 0xFFFF, 0); return; }
        if (v >= 0) {
            if (lo == 0) a_enc(3, 0xD2A00000u, d, hi, 0);
            else { a_enc(3, 0xD2800000u, d, lo, 0); a_enc(3, 0xF2A00000u, d, hi, 0); }
        } else {
            a_enc(3, 0x92A00000u, d, (~hi) & 0xFFFF, 0);
            if (lo != 0xFFFF) a_enc(3, 0xF2800000u, d, lo, 0);
        }
        return;
    }
    unsigned int w = b;
    if (mode == 1) w = b | ((unsigned int)m << 16) | ((unsigned int)n << 5) | (unsigned int)d;
    else if (mode == 2) w = b | ((unsigned int)m << 10) | ((unsigned int)n << 5) | (unsigned int)d;
    else if (mode == 3) w = b | ((unsigned int)n << 5) | (unsigned int)d;
    else if (mode == 4) w = b | (((unsigned int)m & 0x1FFu) << 12) | ((unsigned int)n << 5) | (unsigned int)d;
    if (a_do_emit) eu32((long)w);
    a_cur_off = a_cur_off + 4;
}

static void a_mem_op(unsigned int uop, int rt, int rn, int is_sp, int imm) {
    unsigned int sop = uop + 0x01000000u;
    int shift = (int)((uop >> 30) & 3u);
    if (imm >= -256 && imm <= 255) { a_enc(4, uop, rt, rn, imm); return; }
    if (imm >= 0 && (imm & ((1 << shift) - 1)) == 0 && (imm >> shift) < 4096) {
        a_enc(2, sop, rt, rn, imm >> shift);
        return;
    }
    if (imm > -4096 && imm < 4096)
        a_enc(2, imm >= 0 ? 0x91000000u : 0xD1000000u, 16, rn, imm >= 0 ? imm : -imm);
    else {
        a_enc(5, 0u, 16, 0, imm);
        a_enc(1, is_sp ? 0x8B206000u : 0x8B000000u, 16, rn, 16);
    }
    a_enc(3, sop, rt, 16, 0);
}

/* 仮想 FP レジスタ番号 → AArch64 V0..V31 (04b-arm64.c arm_freg と一致、AAPCS64 §6.1.2) */
static int a_freg(int r) {
    r = r & 31;
    if (r >= 18 && r <= 23) return r - 8;
    if (r >= 10 && r <= 15) return r + 8;
    return r;
}

static int a_emit_inst(int i) {
    int op = iop[i];
    int rd = ird[i];
    int rs1 = irs1[i];
    int rs2 = irs2[i];
    int imm = (int)iimm[i];
    char *rm = "BABBB,-.@6#$%&'()*789:;<=>?5/012";
    char *ks = "0011504080540001110301111008004444551010679999000:;::;;<<088883302222022004679999000:;::;;<<<<========";
    int ard = (rm[rd & 31] & 0xff) - 35;
    int an = (rm[rs1 & 31] & 0xff) - 35;
    int am = (rm[rs2 & 31] & 0xff) - 35;
    int k = (ks[op] & 0xff) - 48;
    unsigned int b = 0u;

    if (k > 0) {
        char *bs =
            "00000000000000008b000000cb000000380000000000000038400000000000000000000000000000"
            "f8000000f84000000000000000000000000000008a0000009b007c009ac00c0000000000ca000000"
            "000000009ac020009ac02800aa000000ca0000000000000000000000000000010000000000000000"
            "7880000078400000b8800000b840000078000000b80000009ac00800000000009ac0240000000000"
            "fc400000fc0000001e6028001e6038001e6008001e6018000000000000000000000000009e670000"
            "9e6600009e6200009e6300009e7800009e7900001e6140001e604000000000000000000b0000000a"
            "00000003000000028a000000aa000000000000000b0000004b0000001b007c001ac00c0000000000"
            "1ac020001ac02800000000000000000038800000bc400000bc0000001e2028001e2038001e200800"
            "1e2018000000000000000000000000001e2700001e2600009e2200009e2300009e3800009e390000"
            "1e2140001e2040001e6240001e22c000"
            "1f0000001f2080001f0080001f2000001f4000001f6080001f4080001f600000";
        for (int j = 0; j < 8; j++)
            b = (b << 4) | (unsigned int)ds_hexval(bs[op * 8 + j]);
        if (k == 1) a_enc(1, b, ard, an, am);
        else if (k == 2) {
            a_enc(1, b, ard, an, am);
            if (rd != 0) a_enc(3, 0x93407C00u, ard, ard, 0);
        } else if (k == 3) {
            a_enc(5, 0u, 16, 0, imm);
            a_enc(1, b, ard, an, 16);
        } else if (k <= 7) {
            int rt = k == 4 ? ard : (k == 5 ? am : (k == 6 ? a_freg(rd) : a_freg(rs2)));
            a_mem_op(b, rt, rs1 == 2 ? 31 : an, rs1 == 2, imm);
        } else if (k == 8) {
            int off = a_do_emit ? (a_inst_off[imm] - (a_cur_off + 4)) : 0;
            a_enc(1, 0xEB00001Fu, 31, an, am);
            a_enc(0, 0x54000000u | ((((unsigned int)(off >> 2)) & 0x7FFFFu) << 5) | b, 0, 0, 0);
        } else if (k == 9) a_enc(1, b, a_freg(rd), a_freg(rs1), a_freg(rs2));
        else if (k == 10) a_enc(3, b, a_freg(rd), an, 0);
        else if (k == 11) a_enc(3, b, ard, a_freg(rs1), 0);
        else if (k == 12) a_enc(3, b, a_freg(rd), a_freg(rs1), 0);
        else a_enc(0, b | ((unsigned int)a_freg(rs2) << 16) |
                   ((unsigned int)a_freg(imm) << 10) |
                   ((unsigned int)a_freg(rs1) << 5) | (unsigned int)a_freg(rd), 0, 0, 0);
        return 1;
    }

    if (op == OP_AUIPC) {
        int tmp = rd == 2 ? 16 : ard;
        a_enc(3, 0x90000000u, tmp, 0, 0);
        if (!a_do_emit && i + 1 < ninst) a_inst_off[i + 1] = a_cur_off;
        a_enc(3, 0x91000000u, rd == 2 ? 31 : ard, tmp, 0);
        return 2;
    }
    if (op == OP_LUI) {
        if (rd == 0) a_enc(0, 0xD503201Fu, 0, 0, 0);
        else a_enc(5, 0u, ard, 0, (int)((unsigned int)imm << 12));
        return 1;
    }
    if (op == OP_ADDI || op == OP_ADDIW) {
        int isw = op == OP_ADDIW;
        if (rd == 0) a_enc(0, 0xD503201Fu, 0, 0, 0);
        else if (rs1 == 0) a_enc(5, 0u, ard, 0, imm);
        else if (isw && imm == 0) a_enc(3, 0x93407C00u, ard, an, 0);
        else if (!isw && imm == 0 && rd != 2 && rs1 != 2)
            a_enc(1, 0xAA0003E0u, ard, 31, an);
        else {
            int dr = (!isw && rd == 2) ? 31 : ard;
            int sr = (!isw && rs1 == 2) ? 31 : an;
            if (imm > -4096 && imm < 4096)
                a_enc(2, imm >= 0 ? (isw ? 0x11000000u : 0x91000000u)
                                  : (isw ? 0x51000000u : 0xD1000000u),
                      dr, sr, imm >= 0 ? imm : -imm);
            else {
                a_enc(5, 0u, 16, 0, imm);
                a_enc(1, isw ? 0x0B000000u : ((rd == 2 || rs1 == 2) ? 0x8B206000u : 0x8B000000u),
                      dr, sr, 16);
            }
            if (isw) a_enc(3, 0x93407C00u, ard, ard, 0);
        }
        return 1;
    }
    if (op == OP_SLLI || op == OP_SRLI || op == OP_SRAI ||
        op == OP_SLLIW || op == OP_SRAIW) {
        if (rd == 0) { a_enc(0, 0xD503201Fu, 0, 0, 0); return 1; }
        int isw = (op == OP_SLLIW || op == OP_SRAIW);
        int sh = imm & (isw ? 31 : 63);
        if (op == OP_SLLI || op == OP_SLLIW) {
            if (sh == 0)
                a_enc(isw ? 3 : 1, isw ? 0x93407C00u : 0xAA0003E0u,
                      ard, isw ? an : 31, isw ? 0 : an);
            else {
                int w = isw ? 32 : 64;
                a_enc(0, (isw ? 0x53000000u : 0xD3400000u) |
                      ((unsigned int)(w - sh) << 16) |
                      ((unsigned int)(w - 1 - sh) << 10) |
                      ((unsigned int)an << 5) | (unsigned int)ard, 0, 0, 0);
                if (isw) a_enc(3, 0x93407C00u, ard, ard, 0);
            }
        } else {
            a_enc(1, op == OP_SRLI ? 0xD340FC00u :
                     (op == OP_SRAI ? 0x9340FC00u : 0x13007C00u), ard, an, sh);
            if (isw) a_enc(3, 0x93407C00u, ard, ard, 0);
        }
        return 1;
    }
    if (op == OP_REM || op == OP_REMU || op == OP_REMW) {
        int isw = op == OP_REMW;
        a_enc(1, isw ? 0x1AC00C00u : (op == OP_REM ? 0x9AC00C00u : 0x9AC00800u),
              16, an, am);
        a_enc(0, (isw ? 0x1B008000u : 0x9B008000u) | ((unsigned int)am << 16) |
              ((unsigned int)an << 10) | (16u << 5) | (unsigned int)ard, 0, 0, 0);
        if (isw && rd != 0) a_enc(3, 0x93407C00u, ard, ard, 0);
        return 1;
    }
    if (op == OP_SLT || op == OP_SLTU || op == OP_SLTI || op == OP_SLTIU ||
        op == OP_FEQ_D || op == OP_FLT_D || op == OP_FLE_D ||
        op == OP_FEQ_S || op == OP_FLT_S || op == OP_FLE_S) {
        unsigned int inv = 2u;
        if (op == OP_SLT || op == OP_SLTI) inv = 10u;
        else if (op == OP_FEQ_D || op == OP_FEQ_S) inv = 1u;
        else if (op == OP_FLT_D || op == OP_FLT_S) inv = 5u;
        else if (op == OP_FLE_D || op == OP_FLE_S) inv = 8u;
        if (op == OP_FEQ_D || op == OP_FLT_D || op == OP_FLE_D)
            a_enc(1, 0x1E602000u, 0, a_freg(rs1), a_freg(rs2));
        else if (op == OP_FEQ_S || op == OP_FLT_S || op == OP_FLE_S)
            a_enc(1, 0x1E202000u, 0, a_freg(rs1), a_freg(rs2));
        else {
            int rhs = am;
            if (op == OP_SLTI || op == OP_SLTIU) { a_enc(5, 0u, 16, 0, imm); rhs = 16; }
            a_enc(1, 0xEB00001Fu, 31, an, rhs);
        }
        a_enc(0, 0x9A9F07E0u | (inv << 12) | (unsigned int)ard, 0, 0, 0);
        return 1;
    }
    if (op == OP_JAL) {
        unsigned int base = rd == 0 ? 0x14000000u : 0x94000000u;
        int off = (!is_call[i] && a_do_emit) ? (a_inst_off[imm] - a_cur_off) : 0;
        a_enc(0, base | (((unsigned int)(off >> 2)) & 0x03FFFFFFu), 0, 0, 0);
        return 1;
    }
    if (op == OP_JALR) {
        if (rd == 0 && rs1 == 1 && imm == 0) a_enc(0, 0xD65F03C0u, 0, 0, 0);
        else a_enc(3, rd != 0 ? 0xD63F0000u : 0xD61F0000u, 0, an, 0);
        return 1;
    }
    if (op == OP_ECALL) {
        a_enc(0, 0xAA0703E8u, 0, 0, 0);
        a_enc(0, 0xD4000001u, 0, 0, 0);
        return 1;
    }
    a_enc(0, op == OP_CSRS ? 0xD503201Fu : 0xD503203Fu, 0, 0, 0);
    return 1;
}

static void a_measure_all(void) {
    a_do_emit = 0;
    a_cur_off = 0;
    for (int i = 0; i < ninst; ) {
        a_inst_off[i] = a_cur_off;
        i = i + a_emit_inst(i);
    }
    a_inst_off[ninst] = a_cur_off;
}

static void a_emit_range(int start) {
    a_do_emit = 1;
    a_cur_off = a_inst_off[start];
    for (int i = start; i < ninst; )
        i = i + a_emit_inst(i);
}

/* ================= レコードの数えと検索 =================
 * ELF のシンボル表は「関数は名簿の順、変数は枠の順、
 * 配列は名簿の順」で並ぶ。レコードはその順で届いて
 * いるので、種類ごとに数えれば順位が分かる */
static int cnt_func(void) {
    int n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'f' || rec_kind[r] == 'd')
            n++;
    return n;
}

static int cnt_var(void) {
    int n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'v' || rec_kind[r] == 'c' ||
            rec_kind[r] == 'e')
            n++;
    return n;
}

static int cnt_arr(void) {
    int n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'a')
            n++;
    return n;
}

static int cnt_iptr(void) {
    int n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'p')
            n++;
    return n;
}

static int cnt_fptr(void) {
    int n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'F')
            n++;
    return n;
}

/* kosaba_flush が関数として届いているか */
static int flush_in_recs(void) {
    for (int r = 0; r < nrec; r++)
        if ((rec_kind[r] == 'f' || rec_kind[r] == 'd') &&
            ds_streq(name_pool + rec_name[r], "kosaba_flush"))
            return 1;
    return 0;
}

static int has_callopt(void) {
    for (int r = 0; r < ncall; r++)
        if (call_kind[r] == 2)
            return 1;
    return 0;
}

/* 変数全体の枠数 (仮定義の領域の大きさ) */
static long total_var_slots(void) {
    long n = 0;
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'v' || rec_kind[r] == 'c' ||
            rec_kind[r] == 'e')
            n += rec_n1[r];
    return n;
}

/* 初期値つき変数が届く最後の枠 (初期イメージの大きさ) */
static long img_slots(void) {
    long best = 0;
    long pos = 0;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'v' && rec_kind[r] != 'c' &&
            rec_kind[r] != 'e')
            continue;
        if (rec_kind[r] == 'v' && pos + rec_n1[r] > best)
            best = pos + rec_n1[r];
        pos += rec_n1[r];
    }
    return best;
}

/* 名前から順位と場所を引く (再配置の相手決めに使う) */
static int func_rank(char *name) {
    int seen = -1;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'f' && rec_kind[r] != 'd')
            continue;
        seen++;
        if (ds_streq(name_pool + rec_name[r], name))
            return seen;
    }
    return -1;
}

static int var_rank(char *name) {
    int seen = -1;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'v' && rec_kind[r] != 'c' &&
            rec_kind[r] != 'e')
            continue;
        seen++;
        if (ds_streq(name_pool + rec_name[r], name))
            return seen;
    }
    return -1;
}

static int arr_rank(char *name) {
    int seen = -1;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'a')
            continue;
        seen++;
        if (ds_streq(name_pool + rec_name[r], name))
            return seen;
    }
    return -1;
}

/* 変数の枠の位置 (先行する変数の枠数の合計) */
static long var_slotpos(char *name) {
    long pos = 0;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'v' && rec_kind[r] != 'c' &&
            rec_kind[r] != 'e')
            continue;
        if (ds_streq(name_pool + rec_name[r], name))
            return pos;
        pos += rec_n1[r];
    }
    return 0;
}

/* 変数の初期値 (init なら値、iptr なら文字列の位置。
 * 初期値の無い変数では呼ばない) */
static long var_init_val(char *name) {
    for (int r = 0; r < nrec; r++)
        if ((rec_kind[r] == 'i' || rec_kind[r] == 'p') &&
            ds_streq(name_pool + rec_name[r], name))
            return rec_n1[r];
    return 0;
}

/* 配列の領域内オフセット */
static long arr_off_of(char *name) {
    for (int r = 0; r < nrec; r++)
        if (rec_kind[r] == 'a' &&
            ds_streq(name_pool + rec_name[r], name))
            return rec_n1[r];
    return 0;
}

/* 初期値の実体が届く末尾 (iwac 本体の arr_init_end と
 * 同じ数え方: 書かれた範囲の最後の 0 でないバイトまで) */
static long ainit_end(void) {
    long best = 0;
    for (int r = 0; r < nrec; r++) {
        if (rec_kind[r] != 'A')
            continue;
        long t = rec_n2[r];
        while (t > 0 && ainit_bytes[rec_n1[r] + t - 1] == 0)
            t--;
        long cand = arr_off_of(name_pool + rec_name[r]) + t;
        if (cand > best)
            best = cand;
    }
    /* 関数参照の要素は像では 0 だが、リンクで住所が
     * 入るので実体として数える (v44。本体の
     * arr_init_end の数え方に合わせる) */
    for (int i = 0; i < naf; i++) {
        long cand = af_off[i] + 8;
        if (cand > best)
            best = cand;
    }
    return best;
}

/* ================= シンボルの素性 =================
 * iwac 本体の elf_describe_* の移植。並びは
 * [0]=空、[1..5]=セクション、再配置の組ごとの
 * ラベル、絶対アドレスのシンボル (以上ローカル)、
 * iwac_entry (あれば)、関数、変数、配列、
 * kosaba_flush の弱い未定義 (余分があれば) */
static char *ed_name;
static int ed_info;
static int ed_shndx;
static long ed_value;
static long ed_size;

static char *esec_name(int i) {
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

static void edescribe_local(int i, int start) {
    ed_name = "";
    ed_info = 0;
    ed_shndx = 0;
    ed_value = 0;
    ed_size = 0;
    if (i == 0)
        return;
    if (i <= 5) {
        ed_info = 3;  /* LOCAL / SECTION */
        ed_shndx = i;
        return;
    }
    if (asari_arch == 1) {
        int r = i - 6;
        ed_shndx = 0xfff1;  /* SHN_ABS */
        ed_value = abs_val[r];
        return;
    }
    if (i < 6 + naddr) {
        int r = i - 6;
        ed_shndx = 1;  /* .text */
        ed_value = (long)(addr_site[r] - start) * 4;
        return;
    }
    {
        int r = i - 6 - naddr;
        ed_shndx = 0xfff1;  /* SHN_ABS */
        ed_value = abs_val[r];
    }
}

static void edescribe_global(int g, int has_entry, int start) {
    int off0 = has_entry ? 1 : 0;
    ed_name = "";
    ed_info = 0x10;  /* GLOBAL / NOTYPE */
    ed_shndx = 0;
    ed_value = 0;
    ed_size = 0;
    if (has_entry && g == 0) {
        ed_name = "iwac_entry";
        ed_shndx = 1;
        ed_size = asari_arch == 1
                      ? (long)a_inst_off[prefix_n]
                      : (long)prefix_n * 4;
        return;
    }
    if (g < off0 + cnt_func()) {
        int want = g - off0;
        int seen = -1;
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] != 'f' && rec_kind[r] != 'd')
                continue;
            seen++;
            if (seen == want) {
                ed_name = name_pool + rec_name[r];
                if (rec_kind[r] == 'f') {
                    ed_info = rec_local[r] ? 0x02 : 0x12;
                    ed_shndx = 1;
                    if (asari_arch == 1) {
                        ed_value = (long)a_inst_off[rec_n1[r]] -
                                   (long)a_inst_off[start];
                        ed_size = (long)a_inst_off[rec_n1[r] + rec_n2[r]] -
                                  (long)a_inst_off[rec_n1[r]];
                    } else {
                        ed_value = (rec_n1[r] - start) * 4;
                        ed_size = rec_n2[r] * 4;
                    }
                } else if (rec_local[r]) {
                    ed_info = 0;  /* LOCAL / NOTYPE (v64) */
                } else if (ds_streq(ed_name, "kosaba_flush")) {
                    ed_info = 0x20;  /* WEAK / NOTYPE */
                }
                return;
            }
        }
        return;
    }
    if (g < off0 + cnt_func() + cnt_var()) {
        int want = g - off0 - cnt_func();
        int seen = -1;
        long slotpos = 0;
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] != 'v' && rec_kind[r] != 'c' &&
            rec_kind[r] != 'e')
                continue;
            seen++;
            if (seen == want) {
                ed_name = name_pool + rec_name[r];
                ed_info = rec_local[r] ? 0x01 : 0x11;
                if (rec_kind[r] == 'v') {
                    ed_shndx = 2;  /* .data */
                    ed_value = slotpos * 8;
                } else if (rec_kind[r] == 'e') {
                    ed_shndx = 0;  /* extern: 未定義 */
                    ed_value = 0;
                } else {
                    ed_shndx = 0xfff2;  /* SHN_COMMON */
                    ed_value = 8;
                }
                ed_size = rec_n1[r] * 8;
                return;
            }
            slotpos += rec_n1[r];
        }
        return;
    }
    if (g < off0 + cnt_func() + cnt_var() + cnt_arr()) {
        int want = g - off0 - cnt_func() - cnt_var();
        int seen = -1;
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] != 'a')
                continue;
            seen++;
            if (seen == want) {
                ed_name = name_pool + rec_name[r];
                ed_info = rec_local[r] ? 0x01 : 0x11;
                ed_shndx = 5;  /* .iwac.arrays */
                ed_value = rec_n1[r];
                ed_size = rec_n2[r];
                return;
            }
        }
        return;
    }
    /* 余分の kosaba_flush (弱い未定義) */
    ed_name = "kosaba_flush";
    ed_info = 0x20;
}

static char *esym_name(int s, int nlocals, int has_entry,
                       int start) {
    if (s < nlocals)
        edescribe_local(s, start);
    else
        edescribe_global(s - nlocals, has_entry, start);
    return ed_name;
}

/* (旧 .iwo 出力は v42 で引退。出力は ELF に一本化) */

/* ================= ELF を出す =================
 * iwac 本体の write_elf_object とバイト一致させる。
 * 材料はレコードと注記から組み直す。配置の規則は
 * nori が握る (ここは置き場所を決めない)。
 * 段ごとに値を受けるための置き場 */
static int el_start;
static int el_off0;
static int el_nf;
static int el_nv;
static int el_na;
static int el_nlocals;
static int el_nsym;
static int el_nrela_data;
static long el_data_size;
static long el_bss_size;
static long el_text_size;
static long el_strings_off;
static long el_strings_size;
static long el_arrays_off;
static long el_arrays_size;
static long el_aend;
static long el_data_off;
static long el_rela_text_off;
static long el_rela_data_off;
static long el_rela_arrays_off;
static long el_symtab_off;
static long el_strtab_off;
static long el_strtab_size;
static long el_shstrtab_off;
static long el_shstrtab_size;

/* link / info / entsize は呼び出し前に置く (引数を
 * 8個以内に収めるため。本体と同じやり方) */
static int esh_link;
static int esh_info;
static long esh_entsize;

static void eshdr(int name, int type, long flags, long off,
                  long size, long align) {
    eu32(name);
    eu32(type);
    eu64(flags);
    eu64(0);
    eu64(off);
    eu64(size);
    eu32(esh_link);
    eu32(esh_info);
    eu64(align);
    eu64(esh_entsize);
    esh_link = 0;
    esh_info = 0;
    esh_entsize = 0;
}

/* 段1: 数えて置き場所を決め、ヘッダ・.text・
 * .iwac.strings・.iwac.arrays の中身を書く */
static void elf_part1(void) {
    if (asari_arch == 1)
        a_measure_all();
    el_start = has_entry ? 0 : prefix_n;
    el_off0 = has_entry ? 1 : 0;
    el_aend = ainit_end();
    int nf = cnt_func();
    int nv = cnt_var();
    int na = cnt_arr();
    int flush_extra = (has_callopt() && !flush_in_recs()) ? 1 : 0;
    int nlocals = asari_arch == 1 ? (6 + nabs) : (6 + naddr + nabs);
    int nglob = el_off0 + nf + nv + na + flush_extra;
    long img = img_slots();
    long text_size = asari_arch == 1
                         ? (long)a_inst_off[ninst] - (long)a_inst_off[el_start]
                         : (long)(ninst - el_start) * 4;
    el_text_size = text_size;
    long strtab_size = 1;
    for (int s2 = 0; s2 < nlocals + nglob; s2++)
        strtab_size += ds_strlen(esym_name(s2, nlocals,
                             has_entry, el_start)) + 1;
    long shstrtab_size = 0;
    for (int i = 0; i < 12; i++)
        shstrtab_size += ds_strlen(esec_name(i)) + 1;
    long text_off = 64;
    long strings_off = text_off + text_size;
    long arrays_off = strings_off + str_len;
    long data_off = (arrays_off + 7) / 8 * 8;
    if (el_aend > 0)
        data_off = (arrays_off + arrays_n + 7) / 8 * 8;
    long rela_text_off = (data_off + img * 8 + 7) / 8 * 8;
    el_nf = nf;
    el_nv = nv;
    el_na = na;
    el_nlocals = nlocals;
    el_nsym = nlocals + nglob;
    el_nrela_data = cnt_iptr() + cnt_fptr();
    el_data_size = img * 8;
    el_bss_size = total_var_slots() * 8 - img * 8;
    el_strings_off = strings_off;
    el_strings_size = str_len;
    el_arrays_off = arrays_off;
    el_arrays_size = arrays_n;
    el_data_off = data_off;
    el_rela_text_off = rela_text_off;
    el_rela_data_off = rela_text_off +
        (long)(ncall + 2 * naddr + 2 * nabs) * 24;
    el_rela_arrays_off = el_rela_data_off +
        (long)el_nrela_data * 24;
    el_symtab_off = (el_rela_arrays_off +
        (long)naf * 24 + 7) / 8 * 8;
    el_strtab_off = el_symtab_off + (long)el_nsym * 24;
    el_strtab_size = strtab_size;
    el_shstrtab_off = el_strtab_off + strtab_size;
    el_shstrtab_size = shstrtab_size;
    long shoff = (el_shstrtab_off + shstrtab_size + 7) / 8 * 8;

    eoff = 0;
    ebyte(0x7f); ebyte('E'); ebyte('L'); ebyte('F');
    ebyte(2); ebyte(1); ebyte(1); ebyte(0);
    for (int k = 0; k < 8; k++)
        ebyte(0);
    eu16(1);                            /* ET_REL */
    eu16(asari_arch == 1 ? 183 : 243);  /* EM_AARCH64 / EM_RISCV */
    eu32(1);
    eu64(0);
    eu64(0);
    eu64(shoff);
    eu32(0);
    eu16(64);
    eu16(0);
    eu16(0);
    eu16(64);
    eu16(12);
    eu16(11);
    /* .text */
    if (asari_arch == 1) {
        a_emit_range(el_start);
    } else {
        for (int i = el_start; i < ninst; i++)
            eu32(encode_inst(i));
    }
    /* .iwac.strings */
    ebytes(str_bytes, str_len);
    /* .iwac.arrays の中身 (初期値があるときだけ) */
    if (el_aend > 0) {
        long pos = 0;
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] != 'A')
                continue;
            long off = arr_off_of(name_pool + rec_name[r]);
            while (pos < off) {
                ebyte(0);
                pos++;
            }
            ebytes(ainit_bytes + rec_n1[r], rec_n2[r]);
            pos = off + rec_n2[r];
        }
        while (pos < arrays_n) {
            ebyte(0);
            pos++;
        }
    }
}

/* 段2: .data の初期イメージと再配置 (.rela.text /
 * .rela.data) を書く */
static void elf_part2(void) {
    epad8();
    /* .data: 枠ごとに、その枠から始まる変数の初期値 */
    long img = img_slots();
    for (long slot = 0; slot < img; slot++) {
        long val = 0;
        long pos = 0;
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] != 'v' && rec_kind[r] != 'c' &&
            rec_kind[r] != 'e')
                continue;
            if (pos == slot && rec_kind[r] == 'v') {
                val = var_init_val(name_pool + rec_name[r]);
                break;
            }
            pos += rec_n1[r];
        }
        eu64(val);
    }
    /* .rela.text: 呼び出し */
    epad8();
    {
        long r_call = asari_arch == 1 ? 283L : 17L;
        long r_abs64 = asari_arch == 1 ? 257L : 2L;
        long base_off = asari_arch == 1 ? (long)a_inst_off[el_start] : 0L;
        for (int r = 0; r < ncall; r++) {
            int sym;
            if (call_kind[r] == 2) {
                if (flush_in_recs())
                    sym = el_nlocals + el_off0 +
                          func_rank("kosaba_flush");
                else
                    sym = el_nlocals + el_off0 + el_nf + el_nv +
                          el_na;
            } else {
                sym = el_nlocals + el_off0 +
                      func_rank(name_pool + call_name[r]);
            }
            long roff = asari_arch == 1
                            ? (long)a_inst_off[call_site[r]] - base_off
                            : (long)(call_site[r] - el_start) * 4;
            eu64(roff);
            eu64(((long)sym << 32) | r_call);
            eu64(0);
        }
        /* .rela.text: 住所作りの組 */
        for (int r = 0; r < naddr; r++) {
            int sym;
            long add = 0;
            if (addr_kind[r] == 1) {
                sym = 4;  /* .iwac.strings のセクション */
                add = addr_val[r];
            } else if (addr_kind[r] == 2) {
                sym = el_nlocals + el_off0 + el_nf +
                      var_rank(name_pool + addr_name[r]);
            } else if (addr_kind[r] == 4) {
                sym = el_nlocals + el_off0 +
                      func_rank(name_pool + addr_name[r]);
            } else {
                sym = el_nlocals + el_off0 + el_nf + el_nv +
                      arr_rank(name_pool + addr_name[r]);
            }
            long roff = asari_arch == 1
                            ? (long)a_inst_off[addr_site[r]] - base_off
                            : (long)(addr_site[r] - el_start) * 4;
            eu64(roff);
            eu64(((long)sym << 32) | (asari_arch == 1 ? 275L : 23L));
            eu64(add);
            eu64(roff + 4);
            eu64(((long)(asari_arch == 1 ? sym : (6 + r)) << 32) |
                 (asari_arch == 1 ? 277L : 24L));
            eu64(asari_arch == 1 ? add : 0L);
        }
        /* .rela.text: 絶対アドレスの組 */
        for (int r = 0; r < nabs; r++) {
            int sym = asari_arch == 1 ? (6 + r) : (6 + naddr + r);
            long roff = asari_arch == 1
                            ? (long)a_inst_off[abs_site[r]] - base_off
                            : (long)(abs_site[r] - el_start) * 4;
            eu64(roff);
            eu64(((long)sym << 32) | (asari_arch == 1 ? 275L : 26L));
            eu64(0);
            eu64(roff + 4);
            eu64(((long)sym << 32) | (asari_arch == 1 ? 277L : 27L));
            eu64(0);
        }
        /* .rela.data */
        for (int r = 0; r < nrec; r++) {
            if (rec_kind[r] == 'p') {
                eu64(var_slotpos(name_pool + rec_name[r]) * 8);
                eu64(((long)4 << 32) | r_abs64);
                eu64(rec_n1[r]);
            } else if (rec_kind[r] == 'F') {
                int sym = el_nlocals + el_off0 +
                          func_rank(name_pool + rec_n1[r]);
                eu64(var_slotpos(name_pool + rec_name[r]) * 8);
                eu64(((long)sym << 32) | r_abs64);
                eu64(0);
            }
        }
        /* .rela.iwac.arrays */
        for (int i = 0; i < naf; i++) {
            int sym = el_nlocals + el_off0 +
                      func_rank(name_pool + af_func[i]);
            eu64(af_off[i]);
            eu64(((long)sym << 32) | r_abs64);
            eu64(0);
        }
    }
}

/* 段3: .symtab・.strtab・.shstrtab・セクション
 * ヘッダを書く */
static void elf_part3(void) {
    epad8();
    {
        long name_off = 1;
        for (int s2 = 0; s2 < el_nsym; s2++) {
            char *nm = esym_name(s2, el_nlocals, has_entry, el_start);
            eu32(name_off);
            ebyte(ed_info);
            ebyte(0);
            eu16(ed_shndx);
            eu64(ed_value);
            eu64(ed_size);
            name_off += ds_strlen(nm) + 1;
        }
    }
    ebyte(0);
    for (int s2 = 0; s2 < el_nsym; s2++) {
        char *nm = esym_name(s2, el_nlocals, has_entry,
                             el_start);
        ebytes(nm, ds_strlen(nm));
        ebyte(0);
    }
    for (int i = 0; i < 12; i++) {
        ebytes(esec_name(i), ds_strlen(esec_name(i)));
        ebyte(0);
    }
    epad8();
    eshdr(0, 0, 0, 0, 0, 0);
    {
        long noff[12];
        long acc = 0;
        for (int i = 0; i < 12; i++) {
            noff[i] = acc;
            acc += ds_strlen(esec_name(i)) + 1;
        }
        eshdr((int)noff[1], 1, 6, 64, el_text_size, 4);
        eshdr((int)noff[2], 1, 3, el_data_off, el_data_size, 8);
        eshdr((int)noff[3], 8, 3, el_data_off + el_data_size,
              el_bss_size, 8);
        eshdr((int)noff[4], 1, 3, el_strings_off,
              el_strings_size, 1);
        if (el_aend > 0)
            eshdr((int)noff[5], 1, 3, el_arrays_off,
                  el_arrays_size, 8);
        else
            eshdr((int)noff[5], 8, 3,
                  el_strings_off + el_strings_size,
                  el_arrays_size, 8);
        esh_link = 9;
        esh_info = 1;
        esh_entsize = 24;
        eshdr((int)noff[6], 4, 0, el_rela_text_off,
              (long)(ncall + 2 * naddr + 2 * nabs) * 24, 8);
        esh_link = 9;
        esh_info = 2;
        esh_entsize = 24;
        eshdr((int)noff[7], 4, 0, el_rela_data_off,
              (long)el_nrela_data * 24, 8);
        esh_link = 9;
        esh_info = 5;
        esh_entsize = 24;
        eshdr((int)noff[8], 4, 0, el_rela_arrays_off,
              (long)naf * 24, 8);
        esh_link = 10;
        esh_info = el_nlocals;
        esh_entsize = 24;
        eshdr((int)noff[9], 2, 0, el_symtab_off,
              (long)el_nsym * 24, 8);
        eshdr((int)noff[10], 3, 0, el_strtab_off,
              el_strtab_size, 1);
        eshdr((int)noff[11], 3, 0, el_shstrtab_off,
              el_shstrtab_size, 1);
    }
}

static int write_elf_out(void) {
    elf_part1();
    elf_part2();
    elf_part3();
    oflush();
    return 1;
}

/* ================= 本体 ================= */
int main(int argc, char **argv) {
    int base = 1;
    op_init();
    /* asari --out <名前> in.ias : OS 上での出力名 (nori と同じ) */
    if (argc >= 4 && ds_streq(argv[1], "--out")) {
        kosaba_out_name = argv[2];
        base = 3;
    }
    if (argc - base < 1) {
        ds_puts(2, "usage: asari [--out <name>] <ファイル.ias> > out.eo\n");
        return 1;
    }
    if (!read_input(argv[base])) {
        ds_puts(2, "asari: ");
        ds_puts(2, errmsg);
        ds_puts(2, "\n");
        return 1;
    }
    write_elf_out();
    return 0;
}
