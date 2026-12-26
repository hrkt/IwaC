#include "iwac.h"

/* ================================================================
 * main: 層を順に呼ぶだけ
 *   parse (失敗したら何も出さない) → gen (同) → write
 * ================================================================ */

/* 文字列が同じかどうか (道具。#define の展開でも使う) */
static int str_eq(char *a, char *b) {
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

/* --stats: コンパイルが成功したら、各表の使用量を
 * fd 2 へ出す (容量の点検用)。出力 (fd 1) には
 * 一切触らないので、生成物は変わらない */
static int stats_mode;

/* 非負の整数を10進で fd に書く */
static void print_dec(int fd, int n) {
    char buf[16];
    int i = 0;
    if (n == 0) {
        print_str(fd, "0");
        return;
    }
    while (n > 0) {
        buf[i] = (char)('0' + n % 10);
        i++;
        n = n / 10;
    }
    while (i > 0) {
        char c[2];
        i--;
        c[0] = buf[i];
        c[1] = '\0';
        print_str(fd, c);
    }
}

/* 使用量を1行ずつ出す。test.sh の容量レポートが
 * 「stats <名前> <数>」の形で拾う */
static void stats_line(char *name, int n) {
    print_str(2, "stats ");
    print_str(2, name);
    print_str(2, " ");
    print_dec(2, n);
    print_str(2, "\n");
}

static int alloc_rest_tables(void);

/* 表の確保・段1 (v65)。プリセットを cap に展開し、
 * 入力と前処理の表を malloc する。明示指定 (--caps)
 * でなければ、失敗したら巻き戻して小さいプリセット
 * へ一段ずつ落として再試行する (自動適合: 小さい
 * 環境では小さい制限でそのまま動く)。解析・生成の
 * 表は、前処理が終わって一時領域を返してから
 * alloc_rest_tables で確保する (ピークの削減)。
 * 自動適合の判定には段2も含める: 一時領域を先に
 * 返した状態で段2を試しに確保し、入らなければ
 * そのプリセットは「段1だけ入って段2で失敗する」
 * 形になるので、一段落として選び直す。試しの確保は
 * すぐ返し、一時領域を確保し直してから本番へ進む
 * (ピークは本番の流れと一致する)。各層の alloc
 * 関数は表を持つファイル側に置く */
static int setup_tables(int want, int explicit) {
    int p = want;
    for (;;) {
        caps_apply(p);
        int mark0 = xalloc_mark();
        if (alloc_preproc_perm() && alloc_preproc_tables() &&
            alloc_input_tables()) {
            xalloc_release(tmp_mark);
            int mark1 = xalloc_mark();
            int fits = alloc_rest_tables();
            xalloc_release(mark1);
            if (fits && alloc_preproc_tables() &&
                alloc_input_tables())
                return 1;
        }
        xalloc_release(mark0);
        if (explicit || p == PRESET_SHIRASU)
            return 0;
        p--;
    }
}

/* 表の確保・段2 (v65): 解析・宣言・生成の表 */
static int alloc_rest_tables(void) {
    return alloc_parse_tables() && alloc_decl_tables() &&
           alloc_gen_tables() && alloc_inl_tables() &&
           alloc_genstmt_tables();
}

/* プリセット名 → 番号。なければ -1 */
static int preset_by_name(char *s) {
    if (str_eq(s, "shirasu"))
        return PRESET_SHIRASU;
    if (str_eq(s, "frag"))
        return PRESET_FRAG;
    if (str_eq(s, "std"))
        return PRESET_STD;
    if (str_eq(s, "big"))
        return PRESET_BIG;
    return -1;
}

/* -std=値 の読み取り (doc/std-option-design.md 段0)。
 * -std= で始まらなければ 0、知らない値なら -1、
 * 受け付ける値なら版番号を返す。c89 と c90 は
 * 同じものとして受ける。gnu 系と iso9899: 等の
 * 別名は受けない (設計メモの未決事項 2) */
static int std_option_value(char *a) {
    char *v;
    if (a[0] != '-' || a[1] != 's' || a[2] != 't' ||
        a[3] != 'd' || a[4] != '=')
        return 0;
    v = a + 5;
    if (str_eq(v, "c89") || str_eq(v, "c90"))
        return STD_C89;
    if (str_eq(v, "c99"))
        return STD_C99;
    if (str_eq(v, "c11"))
        return STD_C11;
    if (str_eq(v, "c17"))
        return STD_C17;
    if (str_eq(v, "c23"))
        return STD_C23;
    return -1;
}

static void print_stats(int src_len) {
    stats_line("src", src_len);
    stats_line("exp", exp_len);
    stats_line("nodes", nnode);
    stats_line("vars", nvar);
    stats_line("funcs", nfunc);
    stats_line("arrays", narr);
    stats_line("sigs", nsig);
    stats_line("arrinit", arr_init_used);
    print_str(2, "stats strings ");
    print_dec(2, nstr);
    print_str(2, " ");
    print_dec(2, str_used);
    print_str(2, "\n");
    stats_line("typedefs", ntdef);
    stats_line("structs", nstag);
    stats_line("smem", nsmem);
    stats_line("insts", nasm);
    stats_line("relocs", obj_nreloc);
    stats_line("dfaddr", dfaddr_n);
    stats_line("defs", ndef_user);
    stats_line("labels", nlabels);
    stats_line("econ", necon);
    stats_line("sl", nsl);
    stats_line("inls", inl_ninst);
    stats_line("xloops", xform_nloops);
    stats_line("xmods", xform_nmods);
}

int main(int argc, char **argv) {
    /* 出力ターゲットの選択: v14 で --kosaba が後付け
     * され、v70 で既定をひっくり返した (設計は
     * doc/default-target.md)。既定は KosabaOS の
     * ユーザープログラム用 (ELF)。生バイナリは
     * --bare で出す。--kosaba は互換として受理する
     * (既定と同じ)。両方の併用はエラー */
    int argi = 1;
    /* --version: バージョンを表示して終わる。
     * 番号の正本はリポジトリ直下の VERSION で、
     * ここはその写し (test.sh が一致を確認する)。
     * libc は別番号 (libc/VERSION) */
    if (argc >= 2 && str_eq(argv[1], "--version")) {
        print_str(1, "iwac 0.3.0\n");
        return 0;
    }
    target_kosaba = 1;
    target_arch = default_target_arch;
    obj_mode = 0;
    asari_mode = 0;
    elf_mode = 0;
    if (argc >= 2 && str_eq(argv[1], "--kosaba")) {
        argi = 2;
    } else if (argc >= 2 && str_eq(argv[1], "--bare")) {
        target_kosaba = 0;
        argi = 2;
    }
    if (argc >= argi + 1 &&
        (str_eq(argv[argi], "--kosaba") ||
         str_eq(argv[argi], "--bare"))) {
        print_str(2, "iwac: --bare と --kosaba は一緒に使えません\n");
        return 1;
    }
    /* --arch <riscv64|arm64>: 出力アーキテクチャの選択 (既定 riscv64) */
    if (argc >= argi + 2 && str_eq(argv[argi], "--arch")) {
        if (str_eq(argv[argi + 1], "riscv64"))
            target_arch = 0;
        else if (str_eq(argv[argi + 1], "arm64"))
            target_arch = 1;
        else {
            print_str(2, "iwac: --arch は riscv64 / arm64 のどちらかです\n");
            return 1;
        }
        argi += 2;
    }
    /* オブジェクト出力は ELF (v39) と Asari 形式
     * (v38) の2つ。旧 --object (.iwo) は v42 で引退
     * した (doc/iwo-retirement.md)。
     * Asari 形式 (doc/asari.md): --asari とすると、
     * 符号化する前の命令列をテキストで出す。符号化は
     * 独立プログラム Asari の仕事になる。
     * 生成の作法はオブジェクト出力と同じ (obj_mode も立てる) */
    if (argc >= argi + 1 && str_eq(argv[argi], "--asari")) {
        obj_mode = 1;
        asari_mode = 1;
        argi++;
    }
    /* ELF オブジェクト (v39、doc/elf-object.md):
     * --elf とすると、ELF の ET_REL で出す。生成の
     * 作法はオブジェクト出力と同じ */
    if (argc >= argi + 1 && str_eq(argv[argi], "--elf")) {
        obj_mode = 1;
        elf_mode = 1;
        argi++;
    }
    /* --out <名前>: KosabaOS 上での出力ファイル名
     * (v34。rt が hello.elf の代わりに使う) */
    if (argc >= argi + 2 && str_eq(argv[argi], "--out")) {
        kosaba_out_name = argv[argi + 1];
        argi += 2;
    }
    /* --stats: 成功時に各表の使用量を fd 2 へ出す */
    stats_mode = 0;
    if (argc >= argi + 1 && str_eq(argv[argi], "--stats")) {
        stats_mode = 1;
        argi++;
    }
    /* --caps <名前>: 上限のプリセット (v65)。
     * 無ければ std から自動適合する */
    int want_preset = PRESET_STD;
    int caps_explicit = 0;
    if (argc >= argi + 2 && str_eq(argv[argi], "--caps")) {
        want_preset = preset_by_name(argv[argi + 1]);
        if (want_preset < 0) {
            print_str(2, "iwac: --caps は shirasu / frag / std / big のどれかです\n");
            return 1;
        }
        caps_explicit = 1;
        argi += 2;
    }
    if (argc >= argi + 2 && str_eq(argv[argi], "--arch")) {
        if (str_eq(argv[argi + 1], "riscv64"))
            target_arch = 0;
        else if (str_eq(argv[argi + 1], "arm64"))
            target_arch = 1;
        else {
            print_str(2, "iwac: --arch は riscv64 / arm64 のどちらかです\n");
            return 1;
        }
        argi += 2;
    }
    /* -I <dir> / -I<dir>: #include の探索経路を足す
     * (libc 段1)。繰り返し書ける。探す順は
     * 取り込む側のディレクトリ、カレント、-I の順。
     * -std=値: 入力の版の宣言。繰り返し
     * 書けたら最後を採る。段1では K&R 形式の
     * 関数定義の受け付けだけを切り替える
     * (C89〜C17 で受けて警告、C23 でエラー)。
     * __STDC_VERSION__ はまだ足さない (既定で
     * 新しく見えるマクロが移植コードの条件分岐を
     * 変えないかの確認が先、設計メモ未決事項 3)。
     * -D名前 / -D名前=値 / -U名前 (プリプロセッサ
     * 段3): コマンドラインでマクロを定義・取り消す。
     * -I と同じく繰り返し書け、書いた順に効く
     * (-D の後の -U で消える)。ここでは並びを
     * 持つだけで、効かせるのは前処理の入口。
     * 値なしの -D名前 は 1 (gcc 互換) */
    while (argc >= argi + 1) {
        char *a;
        char *dir;
        int sv;
        a = argv[argi];
        sv = std_option_value(a);
        if (sv != 0) {
            if (sv < 0) {
                print_str(2, "iwac: -std は c89 / c90 / c99 / c11 / c17 / c23 のどれかです\n");
                return 1;
            }
            std_version = sv;
            argi++;
            continue;
        }
        if (a[0] == '-' && (a[1] == 'D' || a[1] == 'U')) {
            char *spec;
            if (a[2] != '\0') {
                spec = a + 2;
                argi++;
            } else if (argc >= argi + 2) {
                spec = argv[argi + 1];
                argi += 2;
            } else {
                print_str(2, "iwac: -D / -U には名前が要ります\n");
                return 1;
            }
            if (cmd_def_n >= 64) {
                print_str(2, "iwac: -D / -U は 64 個までです\n");
                return 1;
            }
            cmd_defs[cmd_def_n] = spec;
            cmd_def_undef[cmd_def_n] = a[1] == 'U';
            cmd_def_n++;
            continue;
        }
        if (a[0] != '-' || a[1] != 'I')
            break;
        if (a[2] != '\0') {
            dir = a + 2;
            argi++;
        } else if (argc >= argi + 2) {
            dir = argv[argi + 1];
            argi += 2;
        } else {
            print_str(2, "iwac: -I にはディレクトリが要ります\n");
            return 1;
        }
        if (inc_ndirs >= 8) {
            print_str(2, "iwac: -I は 8 個までです\n");
            return 1;
        }
        inc_dirs[inc_ndirs] = dir;
        inc_ndirs++;
    }
    if (obj_mode && !target_kosaba) {
        print_str(2, "iwac: --asari / --elf は --bare と一緒に使えません\n");
        return 1;
    }
    if (target_arch == 1 && !target_kosaba) {
        print_str(2, "iwac: --arch arm64 は --bare と一緒に使えません\n");
        return 1;
    }
    if (argc < argi + 1) {
        print_str(2, "usage: iwac <ファイル.c>   (KosabaOS 用の ELF を出す。例: iwac hello.c)\n       iwac <ファイル1.c> <ファイル2.c> ...   (複数ファイルはつないで読む)\n       iwac '<プログラム>'   (従来の形: 引数そのものをコンパイル)\n       iwac --bare <ファイル.c>   (ベアメタル用の生バイナリを出す)\n       iwac --asari <ファイル.c>   (Asari 形式 (命令列のテキスト) を出す\n       iwac --elf <ファイル.c>   (ELF オブジェクトを出す (複数ファイルは連結して1つに)\n       iwac --out <名前> <ファイル.c>   (OS 上の出力名を指定)\n       iwac --stats <ファイル.c>   (成功時に各表の使用量を標準エラーへ出す)\n       iwac --kosaba <ファイル.c>   (既定と同じ。互換のために残してある)\n       iwac --arch arm64 <ファイル.c>   (Arm64 用の ELF を出す。既定は riscv64)\n       iwac -I <dir> <ファイル.c>   (#include の探索経路を足す。繰り返し可)\n       iwac -std=c17 <ファイル.c>   (入力の版の宣言。c89 / c90 / c99 / c11 / c17 / c23、既定 c17)\n       iwac -D名前=値 <ファイル.c>   (マクロを定義する。-U名前 で取り消す。繰り返し可、書いた順に効く)\n");
        return 1;
    }
    if (target_kosaba)
        LOAD_BASE = 0x40000000u;  /* OS のユーザー領域の先頭 */

    /* 表の確保 (v65): 入力を読む前に済ませる */
    if (!setup_tables(want_preset, caps_explicit)) {
        print_str(2, "iwac: 表のメモリが確保できませんでした\n");
        return 1;
    }

    /* 入力の決定: 引数が2つ以上なら全部ファイルとして
     * つないで読む (v17)。1つだけなら従来どおり:
     * .c ファイルは必ずファイルとして読む。それ以外は、
     * ファイルが開ければファイル、無ければ引数そのもの
     * がプログラム */
    char *src = argv[argi];
    char *file_arg = 0;  /* ファイルから読めたとき、その名前 */
    if (argc - argi >= 2) {
        int loaded = load_files(&argv[argi], argc - argi);
        if (loaded <= 0) {
            print_str(2, "iwac: ");
            if (loaded < 0)
                print_str(2, errmsg);
            else {
                print_str(2, "ファイルが開けません: ");
                print_str(2, load_failed_name);
            }
            print_str(2, "\n");
            return 1;
        }
        src = src_buf;
        file_arg = argv[argi];
    } else {
        int must_file = ends_with_c(argv[argi]);
        int loaded = load_file(argv[argi]);
        if (loaded < 0 || (must_file && loaded == 0)) {
            print_str(2, "iwac: ");
            if (loaded < 0)
                print_str(2, errmsg);
            else {
                print_str(2, "ファイルが開けません: ");
                print_str(2, argv[argi]);
            }
            print_str(2, "\n");
            return 1;
        }
        if (loaded == 1) {
            src = src_buf;
            file_arg = argv[argi];
        } else {
            /* 引数そのものがプログラム: src_buf へ移して
             * から読む (行継続の処理を揃える、v41) */
            if (load_text(argv[argi]) < 0) {
                print_str(2, "iwac: ");
                print_str(2, errmsg);
                print_str(2, "\n");
                return 1;
            }
            src = src_buf;
        }
    }

    /* 入力の長さ (--stats 用。src は常に src_buf を指す) */
    int src_len = 0;
    while (src_buf[src_len] != '\0')
        src_len++;

    /* #include の解決用: 最初のファイルのあるディレクトリ
     * (末尾の '/' まで。ファイル入力でなければ空) */
    char src_dir[512];
    src_dir[0] = '\0';
    if (file_arg) {
        int last = -1;
        for (int k = 0; file_arg[k] != '\0'; k++)
            if (file_arg[k] == '/')
                last = k;
        if (last >= 0) {
            int m = 0;
            while (m <= last && m < 511) {
                src_dir[m] = file_arg[m];
                m++;
            }
            src_dir[m] = '\0';
        }
    }

    /* 前処理: #define を展開してから parse に渡す (v13) */
    if (!expand_defines(src, src_dir)) {
        print_str(2, "iwac: ");
        print_str(2, errmsg);
        print_str(2, "\n");
        return 1;
    }
    src = exp_buf;

    /* 一時領域 (ソース・取り込み・#define の表) を
     * 返し、解析・生成の表を確保する (v65) */
    xalloc_release(tmp_mark);
    if (!alloc_rest_tables()) {
        print_str(2, "iwac: 表のメモリが確保できませんでした\n");
        return 1;
    }

    if (!parse_program(src)) {
        print_str(2, "iwac: ");
        print_str(2, errmsg);
        print_str(2, " (この付近: ");
        for (int i = 0; i < 40 && cur[i] != '\0'; i++) {
            char one[2];
            one[0] = cur[i] == '\n' ? ' ' : cur[i];
            one[1] = '\0';
            print_str(2, one);
        }
        print_str(2, ")\n");
        return 1;
    }

    if (!gen_program()) {
        print_str(2, "iwac: ");
        print_str(2, errmsg);
        print_str(2, "\n");
        return 1;
    }

    write_binary();
    if (stats_mode)
        print_stats(src_len);
    return 0;
}
