#include "iwac.h"
static int alloc_parse_tables2(void);
static int parse_rel_expr(void);
static int parse_unary_expr(void);
static int parse_body(void);

/* ================================================================
 * 第1層 parse: ソース文字列 → AST
 *
 * AST (抽象構文木) とは、プログラムの意味の構造を「木」で
 * 表したもの。例えば "65+1" の AST は「+ を根として、
 * 左の子が 65、右の子が 1」という木になる。
 *
 * 木の置き方: ノード (木の部品) を構造体や malloc で作らず、
 * 4本の並行配列で表す。ノード番号 i について:
 *   node_kind[i] : 種類 (NODE_NUM / NODE_ADD / NODE_SUB)
 *   node_val[i]  : NODE_NUM のときの数値
 *   node_lhs[i]  : 演算のときの、左の子のノード番号
 *   node_rhs[i]  : 演算のときの、右の子のノード番号
 * ノードを指す値は「ノード番号」であり、子は番号で繋がる。
 * (並行配列にしたのは、ポインタや構造体といった「まだ
 * iwac の言語に無いもの」を iwac 自身も使わないため)
 * ================================================================ */

int NODE_NUM = 0;  /* 数 (葉)。node_val = その数値 */
int NODE_ADD = 1;  /* 足し算 */
int NODE_SUB = 2;  /* 引き算 */
int NODE_VAR = 3;  /* 変数 (葉)。node_val = 変数番号 */
int NODE_STR = 4;  /* 文字列 (葉)。node_val = 文字列番号。
                           * このノードの「値」は文字列の住所 */
int NODE_DEREF = 5; /* ポインタ読み (葉扱い)。
                            * node_lhs = 住所を表すノード
                            * (変数ノード、または数のノード =
                            * 絶対アドレス読み) */
int NODE_ASSIGN = 6; /* 代入文。node_val = 変数番号、
                             * node_lhs = 右辺の式 */
int NODE_PUTC = 7;   /* 出力文。node_lhs = 出す式 */
int NODE_WHILE = 8;  /* 繰り返し文。node_lhs = 条件の式、
                             * node_rhs = 本体の文の並びの先頭 */
int NODE_CALL = 9;   /* 関数呼び出し。node_val = 関数番号、
                             * node_lhs = 引数の式の並び (node_next
                             * で繋ぐ。無ければ -1)。文としても
                             * 式としても使える (v22 で式になった) */
int NODE_EQ = 10;    /* 比較 (==)。結果は 1 か 0 */
int NODE_NE = 11;    /* 比較 (!=)。結果は 1 か 0 */
int NODE_AND = 12;   /* ビット演算 (&) */
int NODE_ARRAY = 17; /* 配列の名前そのもの (葉)。
                             * 「値」は配列の先頭アドレス。
                             * node_val = 配列番号 */
int NODE_INDEX = 18; /* 配列の要素読み。node_val = 配列番号、
                             * node_rhs = 添字の式 (葉扱いしない) */
int NODE_DECL = 19;  /* 配列の宣言文。node_val = 配列番号。
                             * 実行時のコードは出ない (置き場所の
                             * 予約だけが意味) */
int NODE_LT = 21;    /* 関係演算子 (左 < 右)。結果は 1 か 0 */
int NODE_GT = 22;    /* 関係演算子 (左 > 右)。結果は 1 か 0 */
int NODE_LE = 23;    /* 関係演算子 (左 <= 右)。結果は 1 か 0 */
int NODE_GE = 24;    /* 関係演算子 (左 >= 右)。結果は 1 か 0 */
int NODE_SHL = 25;   /* 左シフト (<<) (v19) */
int NODE_SHR = 26;   /* 右シフト (>>)。符号付き (算術) (v19) */
int NODE_OR = 27;    /* ビット OR (|) (v19) */
int NODE_XOR = 28;   /* ビット XOR (^) (v19) */
int NODE_MOD = 29;   /* 剰余 (%) (v19) */
int NODE_NOT = 30;   /* 論理 NOT (!)。0 なら 1、それ以外は 0。
                             * node_lhs = 相手の式 (v19) */
int NODE_NEG = 31;   /* 単項マイナス (-)。node_lhs = 相手 (v19) */
int NODE_LAND = 32;  /* 論理 AND (&&)。短絡評価で 1 か 0 (v19) */
int NODE_LOR = 33;   /* 論理 OR (||)。短絡評価で 1 か 0 (v19) */
int NODE_PREINC = 34;  /* 前置 ++。node_val = 変数番号 (v19) */
int NODE_POSTINC = 35; /* 後置 ++。node_val = 変数番号 (v19) */
int NODE_PREDEC = 36;  /* 前置 --。node_val = 変数番号 (v19) */
int NODE_POSTDEC = 37; /* 後置 --。node_val = 変数番号 (v19) */
int NODE_FOR = 38;   /* for 文 (v20)。node_val = 初期化の文
                             * (無ければ -1)、node_lhs = 条件の式
                             * (空なら数の 1)、node_rhs = 本体の
                             * 文の並び (更新があれば、最後に
                             * NODE_FORSTEP で包んで繋ぐ) */
int NODE_BREAK = 39;    /* break 文 (v20) */
int NODE_CONTINUE = 40; /* continue 文 (v20) */
int NODE_RETURN = 41;   /* return 文 (v20)。node_lhs =
                             * 戻り値の式 (値なしなら -1、v22) */
int NODE_FORSTEP = 42;  /* for の更新部 (v20)。node_val =
                             * 更新の文。for の本体リストの最後に
                             * だけ現れる (continue の飛び先) */
int NODE_VDECL = 43;   /* 変数の宣言だけの文 (v21)。
                             * node_val = 変数番号。実行時の
                             * コードは出ない (置き場所の予約) */
int NODE_INDEX2 = 45;  /* 2次元配列の要素読み (v23)。
                             * node_val = 配列番号、node_lhs =
                             * 行の式、node_rhs = 列の式 */
int NODE_ROWADDR = 46; /* 2次元配列の行の先頭アドレス
                             * (v23)。node_val = 配列番号、
                             * node_rhs = 行の式。値は住所 */
int NODE_PINDEX = 47;  /* ポインタの添字読み (v23)。
                             * node_val = 変数番号、node_rhs =
                             * 添字の式。p[i] は *(p + i ×
                             * 指す先の大きさ) として読む */
int NODE_ELEM_STORE = 48; /* 要素への書き込み文 (v23)。
                             * node_lhs = 要素を表す式ノード
                             * (INDEX2 か PINDEX)、node_rhs =
                             * 書く値の式。1次元の配列要素は
                             * 従来の NODE_INDEX_STORE のまま */
int NODE_EPRE = 49;  /* 要素への前置 ++/-- (v25)。
                             * node_lhs = 要素ノード、node_val =
                             * +1 か -1。値は増減のあとの値 */
int NODE_EPOST = 50; /* 要素への後置 ++/-- (v25)。
                             * node_lhs = 要素ノード、node_val =
                             * +1 か -1。値は増減のまえの値 */
int NODE_COND = 51;  /* 三項演算子 (v25)。node_lhs =
                             * 条件、node_val = 成り立つときの式、
                             * node_rhs = そうでないときの式 */
int NODE_BITNOT = 52; /* ビット反転 ~ (v25)。
                             * node_lhs = 相手 */
int NODE_SYSCALL3 = 53; /* 組み込み syscall3 (v27)。
                             * node_lhs = 引数の式の並び
                             * (node_next で繋ぐ、4つ固定:
                             * 番号、a0、a1、a2)。KosabaOS の
                             * システムコールを直接呼ぶ式で、
                             * 値は戻り値 (a0) */
int NODE_CAST = 54;   /* 型変換 (v35)。node_val =
                             * 変換先の型タグ、node_lhs =
                             * 相手の式、node_rhs =
                             * ポインタ段数 + (構造体番号+1)*16
                             * (v74)。関数ポインタへのキャスト
                             * ((int (*)())f の形) は node_val =
                             * -(署名番号+1)、node_rhs = 1 と
                             * する。キャストは常にノードに
                             * する: 読み捨てると (long)ptr の
                             * ような変換でポインタ演算の倍率が
                             * 残ってしまうため */
int NODE_MEMBER = 55; /* メンバアクセス (v37)。
                             * node_val = メンバ番号、
                             * node_lhs = 基底、node_rhs =
                             * 0 (. 用: 基底は住所の文脈) か
                             * 1 (-> 用: 基底はポインタ値の式)。
                             * 値は、数値・ポインタのメンバ
                             * なら読み出した値、構造体・配列の
                             * メンバならその先頭アドレス */
int NODE_MELEM = 56;  /* 配列メンバの要素 (v37)。
                             * node_val = メンバ番号、
                             * node_lhs = 基底 (住所)、
                             * node_rhs = 添字の式 */
int NODE_SWITCH = 57; /* switch 文 (v43)。
                             * node_lhs = 制御式、
                             * node_rhs = case 群の連鎖
                             * (NODE_CASE を node_next で繋ぐ) */
int NODE_CASE = 58;   /* switch の case 群 (v43)。
                             * node_val = case の定数値、
                             * node_lhs = その case の文の並び、
                             * node_rhs = 0 case / 1 default /
                             * 2 入れ子の case / 3 入れ子の
                             * default (Duff's device。
                             * 入れ子は文の並びの中の印と、
                             * 空の case 群の両方に現れる) */
int NODE_ICALL = 59;  /* 関数ポインタ経由の呼び出し
                             * (v44)。node_val = 署名番号、
                             * node_lhs = 呼び先の式、
                             * node_rhs = 引数の並び */
int NODE_FADDR = 60;  /* 関数の住所 (v44)。
                             * node_val = 関数番号 */
int NODE_NUMFP = 61;  /* 浮動小数点リテラル (v46)。
                             * node_val = ビットパターンの
                             * 置き場 (fp_bits) の番号 */
int NODE_DOWHILE = 62; /* do-while 文 (v48)。
                             * node_lhs = 条件の式、
                             * node_rhs = 本体の文の並び
                             * (NODE_WHILE と同じ欄) */
int NODE_VA_START = 63; /* 組み込み va_start (v66)。
                             * node_val = ap の変数番号、
                             * node_rhs = 名前つき引数の数
                             * (解析時に焼き込む)。子の式は
                             * ない (名前なし引数の先頭の
                             * 住所を ap に入れる) */
int NODE_VA_ARG = 64;  /* 組み込み va_arg (v66)。
                             * node_val = ap の変数番号、
                             * node_lhs = 読む型タグ (ポインタ
                             * なら 8)、node_rhs = 読む型の
                             * ポインタ段数。ap の指すスロット
                             * を読み、ap を1スロット進める */
int NODE_VA_END = 65;  /* 組み込み va_end (v66)。
                             * node_val = ap の変数番号。
                             * 実行時は何もしない (値は 0) */
int NODE_GOTO = 66;   /* goto 文 (v68、設計は
                             * doc/goto.md)。node_val =
                             * ラベル番号。葉の文 */
int NODE_LABEL = 67;  /* ラベルの定義 (v68)。
                             * node_val = ラベル番号。
                             * ラベルは独立した文として
                             * 扱う。葉の文 */
int NODE_ARR_INIT = 68; /* ローカル配列の初期化
                             * (v69、設計は
                             * doc/local-array-init.md)。
                             * node_val = ローカル配列の
                             * 番号、node_lhs = テンプレート
                             * (大域配列) の番号。葉の文 */
int NODE_CASSIGN = 69; /* 変数以外の左辺への複合代入。
                             * node_val = 演算の種類
                             * (NODE_ADD 等)、node_lhs =
                             * 左辺 (要素・メンバ・*式)、
                             * node_rhs = 右辺。左辺の住所は
                             * 生成時に1回だけ作る (C17
                             * 6.5.16.2: 複合代入の左辺は
                             * 1回だけ評価される。Berkeley
                             * DB 1.85 の (p)->flags &= ~(f)
                             * が入口) */
int NODE_COMMA = 70;   /* カンマ演算子 (C17 6.5.17)。
                             * node_lhs = 先に評価して値を
                             * 捨てる式、node_rhs = 後で評価
                             * して値になる式。for の3つの欄と
                             * かっこの中で読む (引数の区切りと
                             * 取り違えないため、式の最上位
                             * parse_expr には載せない) */
int NODE_ADDR = 44;    /* 単項 & (住所、v21)。
                             * node_lhs = 変数か配列のノード */
int NODE_INDEX_STORE = 20; /* 配列の要素への書き込み文。
                             * node_val = 配列番号、node_lhs = 添字の式、
                             * node_rhs = 書く値の式 */
int NODE_IF = 16;    /* 条件分岐文。node_lhs = 条件の式、
                             * node_rhs = 成り立つときの文の並び、
                             * node_val = else の文の並び (無ければ -1。
                             * else if の場合は if 文ノード1つ) */
int NODE_MUL = 14;   /* 掛け算 */
int NODE_DIV = 15;   /* 割り算 (符号付き。除数が 0 なら
                             * RISC-V の決まりで結果は -1) */
int NODE_STORE = 13; /* メモリ書き込み文。
                             * node_lhs = 書き込み先を表すノード
                             * (変数 = ポインタ、数 = 絶対アドレス)、
                             * node_rhs = 書く値の式 */

char *node_kind;
/* 上限入りのエラー文面 (確保時に cap から組み立てる) */
static char func_big_msg[64];
static char arr_big_msg[64];
static char sig_big_msg[64];
  /* 種類は 60 まで (v44 で char 化して容量を節約) */
int *node_val;
int *node_lhs;
int *node_rhs;
int *node_next; /* 文の並び用: 次の文ノード (-1 で終わり)。
                            * 式のノードでは使わない */
int *node_etype; /* 式の型タグ (生成時に付ける、v35) */
static char *node_qual_bits; /* 宣言の初期化で作られた
                               * 代入ノードの印 (v64)。ノード
                               * 番号でビットを立て、const 検査の
                               * 対象外を示す。ビット列にして
                               * 置き場を 1/8 にした (断片
                               * プロファイルの 1MB 枠のため) */
int nnode;  /* 作ったノードの数 */

/* 宣言の初期化の印 (v64): node_qual_bits の読み書き */
void decl_init_mark(int node) {
    node_qual_bits[node >> 3] =
        node_qual_bits[node >> 3] | (1 << (node & 7));
}

int decl_init_marked(int node) {
    return (node_qual_bits[node >> 3] >> (node & 7)) & 1;
}

static void decl_init_clear(int node) {
    node_qual_bits[node >> 3] =
        node_qual_bits[node >> 3] & ~(1 << (node & 7));
}

/* --- 変数の名簿 (記号表) ---
 * 変数は「名前 → 番号」の対応表で管理する。v21 から変数は
 * 全部メモリに住む (レジスタ割り当ては廃止):
 *   var_owner[i] : 持ち主。-1 ならグローバル (静的領域)、
 *                  それ以外は関数番号 (その関数のローカル)
 *   var_slot[i]  : 置き場所の番号。グローバルなら静的領域の
 *                  何個目か、ローカルならフレームの何枠目か
 *   var_bsize[i] : 宣言の型の基本の大きさ (LP64 の幅。
 *                  char 1 / short 2 / int 4 / long 8)。
 *                  ポインタの歩幅に使う (v23)
 *   var_plevel[i]: 宣言のポインタ段数 (char ** なら 2)
 * スコープは関数単位: 解析中の関数 (parse_cur_func) の
 * ローカルと、グローバルだけが見える。他の関数のローカルは
 * 見えない (同名でも別物)。ローカルが同名のグローバルを
 * 隠す (シャドーイング)。名前は最大31文字 */
char *var_names;
int *var_name_len;
int *var_owner;
/* 宣言されたスコープの深さ (v73、設計は
 * doc/scope.md)。0 = 関数本体 (引数と同じ)、
 * ブロックごとに +1。ブロックを出たものは
 * -2 (見えない)。グローバルは 0 */
static int *var_scope;
int parse_scope_depth;  /* 解析中の深さ */
/* 変数が定義された入力ファイルの番号 (v58、
 * func_file と同じ印コメントの数え方)。
 * インライン化の変数予算をファイルごとに
 * 数えるために使う */
char *var_file;
/* 入力ファイルの番号 (v58): load_files が挟む
 * 印コメントを skip_spaces が数える */
static int parse_file_idx;
int *var_slot;
int *var_bsize;
/* 型タグ (v35): 基本サイズ (1/2/4/8) に、符号なし
 * なら 16、幅つきの型なら 32 を足したもの。従来の
 * 型は char が 1、それ以外は 8 (印なし) */
int *var_etype;
char *var_struct;  /* 構造体番号 + 1 (v37、0 = 構造体で
                               * ない。char に詰めるための +1 符号化)。
                               * plevel 0 ならその構造体の値、
                               * 1 以上ならその構造体へのポインタ。
                               * 占めるスロット数は var_slot の差から
                               * 分かるので表は持たない) */
int *var_plevel;
char *var_fsig;  /* 関数ポインタなら署名番号 + 1、
                             * そうでなければ 0 (v44) */
char *var_qual;  /* 修飾子ビット (v64、設計は
                             * doc/qualifiers.md): 1 = static、
                             * 2 = const (対象)、4 = volatile
                             * (対象)、8 = volatile (指す先)、
                             * 16 = const (指す先) */
/* グローバル変数の初期値 (v24): ファイル範囲の宣言の
 * 初期化子を定数として記録し、静的領域の初期イメージ
 * としてバイナリに埋めるための情報。
 *   var_init_kind[i]: 0 = 初期値なし、1 = 数値、
 *                     2 = 文字列 (値はその住所になる)、
 *                     3 = 関数 (値は関数番号、その住所に
 *                     なる。v44)
 *   var_init_val[i] : 数値そのもの、または文字列番号 */
int *var_init_kind;
long *var_init_val;
int has_var_inits;  /* 初期値つきグローバルがあるか */
int nvar;       /* 登録された変数の数 (全スコープ合計) */
int var_nglobal;  /* グローバル変数の数 (静的領域の枠数) */
int parse_cur_func;  /* 解析中の関数 (-1 はトップレベル) */
int *func_nlocals;  /* 関数ごとのフレーム枠数。
                             * 本体は関数の名簿の節で説明する */

/* typedef の名簿 (v36): 型への別名。
 *   tdef_etype[i] : 型タグ (v35 の etype)
 *   tdef_bsize[i] : 基本の大きさ (char なら 1、それ以外は幅)
 *   tdef_plevel[i]: その型そのものが持つポインタ段数
 * ファイルの範囲でだけ登録でき、宣言した地点から有効。
 * スコープは持たない (割り切りは doc/roadmap.md の v36) */
char tdef_names[64][32];
int tdef_name_len[64];
int tdef_etype[64];
int tdef_bsize[64];
int tdef_plevel[64];
char tdef_struct[64];  /* 構造体番号 + 1 (v37、0 = なし) */
char tdef_fsig[64];    /* 関数ポインタの typedef なら
                             * 署名番号 + 1 (v44、0 = なし) */
char tdef_qual[64];    /* typedef に付けられた修飾子
                             * (v64、生のビット: 1 = static、
                             * 2 = const、4 = volatile) */
int tdef_tid[64];      /* 型の同一性コード。typedef の
                             * 再定義 (C17 6.7.3、同じ型への
                             * 付け直しは可) の判定に使う。
                             * etype / bsize は iwac の内部
                             * 表現なので、名目上の型で比べる:
                             * 整数は名目幅 (char 1 / short 2 /
                             * int 4 / long 8) + 符号なし 16、
                             * double 72、void 90、
                             * enum 100 + タグ番号、
                             * struct / union / 関数ポインタは
                             * 0 で、tdef_struct / tdef_fsig が
                             * 区別する。幅つき型 (int16 等) と
                             * 古典スペル (short 等) は同じ
                             * コードになる (Berkeley DB 1.85
                             * の db.h と libc の二重定義が
                             * 入口)。char と signed char は
                             * 区別しない (iwac の char は
                             * 1 バイトで符号の区別が表現に
                             * 無いため) */
int ntdef;

/* 名前の一致だけを見る小物 */
static int var_name_eq(int i, char *name, int len) {
    if (var_name_len[i] != len)
        return 0;
    int j = 0;
    while (j < len && var_names[i * 32 + j] == name[j])
        j++;
    return j == len;
}

/* 関数内 static の対応表を引く (本体は宣言の節、v64。
 * find_var / find_array が使うので先に宣言だけ置く)。
 * sl_found_depth は直前の sl_lookup で見つけた
 * もののスコープ深さ (v73) */
int sl_lookup(int func, char *name, int len, int is_array);
int sl_found_depth;
void sl_scope_exit(int func, int depth);

/* 今見えている範囲で名前を探す: 解析中の関数の
 * ローカルと関数内 static のうち最も内側の
 * スコープのもの、最後にグローバル (v73)。
 * あれば番号、無ければ -1 */
int find_var(char *name, int len) {
    if (parse_cur_func >= 0) {
        int local = -1;
        for (int i = nvar - 1; i >= 0; i--) {
            if (var_owner[i] == parse_cur_func &&
                var_scope[i] >= 0 &&
                var_name_eq(i, name, len)) {
                local = i;
                break;
            }
        }
        int s = sl_lookup(parse_cur_func, name, len, 0);
        if (s >= 0 && (local < 0 ||
                       sl_found_depth > var_scope[local]))
            return s;
        if (local >= 0)
            return local;
    }
    for (int i = 0; i < nvar; i++) {
        if (var_owner[i] == -1 && var_name_eq(i, name, len) &&
            !((var_qual[i] & 1) &&
              var_file[i] != (char)parse_file_idx))
            return i;
    }
    return -1;
}

/* typedef の名前の一致だけを見る小物 */
static int tdef_name_eq(int i, char *name, int len) {
    if (tdef_name_len[i] != len)
        return 0;
    int j = 0;
    while (j < len && tdef_names[i][j] == name[j])
        j++;
    return j == len;
}

/* typedef の名簿から名前を探す。あれば番号、無ければ -1 */
int find_typedef(char *name, int len) {
    for (int i = 0; i < ntdef; i++) {
        if (tdef_name_eq(i, name, len))
            return i;
    }
    return -1;
}

/* 配列の名簿は下の方にある (名前の重なりを確かめるため
 * 先に宣言だけ置く) */
int find_array(char *name, int len);

/* enum の名簿も下の方にある (v47、同じ理由で先に
 * 宣言だけ置く) */
int find_enum_tag(char *name, int len);
int find_enum_const(char *name, int len);

/* 変数表が一杯か (上限の数字は define_var_full の
 * ガードと同じで、プロファイルで一緒に書き換わる)。
 * 生成段が変数を足すときの安全弁 (v58) */
int var_table_full(void) {
    if (nvar >= cap_vars)
        return 1;
    return 0;
}

/* 名前を名簿に登録し、番号を返す。失敗したら -1。
 * is_decl が 1 (宣言から) のときは「今のスコープの変数」
 * として作る: 同じスコープに同名があればそれを返し、
 * 外側 (グローバル) の同名は隠れる (シャドーイング)。
 * is_decl が 0 (代入から) のときは、見えている変数が
 * あればそれ (再代入)、無ければ今の場所に新規作成 */
int define_var_full(char *name, int len, int bsize,
                           int plevel, int is_decl, int etype,
                           int strct, int nslots) {
    if (find_array(name, len) >= 0) {
        errmsg = "その名前は配列に使われています";
        return -1;
    }
    if (find_var(name, len) < 0 &&
        find_enum_const(name, len) >= 0) {
        /* 列挙子と同名の変数は作れない (v47)。代入文が
         * 暗黙に変数を作る言語なので、ここで止めないと
         * 「列挙子への代入」が通ってしまう。同名の変数が
         * 既に見えている場合は、そちらが優先 (定義側の
         * 衝突は点検しない割り切りの範囲) */
        errmsg = "その名前は列挙子に使われています";
        return -1;
    }
    if (is_decl) {
        for (int i = 0; i < nvar; i++) {
            if (var_owner[i] == parse_cur_func &&
                var_scope[i] == parse_scope_depth &&
                var_name_eq(i, name, len)) {
                if (var_struct[i] != strct + 1) {
                    errmsg = "同じ名前で違う型の宣言があります";
                    return -1;
                }
                return i;
            }
        }
    } else {
        int found = find_var(name, len);
        if (found >= 0)
            return found;
    }
    if (nvar >= cap_vars) {
        errmsg = "変数が多すぎます";
        return -1;
    }
    int i = nvar++;
    for (int j = 0; j < len; j++)
        var_names[i * 32 + j] = name[j];
    var_name_len[i] = len;
    var_owner[i] = parse_cur_func;
    /* 宣言は今のスコープ、代入で暗黙に作る
     * ものは関数スコープ (v73、doc/scope.md) */
    var_scope[i] = (is_decl && parse_cur_func >= 0)
        ? parse_scope_depth : 0;
    var_file[i] = (char)parse_file_idx;
    var_bsize[i] = bsize;
    var_etype[i] = etype;
    var_struct[i] = strct + 1;
    var_plevel[i] = plevel;
    var_qual[i] = 0;  /* 修飾子は宣言側が後で付ける (v64) */
    var_init_kind[i] = 0;  /* 初期値は宣言側が後で付ける */
    if (parse_cur_func >= 0) {
        var_slot[i] = func_nlocals[parse_cur_func];
        /* 要素への複合代入は無いので展開する (本体の約束) */
        func_nlocals[parse_cur_func] =
            func_nlocals[parse_cur_func] + nslots;
    } else {
        var_slot[i] = var_nglobal;
        var_nglobal += nslots;
    }
    return i;
}

static int define_var_typed(char *name, int len, int bsize,
                            int plevel, int is_decl, int etype) {
    return define_var_full(name, len, bsize, plevel, is_decl,
                           etype, -1, 1);
}

static int define_var(char *name, int len) {
    return define_var_typed(name, len, 8, 0, 0, 8);
}

/* --- プログラムの形 ---
 * プログラムは「文の並び + 任意の最後の式」でできている。
 * 文も式と同じく AST のノードで表す (NODE_ASSIGN など)。
 * 文の並びは node_next で数珠つなぎにしたリストで、
 * prog_stmts が先頭の文ノード (-1 なら文が無い)。
 * prog_final は最後の式の根 (無いときは -1 で、prog_has_final
 * で区別する)。どちらも parse_program が置く */
int prog_stmts;
int prog_final;
int prog_has_final;
/* main 関数の番号 (v12)。プログラムに main があれば
 * その番号、無ければ -1。main があるプログラムでは、
 * 実行は「関数の並びの後に、main を呼び出して止まる」
 * 形になり、外側の文は置けない */
int prog_main;

/* --- 関数の名簿 ---
 * 関数も変数と同じく名簿で管理する。関数 i 番について:
 *   func_names[i]     : 名前
 *   func_nparams[i]   : 引数の数 (0〜4、v22 で複数になった)
 *   func_param_var[i] : 引数の変数番号の並び [引数の数]
 *   func_body[i]      : 本体の文の並びの先頭ノード
 *   func_entry[i]     : 命令列の中での入口の命令番号
 *                       (第2層が生成のたびに決める)
 * 関数は最大288個まで (v46 で 224 → 256:
 * 浮動小数点の補助関数が増えて 224 を超えた。
 * v57 で 256 → 288: ループ最適化の補助関数が
 * 増えて、03-gen の TU が 264 個に達した。
 * v65 で上限は実行時の cap_funcs になった
 * (プリセットで 384: malloc や alloc 系の関数が
 * 増えて、セルフコンパイルの TU が 294 個に
 * 達したため 288 から引き上げた) */
char *func_names;
int *func_name_len;
int *func_nparams;
int *func_param_var;
int *func_ret_etype; /* 戻り値の型タグ (v35) */
char *func_ret_struct; /* 戻り値の構造体番号 + 1 (v37、
                             * 0 = なし。構造体を返す関数はポインタ
                             * でだけ返せるので、0 でなければ
                             * 「その構造体へのポインタを返す」) */
int *func_body;
int *func_entry;
/* プロトタイプ (v24): 宣言だけ先に書いて本体を後に置ける。
 *   func_has_body[i]: 本体まで読めたら 1
 *   func_called[i]  : 呼び出しが現れたら 1。最後まで
 *                     本体が無い関数が呼ばれていたら、
 *                     生成の入口でエラーにする */
int *func_has_body;
/* 関数が定義された入力ファイルの番号 (v58)。
 * 複数ファイル入力は連結して読むため、境目には
 * load_files が iwac:file と書いた印コメントを
 * 挟み、skip_spaces がそれを見て
 * parse_file_idx を進める。
 * インライン化は同じファイル内の呼び出しだけに
 * 限る (分割コンパイルと一括で生成が食い違わない
 * ようにするため) */
char *func_file;
char *func_static; /* ファイル範囲 static な関数
                             * なら 1 (v64) */
/* parse_file_idx は var_file の所で宣言した */
int *func_called;
int *func_sig;     /* その関数の署名番号 (v44) */
char *func_has_goto; /* goto かラベルを含む関数
                             * なら 1 (v68)。inline の
                             * 呼び先除外とループ変換の
                             * 切り替えに使う */
/* ラベルの名簿 (v68、設計は doc/goto.md):
 *   label_names[i * 32 + j] : 名前の文字 (変数名と
 *                             同じ置き方、31文字まで)
 *   label_name_len[i] : 名前の長さ
 *   label_owner[i]    : 持ち主の関数番号。ラベルは
 *                       関数単位の名前なので、検索は
 *                       持ち主が解析中の関数である
 *                       ものだけを相手にする
 *   label_defined[i]  : 定義 (名前:) が現れたら 1
 *   label_used[i]     : goto が現れたら 1。関数の
 *                       解析の終わりに、使われたのに
 *                       定義が無いものをエラーにする
 * 生成側の label_pos / label_chain は decls.c で
 * 宣言し、03-gen.c で定義する */
static char *label_names;
static int *label_name_len;
int *label_owner;
static char *label_defined;
static char *label_used;
int nlabels;
/* func_nlocals[288] : フレームの枠数 (引数を含む、v21)。
 * 変数の名簿の節で宣言してある (define_var が使うため) */
int nfunc;

/* 署名 (シグネチャ) の名簿 (v44、設計は doc/funcptr.md):
 * 関数ポインタの型は「戻り値の型 + 引数の型の並び」で
 * 決まる。同じ署名は同じ番号を共有する (intern)。
 *   sig_ret_etype[s] : 戻り値の型タグ
 *   sig_ret_plevel[s]: 戻り値のポインタ段数
 *   sig_ret_struct[s]: 戻り値の構造体番号 + 1 (0 = なし)
 *   sig_ret_fsig[s]  : 戻り値が関数ポインタなら、その
 *                      署名番号 + 1 (0 = なし)
 *   sig_nparams[s]   : 引数の数
 *   sig_petype[s * 8 + i] : 引数 i の型タグ
 *   sig_pplevel[s * 8 + i]: 引数 i のポインタ段数
 *   sig_pstruct[s * 8 + i]: 引数 i の構造体番号 + 1
 *   sig_pfsig[s * 8 + i]  : 引数 i が関数ポインタなら、その
 *                      署名番号 + 1 (0 = なし)
 * すべての関数も署名番号を持つ (func_sig)。関数ポインタ
 * の代入や受け渡しは、署名番号の一致で検査する */
int *sig_ret_etype;
char *sig_ret_plevel;
char *sig_ret_struct;
char *sig_ret_fsig;
char *sig_nparams;
char *sig_variadic;  /* 可変長の印 (v66) */
int *sig_petype;
char *sig_pplevel;
char *sig_pstruct;
char *sig_pfsig;
int nsig;

/* sig_intern へ引数の型を渡す作業場。引数を並べると
 * 8 個の上限 (iwac 自身の決まり) を超えるので、
 * 引数リストの部分はここへ置いてから呼ぶ */
int sig_scr_pet[8];
int sig_scr_ppl[8];
int sig_scr_pst[8];
int sig_scr_pfs[8];

/* 署名を名簿から引く。無ければ足す。ret_st と
 * sig_scr_pst は構造体番号そのもの (-1 = なし) で
 * 受け、ret_fs と sig_scr_pfs は「署名番号 + 1
 * (0 = なし)」の符号化で受ける。引数の型は作業場
 * sig_scr_* に置いてあること */
int sig_intern(int ret_et, int ret_pl, int ret_st,
                      int ret_fs, int np, int variadic) {
    for (int s = 0; s < nsig; s++) {
        if (sig_ret_etype[s] != ret_et ||
            sig_ret_plevel[s] != ret_pl ||
            sig_ret_struct[s] != ret_st + 1 ||
            sig_ret_fsig[s] != ret_fs ||
            sig_nparams[s] != np ||
            sig_variadic[s] != variadic)
            continue;
        int same = 1;
        for (int i = 0; i < np; i++) {
            if (sig_petype[s * 8 + i] != sig_scr_pet[i] ||
                sig_pplevel[s * 8 + i] != sig_scr_ppl[i] ||
                sig_pstruct[s * 8 + i] != sig_scr_pst[i] + 1 ||
                sig_pfsig[s * 8 + i] != sig_scr_pfs[i])
                same = 0;
        }
        if (same)
            return s;
    }
    if (nsig >= cap_sigs) {
        errmsg = sig_big_msg;
        return -1;
    }
    int s = nsig++;
    sig_ret_etype[s] = ret_et;
    sig_ret_plevel[s] = (char)ret_pl;
    sig_ret_struct[s] = (char)(ret_st + 1);
    sig_ret_fsig[s] = (char)ret_fs;
    sig_nparams[s] = (char)np;
    sig_variadic[s] = (char)variadic;
    for (int i = 0; i < np; i++) {
        sig_petype[s * 8 + i] = sig_scr_pet[i];
        sig_pplevel[s * 8 + i] = (char)sig_scr_ppl[i];
        sig_pstruct[s * 8 + i] = (char)(sig_scr_pst[i] + 1);
        sig_pfsig[s * 8 + i] = (char)sig_scr_pfs[i];
    }
    return s;
}

/* --- 配列の名簿 ---
 * 配列は変数と違い、メモリに置き場所が要る。置き場所は
 * スコープで違う (v26 でローカル配列が入った):
 *   グローバル配列: バイナリの「コード＋文字列の後ろ」の
 *     静的な領域にまとめて確保し、住所は文字列と同じく
 *     2パス生成で確定させる
 *   ローカル配列  : 宣言した関数のフレームの中。置き場所
 *     はフレームの底からの位置で表し、実行時は fp 相対で
 *     辿る。呼び出しごとに別の実体になる (再帰でも安全)
 * 配列 i 番について:
 *   arr_size[i] : 最初の [ ] の数 (1次元なら要素数、
 *                 2次元なら行数)
 *   arr_cols[i] : 2次元の列数 (1次元なら 0、v23)
 *   arr_esize[i]: 要素の大きさ (1 か 8 バイト、v23)。
 *                 宣言の型から決まる: ポインタの配列
 *                 (型に * が付く) は 8、char は 1、
 *                 それ以外は 8
 *   arr_owner[i]: 持ち主の関数番号。-1 ならグローバル
 *   arr_off[i]  : グローバル配列の、配列領域の中での
 *                 位置 (バイト単位)
 *   arr_foff[i] : ローカル配列の、フレーム内の配列
 *                 置き場 (変数の枠の並びの上) の中での
 *                 位置 (バイト単位、v26)
 *   arr_addr[i] : グローバル配列の確定した先頭アドレス
 *                 (第2層が決める。ローカルでは使わない)
 * 配列は最大128個、グローバルの合計 4MB まで
 * (v25 で実測に合わせて拡大) */
char *arr_names;
static int *arr_name_len;
int *arr_size;
int *arr_cols;
int *arr_esize;
int *arr_etype;   /* 要素の型タグ (v35) */
char *arr_struct;  /* 要素の構造体番号 + 1 (v37、0 = なし) */
char *arr_plevel;  /* 要素のポインタ段数 (v37) */
char *arr_fsig;    /* 要素が関数ポインタなら
                             * 署名番号 + 1 (v44、0 = なし) */
char *arr_qual;    /* 修飾子ビット (v64、var_qual と
                             * 同じ符号化) */
int *arr_owner;
static char *arr_file;  /* 定義した入力ファイル (static の見分け) */
static int *arr_scope;  /* var_scope と同じ作法 (v73) */
int *arr_off;
int *arr_foff;
unsigned int *arr_addr;
int narr;      /* 登録された配列の数 */
int arr_used;  /* グローバル配列領域の使用済みバイト数 */
/* 配列の初期値 (v40、設計は doc/array-init.md):
 *   arr_init_off[i]: 値プールの中の先頭 (要素単位)
 *   arr_init_cnt[i]: 書かれた要素の数 (0 = 初期値なし)
 *   arr_init_pool[]: 値そのもの (8バイト/要素で貯める)
 *   arr_init_end   : 初期値のバイトが届く末尾
 *                    (配列領域の中の位置。0 = 無し) */
int *arr_init_off;
int *arr_init_cnt;
long *arr_init_pool;
int arr_init_used;
int arr_init_end;
/* 配列初期化子の中の関数参照 (v44): 関数ポインタの
 * 配列の要素に関数名が書かれた場合、住所はリンク時に
 * しか決まらないので、池には 0 を置き、こちらに
 * 「池の位置 → 関数番号」を控える */
int *arr_fref_off;
int *arr_fref_func;
int arr_nfref;

/* 池の位置 pool_idx に関数参照があれば関数番号、
 * 無ければ -1 */
int fref_at(int pool_idx) {
    for (int i = 0; i < arr_nfref; i++)
        if (arr_fref_off[i] == pool_idx)
            return arr_fref_func[i];
    return -1;
}
/* func_arr_bytes[f]: 関数 f のフレームに入るローカル
 * 配列の合計バイト数 (v26)。フレーム長の計算 (第2層の
 * func_frame_size) が使う */
int *func_arr_bytes;

/* 名前の一致だけを見る小物 (変数の var_name_eq と同じ) */
static int arr_name_eq(int i, char *name, int len) {
    if (arr_name_len[i] != len)
        return 0;
    int j = 0;
    while (j < len && arr_names[i * 32 + j] == name[j])
        j++;
    return j == len;
}

/* 今見えている範囲で名前の配列を探す: まず解析中の
 * 関数のローカル、次にグローバル (変数の find_var と
 * 同じ作法)。あれば番号、無ければ -1 */
int find_array(char *name, int len) {
    if (parse_cur_func >= 0) {
        int local = -1;
        for (int i = narr - 1; i >= 0; i--) {
            if (arr_owner[i] == parse_cur_func &&
                arr_scope[i] >= 0 &&
                arr_name_eq(i, name, len)) {
                local = i;
                break;
            }
        }
        int s = sl_lookup(parse_cur_func, name, len, 1);
        if (s >= 0 && (local < 0 ||
                       sl_found_depth > arr_scope[local]))
            return s;
        if (local >= 0)
            return local;
    }
    for (int i = 0; i < narr; i++) {
        if (arr_owner[i] == -1 && arr_name_eq(i, name, len) &&
            !((arr_qual[i] & 1) &&
              arr_file[i] != (char)parse_file_idx))
            return i;
    }
    return -1;
}

/* ブロックのスコープ (v73、設計は doc/scope.md)。
 * 入るとき深さを増やし、出るときその深さで
 * 宣言されたものを「見えない」印にする */
static void scope_enter(void) {
    parse_scope_depth++;
}

static void scope_exit(void) {
    for (int i = 0; i < nvar; i++) {
        if (var_owner[i] == parse_cur_func &&
            var_scope[i] == parse_scope_depth)
            var_scope[i] = -2;
    }
    for (int i = 0; i < narr; i++) {
        if (arr_owner[i] == parse_cur_func &&
            arr_scope[i] == parse_scope_depth)
            arr_scope[i] = -2;
    }
    sl_scope_exit(parse_cur_func, parse_scope_depth);
    parse_scope_depth--;
}

/* --- 構造体の名簿 (v37、設計は doc/struct.md) ---
 * タグ表: 名前・大きさ・アラインメント・メンバの範囲。
 * 大きさは末尾パディング込み (C 互換レイアウト)。
 * メンバ表: 全タグのメンバを並べた1枚の表で、各メンバは
 * 名前・オフセット・型タグ・ポインタ段数・構造体番号
 * (-1 = 構造体でない)・配列の個数 (0 = 配列でない) と、
 * 所有タグ (smem_owner、タグ番号 + 1) を持つ。所有タグが
 * 要るのは、匿名構造体メンバ
 * (struct { ... } hq; の形。Berkeley DB 1.85 の
 * queue マクロ CIRCLEQ_ENTRY が展開する形) のためで、
 * 内側の定義のメンバが外側のメンバの間に割り込むので、
 * 「タグのメンバは表の中で連続している」という前提が
 * 成り立たない。メンバの引きは所有タグで絞る。
 * メンバ合計の上限は当初160だったが、locale (lconv) と
 * deflate の構造体が同居する gunzip の TU で173個に
 * 達したため224へ引き上げた (2026-12-21) */
char stag_names[32][32];
int stag_name_len[32];
int stag_size[32];
int stag_align[32];
int stag_mfirst[32];
int stag_mcount[32];
int stag_complete[32];  /* 0 = 未完成 (前方宣言だけ)、
                             * 1 = 完成、2 = 定義の途中 */
char stag_union[32];    /* union のタグなら 1 (v47) */
int nstag;
char smem_names[224][32];
int smem_name_len[224];
int smem_off[224];
int smem_etype[224];
int smem_plevel[224];
char smem_struct[224];  /* 構造体番号 + 1 (0 = なし) */
int smem_count[224];
char smem_fsig[224];   /* メンバが関数ポインタなら
                             * 署名番号 + 1 (v44、0 = なし) */
int smem_bitoff[224];  /* ビットフィールドのユニット
                             * 内のビット位置 (v67) */
int smem_bitw[224];    /* ビットフィールドの幅
                             * (0 = 通常のメンバ、v67) */
char smem_owner[224];  /* 所有タグ番号 + 1 (匿名
                             * 構造体メンバで内側の
                             * メンバが割り込むため) */
int nsmem;

/* --- enum の名簿 (v47、設計は doc/enum-union.md) ---
 * タグ表: 名前と、列挙子の表の中の範囲 (再定義の
 * 比較用)。列挙子の表: 全タグの列挙子を並べた1枚の
 * 表で、名前と値 (符号つき32ビットに限る) を持つ。
 * 式の中の列挙子は parse_primary_node が数のノードに
 * 化かすので、生成は enum を知らない */
char etag_names[32][32];
int etag_name_len[32];
int etag_efirst[32];
int etag_ecount[32];
int netag;
char *econ_names;
int *econ_name_len;
int *econ_val;
int necon;

/* タグ名から構造体を探す。あれば番号、無ければ -1 */
int find_struct_tag(char *name, int len) {
    for (int i = 0; i < nstag; i++) {
        if (stag_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && stag_names[i][j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* タグ tg のメンバから名前を探す。あればメンバ番号、
 * 無ければ -1。匿名構造体メンバでは内側のメンバが
 * 表の中で外側の間に割り込むので、範囲でなく
 * 所有タグ (smem_owner) で絞る */
static int find_member(int tg, char *name, int len) {
    for (int i = 0; i < nsmem; i++) {
        if (smem_owner[i] != tg + 1)
            continue;
        if (smem_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && smem_names[i][j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* タグ tg の k 番目 (0 から) のメンバ番号を返す。
 * 無ければ -1。初期化子がメンバを順に辿るために
 * 使う (find_member と同じく所有タグで絞る) */
int struct_member_at(int tg, int k) {
    for (int i = 0; i < nsmem; i++) {
        if (smem_owner[i] != tg + 1)
            continue;
        if (k == 0)
            return i;
        k--;
    }
    return -1;
}

/* タグ名から enum を探す。あれば番号、無ければ -1
 * (v47) */
int find_enum_tag(char *name, int len) {
    for (int i = 0; i < netag; i++) {
        if (etag_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && etag_names[i][j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* 構造体タグを未完成のまま名簿へ登録し、番号を返す。
 * 前方構造体 typedef (typedef struct sqlite3 sqlite3;
 * の形。Berkeley DB 1.85 の BUFHEAD、SQLite の
 * 最大の壁) と、定義前のタグへのポインタ使用のため。
 * C17 6.7.2.3: タグの宣言だけでは型は未完成で、
 * 後から struct タグ { ... }; で完成する。完成する
 * まではポインタ・引数・戻り値の型としてだけ使え、
 * 実体 (変数・sizeof・メンバアクセス・値メンバ) は
 * 完成後。既にあるタグならその番号を返す。タグの
 * 名前空間は enum と共有する (v47)。失敗は -1 で
 * 理由は errmsg に入れる */
int register_struct_tag(char *name, int len, int is_union) {
    int existing = find_struct_tag(name, len);
    if (existing >= 0)
        return existing;
    if (find_enum_tag(name, len) >= 0) {
        errmsg = "そのタグ名は enum で使われています";
        return -1;
    }
    if (nstag >= 32) {
        errmsg = "構造体は32個までです";
        return -1;
    }
    int tg = nstag++;
    for (int i = 0; i < len; i++)
        stag_names[tg][i] = name[i];
    stag_names[tg][len] = '\0';
    stag_name_len[tg] = len;
    stag_mfirst[tg] = nsmem;
    stag_mcount[tg] = 0;
    stag_size[tg] = 0;
    stag_align[tg] = 1;
    stag_complete[tg] = 0;
    stag_union[tg] = (char)is_union;
    return tg;
}

/* 名前から列挙子を探す。あれば番号、無ければ -1
 * (v47) */
int find_enum_const(char *name, int len) {
    for (int i = 0; i < necon; i++) {
        if (econ_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && econ_names[i * 32 + j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* 配列を名簿に登録し、番号を返す。rows は最初の [ ] の
 * 数、cols は2つ目の [ ] の数 (1次元なら 0)、esize は
 * 要素の大きさ。確保する大きさは 要素数 × esize バイト。
 * スコープの作法は変数と同じ (v26): 今のスコープ (解析中
 * の関数、またはファイル範囲) に同名の配列や、今見えて
 * いる同名の変数があればエラー。外側の同名は隠れる。
 * 宣言場所で置き場所が決まる: 関数の中ならフレーム、
 * 外なら静的な領域。失敗したら -1 */
int define_array_s(char *name, int len, int rows, int cols,
                          int esize, int etype, int strct, int plevel) {
    for (int i = 0; i < narr; i++) {
        if (arr_owner[i] == parse_cur_func &&
            arr_scope[i] == parse_scope_depth &&
            arr_name_eq(i, name, len) &&
            !((arr_qual[i] & 1) && parse_cur_func < 0 &&
              arr_file[i] != (char)parse_file_idx)) {
            /* ファイル範囲の配列は、大きさが同じなら
             * 再宣言を合併する (v33、C の仮定義と
             * 同じ考え方。分割コンパイルで共有の表を
             * 宣言し直すために要る)。大きさが違う
             * 再宣言は食い違いとして止める */
            if (parse_cur_func < 0 &&
                arr_size[i] == rows && arr_cols[i] == cols &&
                arr_esize[i] == esize && arr_etype[i] == etype &&
                arr_struct[i] == strct + 1 && arr_plevel[i] == plevel)
                return i;
            if (parse_cur_func < 0) {
                errmsg = "配列の大きさが宣言ごとに違います";
                return -1;
            }
            errmsg = "その名前は既に使われています";
            return -1;
        }
    }
    if (find_var(name, len) >= 0) {
        errmsg = "その名前は既に使われています";
        return -1;
    }
    if (narr >= cap_arrs) {
        errmsg = arr_big_msg;
        return -1;
    }
    int elems = cols > 0 ? rows * cols : rows;
    int bytes = elems * esize;
    if (parse_cur_func < 0 &&
        arr_used + bytes > 4194304) {
        errmsg = "配列の合計が大きすぎます (4MBまで)";
        return -1;
    }
    int i = narr++;
    for (int j = 0; j < len; j++)
        arr_names[i * 32 + j] = name[j];
    arr_name_len[i] = len;
    arr_size[i] = rows;
    arr_cols[i] = cols;
    arr_esize[i] = esize;
    arr_etype[i] = etype;
    arr_struct[i] = strct + 1;
    arr_plevel[i] = plevel;
    arr_qual[i] = 0;  /* 修飾子は宣言側が後で付ける (v64) */
    arr_owner[i] = parse_cur_func;
    arr_file[i] = (char)parse_file_idx;
    arr_scope[i] = parse_cur_func >= 0 ? parse_scope_depth : 0;
    if (parse_cur_func < 0) {
        /* グローバル配列の先頭は 8 バイト境界に
         * 揃える (v63、doc/data-align.md。v37 の
         * 構造体だけの揃えを一律にした) */
        if (arr_used % 8)
            arr_used += 8 - (arr_used % 8);
        arr_off[i] = arr_used;
        arr_used += bytes;
        arr_foff[i] = 0;
    } else {
        /* ローカル配列はフレームの底から詰める。要
         * 素が 8 バイトの配列の先頭が 8 バイト境界に
         * 来るよう、使う分を 8 の倍数に切り上げる */
        int alloc = (bytes + 7) & ~7;
        arr_foff[i] = func_arr_bytes[parse_cur_func];
        /* 要素への複合代入 (+= 等) は iwac の言語に
         * まだ無いので、展開した形で書く (本体の約束:
         * まだ作っていないものを使わない) */
        func_arr_bytes[parse_cur_func] =
            func_arr_bytes[parse_cur_func] + alloc;
        arr_off[i] = 0;
    }
    return i;
}

/* 名前 (場所と長さで渡す) の関数があればその番号、無ければ -1 */
int find_func(char *name, int len) {
    for (int i = 0; i < nfunc; i++) {
        if (func_name_len[i] != len)
            continue;
        int j = 0;
        while (j < len && func_names[i * 32 + j] == name[j])
            j++;
        if (j == len)
            return i;
    }
    return -1;
}

/* --- 文字列の置き場 (文字列テーブル) ---
 * プログラム中に出てきた文字列リテラルを全部溜める。
 * str_pool には各文字列のバイト列が、末尾の 0 (文字列の
 * 終わり印) 付きで連続して並ぶ。文字列 i 番は:
 *   str_off[i] : str_pool の中の開始位置
 *   str_len[i] : 長さ (末尾の 0 は含まない)
 * 実行時の住所 (str_addr) は第2層が決める (コードの後ろに
 * このプールをそのまま置くので、住所 = 読み込み先頭 +
 * コードのバイト数 + str_off[i]) */
char *str_pool;
int *str_off;
int *str_len;
int nstr;       /* 文字列の数 */
int str_used;   /* str_pool の使用済みバイト数 */
unsigned int *str_addr;  /* 第2層が確定させる住所 */

/* ノードを1つ作って、その番号を返す。失敗したら -1 */
int new_node(int kind, int val, int lhs, int rhs) {
    if (nnode >= cap_nodes) {
        errmsg = "プログラムが大きすぎます (ノード数上限)";
        return -1;
    }
    int i = nnode++;
    node_kind[i] = kind;
    node_val[i] = val;
    node_lhs[i] = lhs;
    node_rhs[i] = rhs;
    node_next[i] = -1;
    decl_init_clear(i);
    return i;
}

/* --- 字句を読む道具 --- */

char *cur;  /* 入力の「今読んでいる場所」 */

int is_digit(char c) {
    return c >= '0' && c <= '9';
}

/* 変数名 (識別子) に使える文字: 英字と _ で始まり、
 * その後は数字もよい (C と同じ約束) */
int is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
int is_ident_char(char c) {
    return is_ident_start(c) || is_digit(c);
}

/* 読み取ったばかりの識別子の置き場 */
char ident_buf[32];
int ident_len;

/* カーソルの位置から識別子を1つ読み、ident_buf に置く。
 * カーソルは識別子の直後まで進む。失敗したら 0 */
int parse_ident(void) {
    if (!is_ident_start(*cur)) {
        errmsg = "変数名が必要です";
        return 0;
    }
    ident_len = 0;
    while (is_ident_char(*cur)) {
        if (ident_len >= 31) {
            errmsg = "変数名が長すぎます (31文字まで)";
            return 0;
        }
        ident_buf[ident_len++] = *cur++;
    }
    return 1;
}

/* 空白は意味を持たないので読み飛ばす (字句解析の仕事) */
/* 空白とコメントを飛ばす。v10 で、ファイルから読む
 * プログラムのために改行 (と CR) と行コメント // も
 * 飛ばせるようにした。// から行末まではコメント。
 * 除算の / と見分けるのは「/ が2つ続いたらコメント」で、
 * 本物の C と同じ決め事 (文字列の中は対象外。文字列の
 * 読み取りはこの関数を通らないので "http://..." の
 * ような文字列も壊れない) */
void skip_spaces(void) {
    for (;;) {
        while (*cur == ' ' || *cur == '\t' || *cur == '\n' ||
               *cur == '\r')
            cur++;
        if (cur[0] == '/' && cur[1] == '/') {
            while (*cur != '\0' && *cur != '\n')
                cur++;
            continue;
        }
        if (cur[0] == '/' && cur[1] == '*') {
            /* ブロックコメント (v16): 閉じの印まで飛ばす。
             * 閉じが無ければ黙って終わりにせず字句の
             * エラーにする。この関数は戻り値で失敗を
             * 伝えられないので、印 (lex_failed) で伝える。
             * 中身がちょうど iwac:file のコメントは
             * 複数ファイル入力の境目の印 (v58):
             * ファイル番号を1つ進める */
            if (cur[2] == 'i' && cur[3] == 'w' &&
                cur[4] == 'a' && cur[5] == 'c' &&
                cur[6] == ':' && cur[7] == 'f' &&
                cur[8] == 'i' && cur[9] == 'l' &&
                cur[10] == 'e' && cur[11] == '*' &&
                cur[12] == '/') {
                if (parse_file_idx < 120)
                    parse_file_idx++;
                cur += 13;
                continue;
            }
            cur += 2;
            while (*cur != '\0' &&
                   !(cur[0] == '*' && cur[1] == '/'))
                cur++;
            if (*cur == '\0') {
                errmsg = "コメントが閉じていません (*/ が必要です)";
                lex_failed = 1;
                return;
            }
            cur += 2;
            continue;
        }
        return;
    }
}

/* カーソルの位置から数字を1つ読み、値を返す。
 * 失敗したら -1 を返し、理由を errmsg に置く。
 * 上限が 2047 なのは、この数が後で addi 命令の即値になり、
 * 即値が符号付き12ビット (正は 2047 まで) のため */
int num_suffix_u;  /* 直近のリテラルの接尾辞 (LP64 化:
                      * 型付け用。parse_number_node が読む) */
int num_suffix_l;
int parse_number_value(void) {
    if (!is_digit(*cur)) {
        errmsg = "数字が必要です";
        return -1;
    }
    /* v25: 上限を int の範囲まで広げた (大きな数は生成が
     * auipc + addi の組み合わせで作る)。接尾辞 (u / l の
     * 並び) は読み捨てる */
    /* 0 で始まる数字の並びは8進数 (C の決まり)。
     * 長らく10進として読んでいたため、sys/stat.h の
     * S_IFREG (0100000) や cat の 0100 が違う値に
     * なっていた (2026-12-16、dirent 移植で発覚) */
    long value = 0;
    int base = 10;
    if (cur[0] == '0' && is_digit(cur[1]))
        base = 8;
    while (is_digit(*cur)) {
        if (base == 8 && *cur >= '8') {
            errmsg = "8進数に 8 と 9 は使えません";
            return -1;
        }
        value = value * base + (*cur - '0');
        if (value > 2147483647L) {
            errmsg = "数字が大きすぎます";
            return -1;
        }
        cur++;
    }
    num_suffix_u = 0;
    num_suffix_l = 0;
    while (*cur == 'u' || *cur == 'U' || *cur == 'l' || *cur == 'L') {
        if (*cur == 'u' || *cur == 'U')
            num_suffix_u = 1;
        else
            num_suffix_l++;
        cur++;
    }
    return (int)value;
}

static int parse_sizeof_value(void);  /* sizeof の本体 (v48、
                                       * 定義は式の節) */
int size_type_of(int node);  /* sizeof の型の見積もり
                              * (02b-decl.c、v66 で移動) */
int expr_size(int node);     /* sizeof の大きさ (同上) */

/* 配列の大きさを読む (v47): 数字か、列挙子の名前か、
 * sizeof (v48)。どれでもなければカーソルを戻して
 * 数字として読む。失敗したら -1 (理由は errmsg) */
static int parse_const_primary(void);
int parse_const_value(void);
static int parse_const_tail(int v) {
    for (;;) {
        skip_spaces();
        char op = *cur;
        if (op != '+' && op != '-' && op != '*' && op != '/' &&
            op != '%' && op != '|' && op != '&' && op != '^' &&
            !(op == '<' && cur[1] == '<') &&
            !(op == '>' && cur[1] == '>'))
            return v;
        if (op == '<' || op == '>')
            cur++;
        cur++;
        int rhs = parse_const_primary();
        if (op == '+') v = v + rhs;
        else if (op == '-') v = v - rhs;
        else if (op == '*') v = v * rhs;
        else if (op == '/') v = rhs ? v / rhs : 0;
        else if (op == '%') v = rhs ? v % rhs : 0;
        else if (op == '|') v = v | rhs;
        else if (op == '&') v = v & rhs;
        else if (op == '^') v = v ^ rhs;
        else if (op == '<') v = v << rhs;
        else v = v >> rhs;
    }
}

static int parse_const_primary(void) {
    skip_spaces();
    /* かっこで囲んだ定数式と二項演算 (小物移植で
     * 配列の大きさに (UCHAR_MAX + 1) の形が出た)。
     * 優先順位は付けず左から順に計算する簡易形で、
     * 使えるのは + - * / % << >> | & ^ だけ */
    if (*cur == '(') {
        cur++;
        int v = parse_const_value();
        skip_spaces();
        if (*cur != ')') {
            errmsg = "定数式のかっこが閉じていません";
            return -1;
        }
        cur++;
        return v;
    }
    if (*cur == '-') {
        cur++;
        return -parse_const_primary();
    }
    if (is_ident_start(*cur)) {
        char *save = cur;
        if (parse_ident()) {
            /* "sizeof" の判定: ident_is の宣言がこの
             * ファイルでは後ろにあるので、ここだけ
             * 文字を直接比べる */
            char *w = "sizeof";
            int match = (ident_len == 6);
            for (int i = 0; match && i < 6; i++) {
                if (ident_buf[i] != w[i])
                    match = 0;
            }
            if (match)
                return parse_sizeof_value();
            int ec = find_enum_const(ident_buf, ident_len);
            if (ec >= 0)
                return econ_val[ec];
        }
        cur = save;
    }
    return parse_number_value();
}

int parse_const_value(void) {
    return parse_const_tail(parse_const_primary());
}

/* 16進数の1文字が表す値。16進数でなければ -1 */
int hex_value(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* ================================================================
 * 浮動小数点リテラルの変換 (v46、設計は doc/float.md):
 * 10進文字列 → IEEE 754 double のビットパターン。
 *
 * iwac 自身のソースでは浮動小数点が使えない (自己ホストの
 * 約束) ので、変換は整数演算だけで書く。ホストの strtod に
 * 頼ると、ホストで作った iwac と OS 上で作った iwac で
 * 結果が食い違う可能性が残り、固定点が崩れる。ここで
 * 正しく丸める (最近接偶数) 変換を自前で持つ。
 *
 * 作法: リテラルの値を M × 10^k (M は有意な数字の整数、
 * k は指数) と置き、k の符号で整数の比 A / B に直す:
 *   k >= 0 なら A = M × 10^k、B = 1
 *   k <  0 なら A = M、B = 10^(-k)
 * あとは A / B を2進の長除法 (復元法: 2倍して比べて
 * 引く) で上位ビットから取り出し、最後に最近接偶数で
 * 丸める。除算器そのものは要らず、多倍長整数 (128語 ×
 * 32ビット = 4096ビット) の「小さい数との掛け算・
 * シフト・比較・引き算」だけで足りる。
 * ================================================================ */

/* リテラルのビットパターンの置き場 (v46): 浮動小数点
 * リテラルのノード (NODE_NUMFP) は node_val にここの
 * 番号を持ち、生成がここからビットを取り出す。
 * 1つの翻訳単位で cap_fpbits 個まで (v65) */
long *fp_bits;
static int fp_nbits;

/* 多倍長の作業場 (32ビットずつ 128 語、リトルエンディアン) */
long fp_bn_a[128];
long fp_bn_b[128];
long fp_bn_c[128];

int alloc_parse_tables2(void);


/* 解析層の表の確保 (v65)。main の setup_tables から。
 * どれか1つでも失敗したら 0。名前の表は行を平らに
 * 確保し、[i * 行幅 + j] で引く (doc/malloc-caps.md) */
int alloc_parse_tables(void) {
    msg_num(func_big_msg, "関数は", cap_funcs, "個までです");
    msg_num(arr_big_msg, "配列は", cap_arrs, "個までです");
    msg_num(sig_big_msg, "関数の署名が多すぎます (", cap_sigs,
            "まで)");
    node_kind = xalloc(cap_nodes);
    node_val = (int *)xalloc((long)cap_nodes * 4);
    node_lhs = (int *)xalloc((long)cap_nodes * 4);
    node_rhs = (int *)xalloc((long)cap_nodes * 4);
    node_next = (int *)xalloc((long)cap_nodes * 4);
    node_etype = (int *)xalloc((long)cap_nodes * 4);
    node_qual_bits = xalloc(cap_nodes / 8);
    var_names = xalloc((long)cap_vars * 32);
    var_name_len = (int *)xalloc((long)cap_vars * 4);
    var_owner = (int *)xalloc((long)cap_vars * 4);
    var_scope = (int *)xalloc((long)cap_vars * 4);
    var_file = xalloc(cap_vars);
    var_slot = (int *)xalloc((long)cap_vars * 4);
    var_bsize = (int *)xalloc((long)cap_vars * 4);
    var_etype = (int *)xalloc((long)cap_vars * 4);
    var_struct = xalloc(cap_vars);
    var_plevel = (int *)xalloc((long)cap_vars * 4);
    var_fsig = xalloc(cap_vars);
    var_qual = xalloc(cap_vars);
    var_init_kind = (int *)xalloc((long)cap_vars * 4);
    var_init_val = (long *)xalloc((long)cap_vars * 8);
    func_nlocals = (int *)xalloc((long)cap_funcs * 4);
    func_names = xalloc((long)cap_funcs * 32);
    func_name_len = (int *)xalloc((long)cap_funcs * 4);
    func_nparams = (int *)xalloc((long)cap_funcs * 4);
    func_param_var = (int *)xalloc((long)cap_funcs * 8 * 4);
    func_ret_etype = (int *)xalloc((long)cap_funcs * 4);
    func_ret_struct = xalloc(cap_funcs);
    func_body = (int *)xalloc((long)cap_funcs * 4);
    func_entry = (int *)xalloc((long)cap_funcs * 4);
    func_has_body = (int *)xalloc((long)cap_funcs * 4);
    func_file = xalloc(cap_funcs);
    func_static = xalloc(cap_funcs);
    func_has_goto = xalloc(cap_funcs);
    label_names = xalloc((long)cap_labels * 32);
    label_name_len = (int *)xalloc((long)cap_labels * 4);
    label_owner = (int *)xalloc((long)cap_labels * 4);
    label_defined = xalloc(cap_labels);
    label_used = xalloc(cap_labels);
    func_called = (int *)xalloc((long)cap_funcs * 4);
    func_sig = (int *)xalloc((long)cap_funcs * 4);
    func_arr_bytes = (int *)xalloc((long)cap_funcs * 4);
    sig_ret_etype = (int *)xalloc((long)cap_sigs * 4);
    sig_ret_plevel = xalloc(cap_sigs);
    sig_ret_struct = xalloc(cap_sigs);
    sig_ret_fsig = xalloc(cap_sigs);
    sig_nparams = xalloc(cap_sigs);
    sig_variadic = xalloc(cap_sigs);
    sig_petype = (int *)xalloc((long)cap_sigs * 8 * 4);
    sig_pplevel = xalloc((long)cap_sigs * 8);
    sig_pstruct = xalloc((long)cap_sigs * 8);
    sig_pfsig = xalloc((long)cap_sigs * 8);
    if (!node_kind || !node_val || !node_lhs || !node_rhs ||
        !node_next || !node_etype || !node_qual_bits ||
        !var_names || !var_name_len || !var_owner || !var_scope ||
        !var_file ||
        !var_slot || !var_bsize || !var_etype || !var_struct ||
        !var_plevel || !var_fsig || !var_qual || !var_init_kind ||
        !var_init_val || !func_nlocals || !func_names ||
        !func_name_len || !func_nparams || !func_param_var ||
        !func_ret_etype || !func_ret_struct || !func_body ||
        !func_entry || !func_has_body || !func_file ||
        !func_static || !func_has_goto || !func_called ||
        !func_sig ||
        !label_names || !label_name_len || !label_owner ||
        !label_defined || !label_used ||
        !func_arr_bytes || !sig_ret_etype || !sig_ret_plevel ||
        !sig_ret_struct || !sig_ret_fsig || !sig_nparams ||
        !sig_variadic ||
        !sig_petype || !sig_pplevel || !sig_pstruct || !sig_pfsig)
        return 0;
    return alloc_parse_tables2();
}

/* alloc_parse_tables の続き (配列・文字列・浮動小数点・
 * enum の表) */
static int alloc_parse_tables2(void) {
    arr_names = xalloc((long)cap_arrs * 32);
    arr_name_len = (int *)xalloc((long)cap_arrs * 4);
    arr_size = (int *)xalloc((long)cap_arrs * 4);
    arr_cols = (int *)xalloc((long)cap_arrs * 4);
    arr_esize = (int *)xalloc((long)cap_arrs * 4);
    arr_etype = (int *)xalloc((long)cap_arrs * 4);
    arr_struct = xalloc(cap_arrs);
    arr_plevel = xalloc(cap_arrs);
    arr_fsig = xalloc(cap_arrs);
    arr_qual = xalloc(cap_arrs);
    arr_owner = (int *)xalloc((long)cap_arrs * 4);
    arr_file = xalloc(cap_arrs);
    arr_scope = (int *)xalloc((long)cap_arrs * 4);
    arr_off = (int *)xalloc((long)cap_arrs * 4);
    arr_foff = (int *)xalloc((long)cap_arrs * 4);
    arr_addr = (unsigned int *)xalloc((long)cap_arrs * 4);
    arr_init_off = (int *)xalloc((long)cap_arrs * 4);
    arr_init_cnt = (int *)xalloc((long)cap_arrs * 4);
    arr_init_pool = (long *)xalloc((long)cap_arrpool * 8);
    arr_fref_off = (int *)xalloc((long)cap_fref * 4);
    arr_fref_func = (int *)xalloc((long)cap_fref * 4);
    str_pool = xalloc(cap_strpool);
    str_off = (int *)xalloc((long)cap_strs * 4);
    str_len = (int *)xalloc((long)cap_strs * 4);
    str_addr = (unsigned int *)xalloc((long)cap_strs * 4);
    fp_bits = (long *)xalloc((long)cap_fpbits * 8);
    econ_names = xalloc((long)cap_econ * 32);
    econ_name_len = (int *)xalloc((long)cap_econ * 4);
    econ_val = (int *)xalloc((long)cap_econ * 4);
    if (!arr_names || !arr_name_len || !arr_size || !arr_cols ||
        !arr_esize || !arr_etype || !arr_struct || !arr_plevel ||
        !arr_fsig || !arr_qual || !arr_owner || !arr_file || !arr_scope ||
        !arr_off ||
        !arr_foff || !arr_addr || !arr_init_off || !arr_init_cnt ||
        !arr_init_pool || !arr_fref_off || !arr_fref_func ||
        !str_pool || !str_off || !str_len || !str_addr ||
        !fp_bits || !econ_names || !econ_name_len || !econ_val)
        return 0;
    return 1;
}

/* 浮動小数点リテラルの変換器 (v46) の本体は新断片
 * src/02c-fpconv.c へ分けた (v37 で宣言まわりを
 * 02b-decl.c へ分けたのと同じ容量対策: 02-parse の
 * 翻訳単位が断片プロファイルの上限に触れたため)。
 * ここには前方宣言だけを元の位置に残す。本体が
 * 後ろの断片にあっても、名前の登録順 (一括コンパイル
 * での初出順) が変わらないようにするためで、
 * src/decls.c の並びとも一致する */
void bn_clear(long *w);
int bn_is_zero(long *w);
int bn_bitlen(long *w);
int bn_mul_small(long *w, long m);
void bn_add_small(long *w, long v);
int bn_shl(long *dst, long *src, int sh);
void bn_copy(long *dst, long *src);
int bn_cmp(long *a, long *b);
void bn_sub(long *a, long *b);
int fp_feed(int d);
int fp_parse_bits(char *s, int len, long *out);
int fp_parse_bits_f32(char *s, int len, long *out);
long fp_bits_from_long(long v);
long fp_f32_bits_from_long(long v);
long fp_f32_bits_from_f64_bits(long d);
long fp_f64_bits_from_f32_bits(long f);

/* 数字を1桁ずつ M (fp_bn_a) へ取り込むための控え。
 * 末尾の 0 は、後ろに有意な数字が来たときだけ取り込む
 * (「1 の後ろに 0 が2000個」のようなリテラルで M が
 * 無駄に膨らまないように)。取り込んだ桁数は
 * fp_folded、保留中の 0 の数は fp_pend に数える */
int fp_pend;
int fp_folded;


/* 数字を読み、その NODE_NUM ノードを作って番号を返す。
 * 10進数は従来どおり 2047 まで (式の項用)。
 * 0x で始まる16進数は「アドレスを書くための数」として
 * 32ビットまで許す。値そのものが大きい数の扱いは第2層で
 * 行う (addi では入らないので住所の材料と同じ作り方で
 * レジスタに作る) */
static int parse_number_node(void) {
    /* 浮動小数点リテラル (v46): 数字の並びに "." か
     * 指数部 (e / E) が続けば double のリテラル。
     * "." から始まる形は材料の段に来ない (数字から
     * 始まるものだけがここへ来る) ので、メンバ
     * アクセスの "." とは衝突しない。16進は下の
     * 枝が先に拾う (0x の x で数字の走査が止まる) */
    {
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
            long bits;
            int is_f32 = 0;
            char *q = p;
            while (*q == 'f' || *q == 'F' || *q == 'l' || *q == 'L') {
                if (*q == 'f' || *q == 'F')
                    is_f32 = 1;
                q++;
            }
            if (is_f32) {
                if (!fp_parse_bits_f32(cur, (int)(p - cur), &bits))
                    return -1;
            } else {
                if (!fp_parse_bits(cur, (int)(p - cur), &bits))
                    return -1;
            }
            cur = q;
            if (fp_nbits >= cap_fpbits) {
                errmsg = "浮動小数点リテラルが多すぎます";
                return -1;
            }
            fp_bits[fp_nbits] = bits;
            int nd = new_node(NODE_NUMFP, fp_nbits++, 0, 0);
            if (nd >= 0)
                node_etype[nd] = is_f32 ? 4 + 64 : 8 + 64;
            return nd;
        }
    }
    if (cur[0] == '0' && (cur[1] == 'x' || cur[1] == 'X')) {
        cur += 2;
        if (hex_value(*cur) < 0) {
            errmsg = "0x の後には16進数の数字が必要です";
            return -1;
        }
        unsigned long value = 0;
        while (hex_value(*cur) >= 0) {
            value = value * 16ul + (unsigned long)hex_value(*cur);
            if (value > 0xFFFFFFFFul) {
                errmsg = "16進数が大きすぎます (32ビットまで)";
                return -1;
            }
            cur++;
        }
        /* 接尾辞 (u / l の並び) は型付けに使う
         * (LP64 化。v25 までは読み捨てていた) */
        num_suffix_u = 0;
        num_suffix_l = 0;
        while (*cur == 'u' || *cur == 'U' || *cur == 'l' ||
               *cur == 'L') {
            if (*cur == 'u' || *cur == 'U')
                num_suffix_u = 1;
            else
                num_suffix_l++;
            cur++;
        }
        /* しまう前に、32ビットのパターンを int の
         * 符号付きの範囲 (-2^31 .. 2^31-1) に畳む。
         * キャスト任せにすると、GCC では負の数になる
         * のに iwac では (幅が全部64ビットなので) 正の
         * 大きな数のままになり、読む側 (eval_const や
         * gen_load_leaf) の結果が作ったコンパイラで
         * 食い違って固定点にならない (v27 のセルフ
         * ホストで発覚)。畳む計算自体が両方で同じに
         * なるよう、キャストには頼らない */
        long sval = (long)(unsigned int)value;
        if (sval >= 0x80000000)
            sval = sval - 0x80000000 - 0x80000000;
        int nd = new_node(NODE_NUM, (int)sval, 0, 0);
        if (nd >= 0) {
            /* 16進リテラルの型 (C17 6.4.4.1):
             * 接尾辞なしは int → unsigned int →
             * long の順で収まる型。u は unsigned
             * int、l は long、ul は unsigned long */
            if (num_suffix_l >= 1)
                node_etype[nd] = num_suffix_u ?
                    8 + 16 + 32 : 8 + 32;
            else if (num_suffix_u || value > 2147483647ul)
                node_etype[nd] = 4 + 16 + 32;
            else
                node_etype[nd] = 4 + 32;
        }
        return nd;
    }
    int value = parse_number_value();
    if (value < 0)
        return -1;
    {
        int nd = new_node(NODE_NUM, value, 0, 0);
        if (nd >= 0) {
            /* 10進・8進リテラルの型: 接尾辞なしは
             * int (上限が int の範囲のため)。
             * u は unsigned int、l は long、
             * ul は unsigned long */
            if (num_suffix_l >= 1)
                node_etype[nd] = num_suffix_u ?
                    8 + 16 + 32 : 8 + 32;
            else if (num_suffix_u)
                node_etype[nd] = 4 + 16 + 32;
            else
                node_etype[nd] = 4 + 32;
        }
        return nd;
    }
}

/* 文字列リテラルを読み、文字列テーブルに登録して、その
 * NODE_STR ノードを作る。カーソルは開きの '"' の位置にある
 * 前提。エスケープは \n (改行) \t (タブ) \r \\ \" (v25 で \r を追加)。
 * 閉じの '"' が無い、知らないエスケープ、長すぎる文字列は
 * エラー。成功したらノード番号、失敗したら -1 を返す */
int parse_string_node(void) {
    if (nstr >= cap_strs) {
        errmsg = "文字列が多すぎます";
        return -1;
    }
    int idx = nstr;
    int start = str_used;
    int len = 0;
    cur++;  /* 開きの '"' を飛ばす */
    for (;;) {
        char c = *cur;
        if (c == '\0') {
            errmsg = "文字列が閉じていません (\" が必要です)";
            return -1;
        }
        if (c == '"') {
            cur++;
            /* 隣り合う文字列リテラルはつなげる (tail の usage) */
            skip_spaces();
            if (*cur == '"') {
                cur++;
                continue;
            }
            break;
        }
        if (c == '\\') {
            cur++;
            if (*cur == 'n')
                c = '\n';
            else if (*cur == 't')
                c = '\t';
            else if (*cur == 'r')
                c = '\r';
            else if (*cur == 'a')
                c = 7;
            else if (*cur == 'b')
                c = 8;
            else if (*cur == 'f')
                c = 12;
            else if (*cur == 'v')
                c = 11;
            else if (*cur == '\\')
                c = '\\';
            else if (*cur == '"')
                c = '"';
            else if (*cur >= '0' && *cur <= '7') {
                /* 8進エスケープ: 最大3桁 (cat の '\177' 等) */
                int v = 0;
                int n = 0;
                while (n < 3 && *cur >= '0' && *cur <= '7') {
                    v = v * 8 + (*cur - '0');
                    cur++;
                    n++;
                }
                cur--;
                c = (char)v;
            } else {
                errmsg = "使えるエスケープは \\n \\t \\r \\\\ \\\" と8進数だけです";
                return -1;
            }
        }
        if (str_used >= cap_strpool - 1) {
            errmsg = "文字列が長すぎます";
            return -1;
        }
        str_pool[str_used++] = c;
        len++;
        cur++;
    }
    /* C の文字列の約束: 末尾に 0 を置く (print loop が
     * 「0 が来たら終わり」と判定するための目印) */
    str_pool[str_used++] = '\0';
    str_off[idx] = start;
    str_len[idx] = len;
    nstr++;
    return new_node(NODE_STR, idx, 0, 0);
}

/* 式全体を読む関数は、この下で定義する (かっこの中身が
 * 式全体なので、互いに呼び合う)。先に宣言だけ置く。
 * expect_char も下で定義する道具の先行宣言 */
int parse_expr(void);
int parse_comma_expr(void);
int parse_type(void);
int parse_struct_def(void);
int struct_def_no_semi;  /* キャストの判定で先に使う (v25) */
int parse_type_etype;   /* 型タグ (本体は型の節、v35) */
int parse_type_plevel;  /* ポインタの段数 (同上) */
int parse_type_struct;  /* 構造体番号 (同上、v37) */
int parse_type_quals;   /* 修飾子の生ビット (v64:
                               * 1 = static、2 = const、
                               * 4 = volatile) */
int parse_rel_expr(void);  /* eq の段から呼ばれる (v11) */
int parse_unary_expr(void); /* 単項の段 (v19)。文からも使う */
int expect_char(char c, char *msg);
int ident_is(char *word);  /* syscall3 の判定で先に使う (v27) */

/* 呼び出しの引数リストを読む (v22): 「(」は消費済みの前提で、
 * 引数の式をカンマ区切りで読み、「)」まで消費する。
 * 結果は node_next で繋いだ式の並びで、先頭を *head_out へ
 * 置く (引数なしは -1)。個数は関数の定義と照合する。
 * 引数は最大8つ (a0〜a7 で渡す呼び出し規約のため。
 * v25 で 4 から 8 に拡大)。
 * 式の材料 (parse_primary_node) からも、呼び出し文
 * (parse_stmt) からも使う共通の道具。成功 1、失敗 0 */
/* 呼び出しの引数の並びを読む (v44 で引数の数を引く形に
 * 一般化): '(' は消費済み、')' までを読む。引数の数が
 * nparams と合わなければエラー。引数の並びの先頭を
 * *head_out に入れる (引数なしなら -1) */
static int parse_call_list_n(int nparams, int variadic,
                             int *head_out) {
    int head = -1;
    int tail = -1;
    int n = 0;
    skip_spaces();
    if (*cur == ')') {
        cur++;
        if (nparams != 0) {
            errmsg = "引数の数が関数の定義と合いません";
            return 0;
        }
        *head_out = -1;
        return 1;
    }
    for (;;) {
        if (n >= 8) {
            errmsg = "引数は8つまでです";
            return 0;
        }
        int arg = parse_expr();
        if (arg < 0)
            return 0;
        if (head < 0)
            head = arg;
        else
            node_next[tail] = arg;
        tail = arg;
        n++;
        skip_spaces();
        if (*cur == ',') {
            cur++;
            continue;
        }
        break;
    }
    if (!expect_char(')', "呼び出しの後には ) が必要です"))
        return 0;
    if (variadic == 1 ? n < nparams :
        variadic == 2 ? 0 : n != nparams) {
        /* 可変長 (v66) では名前つきの数以上ならよい。
         * 引数の型を書かない形 (variadic == 2、C89 の
         * int (*)()) では数は検査しない */
        errmsg = "引数の数が関数の定義と合いません";
        return 0;
    }
    *head_out = head;
    return 1;
}

/* 直接呼び出しの引数 (v22〜): 相手の関数の名簿で
 * 数の検査をして、呼ばれた印を付ける */
static int parse_call_list(int f, int *head_out) {
    if (!parse_call_list_n(func_nparams[f],
                           sig_variadic[func_sig[f]], head_out))
        return 0;
    func_called[f] = 1;  /* 呼ばれた印 (未定義検査用、v24) */
    return 1;
}

/* 式の材料 (primary) を1つ読む: 数、変数、文字列、
 * かっこで囲んだ式、または *材料 (ポインタの先の1バイト)。
 * 変数は名簿にあるものだけが使える。代入されていない変数を
 * 使うのはエラー (「いつか入るはず」の値で計算しないため。
 * この小さい言語では、使う前に必ず代入文が先にある書き方)。
 * 成功したらノード番号、失敗したら -1 を返す */
/* 文字リテラルを読む (v16): 'a' の形。中身は1文字か
 * エスケープ1つ。値はその文字コードで、数のノードになる。
 * エスケープは文字列のもの (\n \t \r \\ \") に \' と \0 を
 * 加えた6つ。空 ('')、2文字以上、閉じ忘れはエラー。
 * 成功したらノード番号、失敗したら -1 を返す */
static int parse_char_node(void) {
    cur++;  /* 開きの ' を飛ばす */
    int value;
    if (*cur == '\\') {
        cur++;
        if (*cur == 'n')
            value = '\n';
        else if (*cur == 't')
            value = '\t';
        else if (*cur == 'r')
            value = '\r';
        else if (*cur == 'a')
            value = 7;
        else if (*cur == 'b')
            value = 8;
        else if (*cur == 'f')
            value = 12;
        else if (*cur == 'v')
            value = 11;
        else if (*cur == '0' && !(cur[1] >= '0' && cur[1] <= '7'))
            value = 0;
        else if (*cur == '\\')
            value = '\\';
        else if (*cur == '\'')
            value = '\'';
        else if (*cur == '"')
            value = '"';
        else if (*cur >= '0' && *cur <= '7') {
            /* 8進エスケープ: 最大3桁 (cat の '\177' 等) */
            int v = 0;
            int n = 0;
            while (n < 3 && *cur >= '0' && *cur <= '7') {
                v = v * 8 + (*cur - '0');
                cur++;
                n++;
            }
            cur--;
            value = v;
        } else {
            errmsg = "使えるエスケープは \\n \\t \\r \\0 \\\\ \\' \\\" と8進数だけです";
            return -1;
        }
        cur++;
    } else if (*cur == '\'' || *cur == '\0') {
        errmsg = "文字リテラルが空か、閉じていません";
        return -1;
    } else {
        value = (unsigned char)*cur;
        cur++;
    }
    if (*cur != '\'') {
        errmsg = "文字リテラルは1文字だけです (閉じの ' が必要です)";
        return -1;
    }
    cur++;
    return new_node(NODE_NUM, value, 0, 0);
}

/* sizeof の本体 (v48): 「sizeof」の識別子の直後から
 * 読み、大きさを返す。失敗は -1 (理由は errmsg)。
 * まず型として読んでみて (キャストの判定と同じ
 * 巻き戻し)、型でなければ単項式として読み、評価
 * せずに木から大きさだけを求める (木は捨てる)。
 * parse_primary_node と parse_const_value
 * (配列の大きさ) の両方から使う */
static int parse_sizeof_value(void) {
    skip_spaces();
    if (*cur == '(') {
        char *save = cur;
        cur++;
        skip_spaces();
        if (parse_type()) {
            skip_spaces();
            if (*cur == ')') {
                cur++;
                if (parse_type_plevel >= 1)
                    return 8;
                if (parse_type_struct >= 0) {
                    if (stag_complete[parse_type_struct] != 1) {
                        errmsg = "未完成の構造体の sizeof はできません";
                        return -1;
                    }
                    return stag_size[parse_type_struct];
                }
                return parse_type_etype & 15;
            }
        }
        cur = save;
    }
    int operand = parse_unary_expr();
    if (operand < 0)
        return -1;
    int sz = expr_size(operand);
    if (sz == 0) {
        /* 大きさ 0 は未完成の構造体 (完成した型の
         * 大きさは 1 以上)。*ポインタ の形もここ */
        errmsg = "未完成の構造体の sizeof はできません";
        return -1;
    }
    if (sz < 0) {
        errmsg = "sizeof で大きさが分からない式です";
        return -1;
    }
    return sz;
}

int parse_primary_node(void) {
    skip_spaces();
    if (is_digit(*cur))
        return parse_number_node();
    if (*cur == '"')
        return parse_string_node();
    if (*cur == '\'')
        return parse_char_node();
    if (*cur == 'L' && cur[1] == '\'') {
        /* ワイド文字リテラル L'x' は通常の文字として読む
         * (uniq の L'?'。バイト単位の割り切り) */
        cur++;
        return parse_char_node();
    }
    if (*cur == '(') {
        /* かっこ: 中身は式全体。かっこ自体は木を作らず、
         * 中身の木をそのまま返す (優先順位の指定だけが役目) */
        cur++;
        int inner = parse_comma_expr();
        if (inner < 0)
            return -1;
        if (!expect_char(')', "かっこの閉じ ) が必要です"))
            return -1;
        return inner;
    }
    /* ポインタ読み (*) は v19 から単項の段 (parse_unary_expr)
     * の仕事になった ( *p++ のような形を通すため)。
     * ここ (材料) には演算子は来ない */
    if (is_ident_start(*cur)) {
        if (!parse_ident())
            return -1;
        if (ident_is("sizeof")) {
            /* sizeof ( 型 ) (v37) と sizeof 式 (v48):
             * 解析時に値が決まる定数。本体は
             * parse_sizeof_value (設計は
             * doc/dowhile-sizeof.md) */
            int sz = parse_sizeof_value();
            if (sz < 0)
                return -1;
            int nd = new_node(NODE_NUM, sz, 0, 0);
            if (nd >= 0)
                /* sizeof の型は size_t (unsigned long) */
                node_etype[nd] = 8 + 16 + 32;
            return nd;
        }
        if (ident_is("syscall3")) {
            /* 組み込み syscall3(番号, a0, a1, a2) (v27):
             * KosabaOS のシステムコールを直接呼ぶ式。
             * putc と同じ予約の名前で、ユーザーの関数
             * より先に拾う。引数は4つ固定 */
            skip_spaces();
            if (*cur != '(') {
                errmsg = "syscall3 の後には ( が必要です";
                return -1;
            }
            cur++;
            int argnodes[4];
            for (int i = 0; i < 4; i++) {
                int a = parse_expr();
                if (a < 0)
                    return -1;
                argnodes[i] = a;
                skip_spaces();
                if (i < 3) {
                    if (*cur != ',') {
                        errmsg = "syscall3 の引数は4つです (番号, a0, a1, a2)";
                        return -1;
                    }
                    cur++;
                }
            }
            if (!expect_char(')', "syscall3 の後には ) が必要です"))
                return -1;
            for (int i = 0; i < 3; i++)
                node_next[argnodes[i]] = argnodes[i + 1];
            node_next[argnodes[3]] = -1;
            return new_node(NODE_SYSCALL3, 0, argnodes[0], 0);
        }
        if (ident_is("va_start") || ident_is("va_arg") ||
            ident_is("va_end")) {
            /* 組み込み va_start / va_arg / va_end (v66、
             * 設計は doc/varargs.md)。syscall3 と同じく
             * ユーザーの関数より先に拾う予約の名前。
             * va_list はただのポインタ変数として使う */
            int which = ident_is("va_start") ? 1 :
                        ident_is("va_arg") ? 2 : 3;
            skip_spaces();
            if (*cur != '(') {
                errmsg = "va_start / va_arg / va_end の後には ( が必要です";
                return -1;
            }
            cur++;
            skip_spaces();
            if (!parse_ident()) {
                errmsg = "第1引数は va_list の変数名です";
                return -1;
            }
            int ap = find_var(ident_buf, ident_len);
            if (ap < 0) {
                errmsg = "va_list の変数が見つかりません";
                return -1;
            }
            if (var_plevel[ap] < 1) {
                errmsg = "va_list はポインタ変数で宣言します (例: char *ap)";
                return -1;
            }
            if (which == 3) {
                /* va_end: 何もしない (置き場だけ用意) */
                if (!expect_char(')', "va_end の後には ) が必要です"))
                    return -1;
                return new_node(NODE_VA_END, ap, 0, 0);
            }
            skip_spaces();
            if (*cur != ',') {
                errmsg = "va_start / va_arg の引数は2つです";
                return -1;
            }
            cur++;
            skip_spaces();
            if (which == 1) {
                /* va_start(ap, 最後の名前つき引数):
                 * 囲みの関数が可変長で、第2引数がその
                 * 最後の引数の名前であることを確かめる */
                if (!parse_ident()) {
                    errmsg = "va_start の第2引数は最後の名前つき引数の名前です";
                    return -1;
                }
                if (parse_cur_func < 0 ||
                    !sig_variadic[func_sig[parse_cur_func]]) {
                    errmsg = "va_start は可変長関数の中で使います";
                    return -1;
                }
                int np = func_nparams[parse_cur_func];
                int lastvar =
                    func_param_var[parse_cur_func * 8 + np - 1];
                int same = ident_len == var_name_len[lastvar];
                for (int i = 0; same && i < ident_len; i++)
                    if (ident_buf[i] !=
                        var_names[lastvar * 32 + i])
                        same = 0;
                if (!same) {
                    errmsg = "va_start の第2引数は最後の名前つき引数の名前です";
                    return -1;
                }
                if (!expect_char(')', "va_start の後には ) が必要です"))
                    return -1;
                /* 名前つきの数は解析時に焼き込む
                 * (node_rhs。生成側はそれだけを見る) */
                return new_node(NODE_VA_START, ap, 0, np);
            }
            /* va_arg(ap, 型): 第2引数は式でなく型。
             * sizeof と同じ特殊形 (v48 の前例) */
            if (!parse_type()) {
                errmsg = "va_arg の第2引数は型です";
                return -1;
            }
            int et = parse_type_etype;
            int pl = parse_type_plevel;
            if (parse_type_struct >= 0 && pl == 0) {
                errmsg = "va_arg で構造体は読めません";
                return -1;
            }
            if (pl == 0 && !(et & 64) && (et & 15) < 4) {
                /* 既定の格上げで小さい型は int32 に
                 * なっている (設計メモの決まり) */
                errmsg = "小さい型は格上げされているので int で読んでください";
                return -1;
            }
            if (!expect_char(')', "va_arg の後には ) が必要です"))
                return -1;
            return new_node(NODE_VA_ARG, ap, pl > 0 ? 8 : et,
                            pl);
        }
        /* 関数の名前で、次が '(' なら呼び出し (v22 で式に
         * なった)。戻り値が式の材料になる。呼べるのは
         * 定義済みの関数だけ (「使う前に定義」の約束)。
         * '(' が続かなければ、その関数の住所そのものが
         * 値になる (v44、関数ポインタへの代入や初期化で
         * 使う。C の「名前は住所に化ける」と同じ) */
        int f = find_func(ident_buf, ident_len);
        if (f >= 0 && find_var(ident_buf, ident_len) < 0 &&
            find_array(ident_buf, ident_len) < 0) {
            /* 同名の変数・配列があればそちらが隠す
             * (tail の lines 変数と lines 関数) */
            skip_spaces();
            if (*cur == '(') {
                cur++;
                int args;
                if (!parse_call_list(f, &args))
                    return -1;
                return new_node(NODE_CALL, f, args, 0);
            }
            func_called[f] = 1;  /* 住所を取られた関数も
                                  * 本体が要る (v44) */
            return new_node(NODE_FADDR, f, 0, 0);
        }
        /* 配列の名前なら、要素読みか「先頭アドレス」か */
        int arr = find_array(ident_buf, ident_len);
        if (arr >= 0) {
            skip_spaces();
            if (*cur == '[') {
                /* 要素読み: 名前 [ 添字の式 ] */
                cur++;
                int idx = parse_expr();
                if (idx < 0)
                    return -1;
                if (!expect_char(']', "添字の後には ] が必要です"))
                    return -1;
                skip_spaces();
                if (*cur == '[' && arr_cols[arr] > 0) {
                    /* もう1つ添字が続けば、2次元の要素 (v23)。
                     * 1次元で要素がポインタなら、2つ目の添字は
                     * 後置の段が読む (v77: args[1][0]) */
                    cur++;
                    int idx2 = parse_expr();
                    if (idx2 < 0)
                        return -1;
                    if (!expect_char(']', "添字の後には ] が必要です"))
                        return -1;
                    return new_node(NODE_INDEX2, arr, idx, idx2);
                }
                if (arr_cols[arr] > 0)
                    /* 2次元で添字が1つだけなら、行の先頭
                     * アドレスが値になる (v23) */
                    return new_node(NODE_ROWADDR, arr, 0, idx);
                return new_node(NODE_INDEX, arr, 0, idx);
            }
            /* 添字が無ければ、配列の先頭アドレスが値になる
             * (関数に渡したり、ポインタ変数に入れたり) */
            return new_node(NODE_ARRAY, arr, 0, 0);
        }
        int var = find_var(ident_buf, ident_len);
        if (var < 0) {
            /* 列挙子なら数のノードに化ける (v47)。
             * 負の値は NODE_NEG で包む: NODE_NUM の
             * ままでは eval_const が符号なし32ビット
             * として扱い、case ラベルや初期化子で
             * 式の値と食い違うため (-1 のリテラルが
             * 解析される形に揃える) */
            int ec = find_enum_const(ident_buf, ident_len);
            if (ec >= 0) {
                int v = econ_val[ec];
                if (v >= 0)
                    return new_node(NODE_NUM, v, 0, 0);
                return new_node(NODE_NEG, 0,
                                new_node(NODE_NUM, -v, 0, 0), 0);
            }
            errmsg = "代入されていない変数が使われました";
            return -1;
        }
        skip_spaces();
        if (*cur == '[') {
            /* ポインタの添字読み (v23): p[i] は
             * *(p + i × 指す先の大きさ) と同じ意味。
             * ポインタとして宣言された変数だけに付く */
            if (var_plevel[var] < 1) {
                errmsg = "添字 [ ] を付けられるのは配列かポインタだけです";
                return -1;
            }
            cur++;
            int idx = parse_expr();
            if (idx < 0)
                return -1;
            if (!expect_char(']', "添字の後には ] が必要です"))
                return -1;
            return new_node(NODE_PINDEX, var, 0, idx);
        }
        return new_node(NODE_VAR, var, 0, 0);
    }
    errmsg = "数か変数が必要です";
    return -1;
}

/* 後置の段 (v19): 材料の後ろに ++ / -- が付いたら包む。
 * 相手は変数だけ (今のところ)。*p++ の p や、添字の中の
 * i++ がここで読まれる */
/* 要素を表すノードか (添字読みの3種)。++ / -- と
 * 単項 & の相手の判定に使う (v25)。
 * NODE_DEREF も含める: ポインタメンバの要素
 * p->dir[i] は *(p->dir + i) として読まれるので、
 * その ++ / -- の相手はこの形になる
 * (Berkeley DB 1.85 hash.c の hashp->dir[i]。
 * 2026-12-25)。(*p)++ や ++*p も同じ道で受ける */
static int is_elem_node(int node) {
    int k = node_kind[node];
    return k == NODE_INDEX || k == NODE_INDEX2 || k == NODE_PINDEX ||
           k == NODE_MEMBER || k == NODE_MELEM ||
           k == NODE_DEREF;
}

/* メンバを表すノードが「数値として増減できる」か (v37):
 * 構造体の値や配列のメンバは相手にできない */
static int member_is_scalar(int node) {
    int mi = node_val[node];
    if (smem_count[mi] > 0 && node_kind[node] == NODE_MEMBER)
        return 0;
    if (smem_struct[mi] > 0 && smem_plevel[mi] == 0)
        return 0;
    return 1;
}

static int parse_postfix_expr(void) {
    int node = parse_primary_node();
    if (node < 0)
        return -1;
    /* メンバアクセス (. / ->) のために、今のノードの値の
     * 型を追う (v37): ts = 構造体番号 (-1 = 構造体でない)、
     * tp = ポインタ段数、tarr = 配列か (配列メンバの直後
     * だけ 1)。v44 で tf = 関数ポインタなら署名番号 + 1
     * (0 = なし) も一緒に追う (呼び出しの後置のため) */
    int ts = -1;
    int tp = 0;
    int tarr = 0;
    int tf = 0;
    {
        int k = node_kind[node];
        if (k == NODE_VAR) {
            int v = node_val[node];
            ts = var_struct[v] - 1;
            tp = var_plevel[v];
            tf = var_fsig[v];
        } else if (k == NODE_ARRAY || k == NODE_ROWADDR) {
            /* 配列名 (と2次元の行) は先頭要素へのポインタ */
            int a = node_val[node];
            ts = arr_struct[a] - 1;
            tp = arr_plevel[a] + 1;
            tf = arr_fsig[a];
        } else if (k == NODE_INDEX || k == NODE_INDEX2) {
            int a = node_val[node];
            ts = arr_struct[a] - 1;
            tp = arr_plevel[a];
            tf = arr_fsig[a];
        } else if (k == NODE_PINDEX) {
            int v = node_val[node];
            ts = var_struct[v] - 1;
            tp = var_plevel[v] - 1;
            tf = var_fsig[v];
        } else if (k == NODE_CALL) {
            int f = node_val[node];
            ts = sig_ret_struct[func_sig[f]] - 1;
            tp = sig_ret_plevel[func_sig[f]];
            if (ts >= 0 && tp == 0)
                tp = 1;  /* 値返しは置き場の住所として扱う */
            tf = sig_ret_fsig[func_sig[f]];
        } else if (k == NODE_ICALL) {
            int s = node_val[node];
            ts = sig_ret_struct[s] - 1;
            tp = sig_ret_plevel[s];
            if (ts >= 0 && tp == 0)
                tp = 1;
            tf = sig_ret_fsig[s];
        } else if (k == NODE_FADDR) {
            tf = func_sig[node_val[node]] + 1;
        } else if (k == NODE_CAST) {
            /* キャスト先の型で追う (v74):
             * ((struct S *)addr)->m の形。関数
             * ポインタへのキャストは node_val が
             * -(署名番号+1) で、呼び出しが続く */
            if (node_val[node] < 0) {
                tf = -node_val[node];
                ts = -1;
                tp = 0;
            } else {
                ts = node_rhs[node] / 16 - 1;
                tp = node_rhs[node] & 15;
            }
        } else if (k == NODE_ASSIGN) {
            /* (tl = tl->next)->len の形 (tail 移植):
             * 代入式の型は左辺の変数の型 */
            int v = node_val[node];
            ts = var_struct[v] - 1;
            tp = var_plevel[v];
            tf = var_fsig[v];
        } else if (k == NODE_MEMBER || k == NODE_MELEM) {
            int mi = node_val[node];
            ts = smem_struct[mi] - 1;
            tp = smem_plevel[mi];
            tf = smem_fsig[mi];
        } else if (k == NODE_ADDR) {
            /* &相手 の形: 相手の型に段数を1つ足す。
             * (&mp.lqh)->cqh_first のように、構造体
             * メンバの住所へ -> を付ける形のため
             * (queue マクロの CIRCLEQ_INIT(&head)
             * が展開する形) */
            int o = node_lhs[node];
            int ok = node_kind[o];
            if (ok == NODE_VAR) {
                int v = node_val[o];
                ts = var_struct[v] - 1;
                tp = var_plevel[v] + 1;
                tf = var_fsig[v];
            } else if (ok == NODE_MEMBER ||
                       ok == NODE_MELEM) {
                int mi = node_val[o];
                ts = smem_struct[mi] - 1;
                tp = smem_plevel[mi] + 1;
                tf = smem_fsig[mi];
                if (ok == NODE_MEMBER && smem_count[mi] > 0)
                    tarr = 1;  /* 配列そのものの住所 */
            } else if (ok == NODE_INDEX ||
                       ok == NODE_INDEX2) {
                int a = node_val[o];
                ts = arr_struct[a] - 1;
                tp = arr_plevel[a] + 1;
                tf = arr_fsig[a];
            } else if (ok == NODE_PINDEX) {
                int v = node_val[o];
                ts = var_struct[v] - 1;
                tp = var_plevel[v];
                tf = var_fsig[v];
            } else if (ok == NODE_DEREF) {
                int oo = node_lhs[o];
                if (node_kind[oo] == NODE_VAR) {
                    int v = node_val[oo];
                    ts = var_struct[v] - 1;
                    tp = var_plevel[v];
                    tf = var_fsig[v];
                }
            }
        } else if (k == NODE_DEREF) {
            /* *p の形: 相手が変数なら、その指す先の型 */
            int o = node_lhs[node];
            if (node_kind[o] == NODE_VAR) {
                int v = node_val[o];
                ts = var_struct[v] - 1;
                tp = var_plevel[v] - 1;
                tf = var_fsig[v];
                if (tf > 0 && tp < 0)
                    /* 関数ポインタの * は関数そのものを
                     * 指す (C と同じ。段数は 0 に戻す) */
                    tp = 0;
            } else if (node_kind[o] == NODE_FADDR) {
                tf = func_sig[node_val[o]] + 1;
            } else if (node_kind[o] == NODE_MEMBER ||
                       node_kind[o] == NODE_MELEM) {
                /* (*t->bt_cmp)(...) の形 (Berkeley DB
                 * 1.85 bt_utils.c): 関数ポインタ
                 * メンバの * は関数そのもの */
                tf = smem_fsig[node_val[o]];
                tp = 0;
            } else if (node_kind[o] == NODE_INDEX ||
                       node_kind[o] == NODE_INDEX2) {
                tf = arr_fsig[node_val[o]];
                tp = 0;
            } else if (node_kind[o] == NODE_PINDEX) {
                tf = var_fsig[node_val[o]];
                tp = 0;
            } else if (node_kind[o] == NODE_CALL) {
                tf = sig_ret_fsig[func_sig[node_val[o]]];
                tp = 0;
            } else if (node_kind[o] == NODE_ICALL) {
                tf = sig_ret_fsig[node_val[o]];
                tp = 0;
            } else if (node_kind[o] == NODE_CAST &&
                       node_val[o] < 0) {
                tf = -node_val[o];
                tp = 0;
            }
        }
        if (tp < 0) {
            ts = -1;
            tp = 0;
            tf = 0;
        }
    }
    for (;;) {
        skip_spaces();
        if (*cur == '.' && is_ident_start(cur[1])) {
            /* . メンバ (v37): 構造体の値にだけ付く */
            if (ts < 0 || tp != 0 || tarr) {
                errmsg = "メンバアクセス . は構造体の値にだけ付けられます";
                return -1;
            }
            cur++;
            if (!parse_ident())
                return -1;
            int mi = find_member(ts, ident_buf, ident_len);
            if (mi < 0) {
                errmsg = stag_complete[ts] != 1
                    ? "未完成の構造体のメンバは使えません"
                    : "そのメンバはありません";
                return -1;
            }
            node = new_node(NODE_MEMBER, mi, node, 0);
            if (node < 0)
                return -1;
            ts = smem_struct[mi] - 1;
            tp = smem_plevel[mi];
            tarr = smem_count[mi] > 0;
            tf = smem_fsig[mi];
            continue;
        }
        if (cur[0] == '-' && cur[1] == '>') {
            /* -> メンバ (v37): 構造体へのポインタにだけ付く */
            if (ts < 0 || tp < 1 || tarr) {
                errmsg = "メンバアクセス -> は構造体へのポインタにだけ付けられます";
                return -1;
            }
            cur += 2;
            skip_spaces();
            if (!parse_ident()) {
                errmsg = "-> の後にはメンバ名が必要です";
                return -1;
            }
            int mi = find_member(ts, ident_buf, ident_len);
            if (mi < 0) {
                errmsg = stag_complete[ts] != 1
                    ? "未完成の構造体のメンバは使えません"
                    : "そのメンバはありません";
                return -1;
            }
            node = new_node(NODE_MEMBER, mi, node, 1);
            if (node < 0)
                return -1;
            ts = smem_struct[mi] - 1;
            tp = smem_plevel[mi];
            tarr = smem_count[mi] > 0;
            tf = smem_fsig[mi];
            continue;
        }
        if (*cur == '[' && tarr) {
            /* 配列メンバの要素 (v37) */
            int mi = node_val[node];
            cur++;
            int idx = parse_expr();
            if (idx < 0)
                return -1;
            if (!expect_char(']', "添字の後には ] が必要です"))
                return -1;
            node = new_node(NODE_MELEM, mi, node, idx);
            if (node < 0)
                return -1;
            tarr = 0;  /* 要素の型 (ts / tp / tf) はメンバのまま */
            continue;
        }
        if (*cur == '[' && tp >= 1 && !tarr) {
            /* ポインタへの添字 (v77): argv[i][0] や
             * args[1][0] の2つ目。*(相手 + 添字) と
             * 同じ意味で、倍率は生成側が型で決める */
            cur++;
            int idx = parse_expr();
            if (idx < 0)
                return -1;
            if (!expect_char(']', "添字の後には ] が必要です"))
                return -1;
            int addr = new_node(NODE_ADD, 0, node, idx);
            if (addr < 0)
                return -1;
            node = new_node(NODE_DEREF, 0, addr, 0);
            if (node < 0)
                return -1;
            tp--;
            tf = 0;
            continue;
        }
        if (*cur == '(' && tf > 0 && tp == 0 && !tarr) {
            /* 関数ポインタ経由の呼び出し (v44):
             * fp(...)、table[i](...)、z->op(...) の形。
             * 引数の数は署名と照らして検査する */
            int sig = tf - 1;
            cur++;
            int args;
            if (!parse_call_list_n(sig_nparams[sig],
                                   sig_variadic[sig], &args))
                return -1;
            node = new_node(NODE_ICALL, sig, node, args);
            if (node < 0)
                return -1;
            /* 戻り値の型で追跡を続ける */
            ts = sig_ret_struct[sig] - 1;
            tp = sig_ret_plevel[sig];
            if (ts >= 0 && tp == 0)
                tp = 1;
            tf = sig_ret_fsig[sig];
            tarr = 0;
            continue;
        }
        int is_post_inc;
        if (cur[0] == '+' && cur[1] == '+')
            is_post_inc = 1;
        else if (cur[0] == '-' && cur[1] == '-')
            is_post_inc = 0;
        else
            return node;
        cur += 2;
        if (node_kind[node] == NODE_VAR) {
            /* 変数への後置 (v19) */
            if (var_struct[node_val[node]] > 0 &&
                var_plevel[node_val[node]] == 0) {
                errmsg = "++ / -- の相手は数値だけです";
                return -1;
            }
            node = new_node(is_post_inc ? NODE_POSTINC : NODE_POSTDEC,
                            node_val[node], 0, 0);
        } else if (is_elem_node(node)) {
            /* 要素への後置 (v25): a[i]++ の形 */
            int nk = node_kind[node];
            if ((nk == NODE_MEMBER || nk == NODE_MELEM) &&
                !member_is_scalar(node)) {
                errmsg = "++ / -- の相手は数値のメンバだけです";
                return -1;
            }
            if ((nk == NODE_INDEX || nk == NODE_INDEX2) &&
                arr_struct[node_val[node]] > 0 &&
                arr_plevel[node_val[node]] == 0) {
                errmsg = "++ / -- の相手は数値だけです";
                return -1;
            }
            node = new_node(NODE_EPOST, is_post_inc ? 1 : -1,
                            node, 0);
        } else {
            errmsg = "++ / -- の相手は変数か要素だけです";
            return -1;
        }
        if (node < 0)
            return -1;
        ts = -1;  /* 増減の結果は数値。メンバはもう辿れない */
        tarr = 0;
        tf = 0;
    }
}

/* 単項の段 (v19): 頭に付く演算子。右結合 (相手も単項の段
 * で読む) なので、- -x や !*p のような重なりが自然に読める。
 *   ++x / --x   前置。相手は変数だけ
 *   -x          符号の反転
 *   !x          論理 NOT (0 なら 1、それ以外は 0)
 *   *x          ポインタ読み (材料の段から引っ越してきた。
 *               *p++ を「*(p++)」と読むため)。** はまだ扱わない */
static int parse_unary_expr(void) {
    skip_spaces();
    if (*cur == '(') {
        /* キャスト (型) 式 (v25): '(' の直後が型なら
         * キャスト。iwac は型を区別しないので、キャストは
         * 読み捨てて相手の式をそのまま使う。切り詰めの
         * ような変換は起きない点は割り切り (iwac 自身の
         * ソースのキャストは範囲が合っているものだけ) */
        char *save = cur;
        cur++;
        skip_spaces();
        if (parse_type()) {
            int et = parse_type_etype;
            int pl = parse_type_plevel;
            int st = parse_type_struct;
            int fs = parse_type_fsig;
            skip_spaces();
            /* 関数ポインタへのキャスト
             * ((int (*)())f、(int (*)(int))f の形)。
             * 型の後に (*)(引数) が続く形を先読みで
             * 見分ける: (int)(*p) の相手の (*p) と
             * 取り違えないため、(* の後に名前が
             * あっても ) の後に ( が来る形だけを
             * 宣言子として読む */
            if (*cur == '(') {
                char *p = cur + 1;
                while (*p == ' ' || *p == '\t')
                    p++;
                int is_fptr = 0;
                if (*p == '*') {
                    p++;
                    while (*p == ' ' || *p == '\t')
                        p++;
                    while (is_ident_start(*p) || is_digit(*p))
                        p++;
                    while (*p == ' ' || *p == '\t')
                        p++;
                    if (*p == ')') {
                        p++;
                        while (*p == ' ' || *p == '\t')
                            p++;
                        is_fptr = *p == '(';
                    }
                }
                if (is_fptr) {
                    char dummy[32];
                    int dlen;
                    int darr;
                    int sig;
                    if (!parse_fptr_decl(et, pl, st, fs,
                                         dummy, &dlen,
                                         &darr, &sig))
                        return -1;
                    if (dlen > 0 || darr >= 0) {
                        errmsg = "キャストの関数ポインタ型に名前や配列は書けません";
                        return -1;
                    }
                    if (!expect_char(')',
                                     "キャストの閉じ ) が必要です"))
                        return -1;
                    int operand = parse_unary_expr();
                    if (operand < 0)
                        return -1;
                    return new_node(NODE_CAST, -(sig + 1),
                                    operand, 1);
                }
            }
            if (*cur == ')') {
                cur++;
                int operand = parse_unary_expr();
                if (operand < 0)
                    return -1;
                if (fs > 0)
                    /* typedef した関数ポインタ型への
                     * キャストも同じ符号化にする */
                    return new_node(NODE_CAST, -fs,
                                    operand, 1);
                /* キャストは常にノードにする (v74)。
                 * 以前は幅つき・浮動小数点以外を読み
                 * 捨てていたため、(long)ptr + n で
                 * ポインタ演算の倍率が残っていた。
                 * 変換先の型 (型タグ・段数・構造体) を
                 * ノードに残し、型の見積もり
                 * (size_type_of) がそれを見る */
                return new_node(NODE_CAST, et, operand,
                                pl + (st + 1) * 16);
            }
        }
        cur = save;
    }
    if (cur[0] == '+' && cur[1] == '+') {
        cur += 2;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        if (node_kind[operand] == NODE_VAR)
            return new_node(NODE_PREINC, node_val[operand], 0, 0);
        if (is_elem_node(operand))
            return new_node(NODE_EPRE, 1, operand, 0);
        errmsg = "++ / -- の相手は変数か要素だけです";
        return -1;
    }
    if (cur[0] == '-' && cur[1] == '-') {
        cur += 2;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        if (node_kind[operand] == NODE_VAR)
            return new_node(NODE_PREDEC, node_val[operand], 0, 0);
        if (is_elem_node(operand))
            return new_node(NODE_EPRE, -1, operand, 0);
        errmsg = "++ / -- の相手は変数か要素だけです";
        return -1;
    }
    if (*cur == '-') {
        cur++;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        return new_node(NODE_NEG, 0, operand, 0);
    }
    if (*cur == '&' && cur[1] != '&') {
        /* 単項 & (住所、v21。v25 で要素も相手にできる):
         * && とは位置で見分ける (材料の頭の & は住所、
         * 式の途中の & はビット演算か論理演算) */
        cur++;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        int ok = node_kind[operand];
        if (ok == NODE_FADDR)
            /* &関数名 は関数の住所そのもの (v44) */
            return operand;
        if (ok == NODE_DEREF)
            /* &*式 は式そのもの (住所の計算結果)。
             * &s.buf[i] (ポインタメンバの要素の
             * 住所、Berkeley DB の
             * &hashp->tmp_buf[len]) はこの形に
             * なる (2026-12-25) */
            return node_lhs[operand];
        if (ok != NODE_VAR && ok != NODE_ARRAY &&
            !is_elem_node(operand)) {
            errmsg = "& の相手は変数か配列か要素だけです";
            return -1;
        }
        /* is_elem_node にはメンバも含まれる (v37)。
         * ビットフィールドの住所だけは取れない (v67) */
        if ((ok == NODE_MEMBER || ok == NODE_MELEM) &&
            smem_bitw[node_val[operand]] > 0) {
            errmsg = "ビットフィールドの住所は取れません";
            return -1;
        }
        return new_node(NODE_ADDR, 0, operand, 0);
    }
    if (*cur == '!' && cur[1] != '=') {
        cur++;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        return new_node(NODE_NOT, 0, operand, 0);
    }
    if (*cur == '~') {
        /* ビット反転 (v25): 全ビットをひっくり返す */
        cur++;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        return new_node(NODE_BITNOT, 0, operand, 0);
    }
    if (*cur == '*') {
        /* ポインタ読み: * の次は「住所を表すもの」。
         * 変数なら、その変数が持つ住所 (ポインタ)。
         * 数なら、その数そのものが住所になる (絶対アドレス
         * 読み)。デバイスのレジスタは決まった住所にあるので、
         * *0x10000005 と書けば LSR が読める (MMIO)。
         * かっこで囲んだ式 (住所の計算結果) も相手にできる */
        cur++;
        int operand = parse_unary_expr();
        if (operand < 0)
            return -1;
        if (node_kind[operand] == NODE_DEREF) {
            errmsg = "* を重ねる形 (**) はまだ扱えません";
            return -1;
        }
        return new_node(NODE_DEREF, 0, operand, 0);
    }
    return parse_postfix_expr();
}

/* --- 式の優先順位 (v7 で C に合わせ、v19 で全段を揃えた) ---
 *
 * 演算子の結びの固さは C と同じ順にした。固い順に:
 *   材料 (数・変数・文字列・かっこ)  … parse_primary_node
 *   後置 ++ --                     … parse_postfix_expr (v19)
 *   単項 - ! * と前置 ++ --         … parse_unary_expr (v19)
 *   * / % (掛け算・割り算・剰余)    … parse_term_expr
 *   + -                            … parse_add_expr
 *   << >> (シフト)                  … parse_shift_expr (v19)
 *   < > <= >=                      … parse_rel_expr (v11)
 *   == !=                          … parse_eq_expr
 *   &                              … parse_bitand_expr (v19)
 *   ^                              … parse_bitxor_expr (v19)
 *   |                              … parse_bitor_expr (v19)
 *   &&                             … parse_land_expr (v19)
 *   ||                             … parse_expr (一番外側、v19)
 * 「固い」ほど先に (深く) 計算される。読み方は各段とも
 * 左結合: 演算子が来たら「今の木全体を左の子、新しい材料を
 * 右の子とする新しい根」を作る。"50+10+5" は ((50+10)+5)。
 * 段を分けることで、"60+2*3" は +(60, *(2,3)) = 66 に、
 * "a & b == c" は &(a, ==(b, c)) になる (C と同じ)。
 * ポーリングの形は C と同じくかっこで書く:
 *   (*0x10000005 & 32) == 0
 * (v6 では、かっこが無い代わりに & を固くしていた。
 *  かっこが入ったので C の順に戻した) */

/* 掛け算・割り算・剰余の段 (term) を読む。相手は単項の段。
 * 演算子の * は、単項の頭に来る * (ポインタ読み) とは
 * 場所で見分ける: 材料を読んだ直後の * は掛け算。
 * % は剰余 (v19 で追加) */
static int parse_term_expr(void) {
    int lhs = parse_unary_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        int kind;
        /* *= /= %= は複合代入の頭なので食わない */
        if (*cur == '*' && cur[1] != '=')
            kind = NODE_MUL;
        else if (*cur == '/' && cur[1] != '=')
            kind = NODE_DIV;
        else if (*cur == '%' && cur[1] != '=')
            kind = NODE_MOD;
        else
            return lhs;
        cur++;
        skip_spaces();
        int rhs = parse_unary_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(kind, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 足し引きの段 (add) を読む。相手は term の段 */
static int parse_add_expr(void) {
    int lhs = parse_term_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        int kind;
        /* += -= は複合代入の頭なので食わない */
        if (*cur == '+' && cur[1] != '=')
            kind = NODE_ADD;
        else if (*cur == '-' && cur[1] != '=')
            kind = NODE_SUB;
        else
            return lhs;
        cur++;
        skip_spaces();
        int rhs = parse_term_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(kind, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 比較の段 (eq) を読む。相手は rel の段 (v11 から)。
 * 結果は「成り立てば 1、だめなら 0」の数になる */
static int parse_eq_expr(void) {
    int lhs = parse_rel_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        int kind;
        if (cur[0] == '=' && cur[1] == '=')
            kind = NODE_EQ;
        else if (cur[0] == '!' && cur[1] == '=')
            kind = NODE_NE;
        else
            return lhs;
        cur += 2;
        skip_spaces();
        int rhs = parse_rel_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(kind, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* シフトの段 (v19): << >> を読む。足し算よりゆるく、
 * 関係演算子より固い (C の順)。>> は符号付きの算術
 * シフトとして生成する */
static int parse_shift_expr(void) {
    int lhs = parse_add_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        int kind;
        /* <<= >>= は複合代入の頭なので食わない */
        if (cur[0] == '<' && cur[1] == '<' && cur[2] != '=')
            kind = NODE_SHL;
        else if (cur[0] == '>' && cur[1] == '>' && cur[2] != '=')
            kind = NODE_SHR;
        else
            return lhs;
        cur += 2;
        skip_spaces();
        int rhs = parse_add_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(kind, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 関係演算子の段 (v11): < > <= >= を読む。
 * C の優先順位では、シフトよりゆるく、== != より固い。
 * 例: "i + 1 < 10" は <(+(i, 1), 10)、"a < b == c" は
 * ==(<(a, b), c) という木になる (C と同じ読み)。
 * <= と >= は2文字で読む (< の次が = でも、代入や
 * == と取り違えないよう、ここでまとめて処理する) */
static int parse_rel_expr(void) {
    int lhs = parse_shift_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        int kind;
        int len;
        /* <<= >>= は複合代入の頭なので食わない */
        if ((cur[0] == '<' && cur[1] == '<') ||
            (cur[0] == '>' && cur[1] == '>'))
            return lhs;
        if (cur[0] == '<' && cur[1] == '=') {
            kind = NODE_LE;
            len = 2;
        } else if (cur[0] == '>' && cur[1] == '=') {
            kind = NODE_GE;
            len = 2;
        } else if (cur[0] == '<') {
            kind = NODE_LT;
            len = 1;
        } else if (cur[0] == '>') {
            kind = NODE_GT;
            len = 1;
        } else
            return lhs;
        cur += len;
        skip_spaces();
        int rhs = parse_shift_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(kind, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* ビット AND の段 (v19 で独立した段になった)。
 * 例: "*p & 32 == 0" は &(*p, ==(32, 0)) という木になる
 * (C と同じ読み)。&& は上の段 (論理 AND) の担当なので、
 * ここでは手をつけずに返す */
static int parse_bitand_expr(void) {
    int lhs = parse_eq_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (*cur != '&' || cur[1] == '&' || cur[1] == '=')
            return lhs;
        cur++;
        skip_spaces();
        int rhs = parse_eq_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_AND, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* ビット XOR の段 (v19): & よりゆるく、| より固い */
static int parse_bitxor_expr(void) {
    int lhs = parse_bitand_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (*cur != '^' || cur[1] == '=')
            return lhs;
        cur++;
        skip_spaces();
        int rhs = parse_bitand_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_XOR, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* ビット OR の段 (v19): ^ よりゆるく、&& より固い。
 * || は上の段 (論理 OR) の担当なので、手をつけない */
static int parse_bitor_expr(void) {
    int lhs = parse_bitxor_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (*cur != '|' || cur[1] == '|' || cur[1] == '=')
            return lhs;
        cur++;
        skip_spaces();
        int rhs = parse_bitxor_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_OR, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 論理 AND の段 (v19): && は短絡評価 (左が 0 なら右を
 * 評価しない) で、結果は 1 か 0 */
static int parse_land_expr(void) {
    int lhs = parse_bitor_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (cur[0] != '&' || cur[1] != '&')
            return lhs;
        cur += 2;
        skip_spaces();
        int rhs = parse_bitor_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_LAND, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 論理 OR の段 (v19)。式全体の入口は、この段の上に
 * 三項演算子を載せた parse_expr (v25)。
 * 例: "*s != 0" は !=(*s, 0)、"a || b && c" は
 * ||(a, &&(b, c)) という木になる (C と同じ読み) */
static int parse_lor_expr(void) {
    int lhs = parse_land_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (cur[0] != '|' || cur[1] != '|')
            return lhs;
        cur += 2;
        skip_spaces();
        int rhs = parse_land_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_LOR, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 三項演算子の段 (v25):
 *   条件 ? 真の式 : 偽の式
 * 三項は右結合 (? の中と : の後はまた式を読む)。
 * 成り立たない側は実行しない (短絡) のは生成の仕事 */
static int parse_cond_expr(void) {
    int cond = parse_lor_expr();
    if (cond < 0)
        return -1;
    skip_spaces();
    if (*cur != '?')
        return cond;
    cur++;
    int texpr = parse_expr();
    if (texpr < 0)
        return -1;
    if (!expect_char(':', "三項演算子には : が必要です"))
        return -1;
    int fexpr = parse_expr();
    if (fexpr < 0)
        return -1;
    return new_node(NODE_COND, texpr, cond, fexpr);
}

/* 式の最上位は代入の段 (v75): 代入が式になる。
 *   左辺 = 式 / 左辺 op= 式 (右結合)
 * 連鎖代入 (a = b = 1) と条件の中の代入
 * (while ((len = read(...)) > 0)) が書ける。
 * 左辺にできるのは変数・*ポインタ・要素・メンバ。
 * 複合代入 (op=) は、変数は読み直す形に展開し
 * (左辺の評価が自明に1回)、それ以外は
 * NODE_CASSIGN にして生成側で住所を1回だけ作る
 * (C17 6.5.16.2)。文としての代入は従来どおり
 * parse_stmt 側でも読める */
int parse_expr(void) {
    int lhs = parse_cond_expr();
    if (lhs < 0)
        return -1;
    skip_spaces();
    int cop = -1;
    int clen = 0;
    if (*cur == '=' && cur[1] != '=') { cop = 0; clen = 1; }
    else if (cur[0] == '+' && cur[1] == '=') { cop = NODE_ADD; clen = 2; }
    else if (cur[0] == '-' && cur[1] == '=') { cop = NODE_SUB; clen = 2; }
    else if (cur[0] == '*' && cur[1] == '=') { cop = NODE_MUL; clen = 2; }
    else if (cur[0] == '/' && cur[1] == '=') { cop = NODE_DIV; clen = 2; }
    else if (cur[0] == '%' && cur[1] == '=') { cop = NODE_MOD; clen = 2; }
    else if (cur[0] == '<' && cur[1] == '<' && cur[2] == '=') { cop = NODE_SHL; clen = 3; }
    else if (cur[0] == '>' && cur[1] == '>' && cur[2] == '=') { cop = NODE_SHR; clen = 3; }
    else if (cur[0] == '&' && cur[1] == '=') { cop = NODE_AND; clen = 2; }
    else if (cur[0] == '|' && cur[1] == '=') { cop = NODE_OR; clen = 2; }
    else if (cur[0] == '^' && cur[1] == '=') { cop = NODE_XOR; clen = 2; }
    if (cop < 0)
        return lhs;
    int lk = node_kind[lhs];
    if (lk != NODE_VAR && lk != NODE_DEREF &&
        !is_elem_node(lhs)) {
        errmsg = "代入の左辺は変数か要素だけです";
        return -1;
    }
    cur += clen;
    int rhs = parse_expr();
    if (rhs < 0)
        return -1;
    if (cop > 0) {
        if (lk != NODE_VAR)
            /* 要素・メンバ・*式: 住所を1回だけ作る
             * 専用ノードにする (a[i++] += 1 で i が
             * 1回だけ増える形) */
            return new_node(NODE_CASSIGN, cop, lhs, rhs);
        /* 変数は読み直す形に展開する (tail 移植) */
        int self = new_node(NODE_VAR, node_val[lhs], 0, 0);
        if (self < 0)
            return -1;
        rhs = new_node(cop, 0, self, rhs);
        if (rhs < 0)
            return -1;
    }
    if (lk == NODE_VAR)
        return new_node(NODE_ASSIGN, node_val[lhs], rhs, 0);
    if (lk == NODE_DEREF) {
        /* *式 への代入 (v77 で一般化: argv[i][0] = c
         * の形もここに来る) */
        return new_node(NODE_STORE, 0, node_lhs[lhs], rhs);
    }
    return new_node(NODE_ELEM_STORE, 0, lhs, rhs);
}

/* カンマ演算子の段 (C17 6.5.17): 代入の段よりゆるく、
 * 左結合。左を評価して値を捨て、右の値が全体の値に
 * なる。式の最上位には載せない: 引数・添字・初期化子
 * のカンマは区切りであり、そこでは parse_expr
 * (代入の段) を読む。カンマ演算子として読むのは、
 * 文法上「式」全体が来る場所のうち、for の3つの欄と
 * かっこの中だけである (範囲は doc/bdb-probe.md)。
 * 代入の右辺も代入の段なので、a = b, c は
 * (a = b), c と読める (C と同じ) */
int parse_comma_expr(void) {
    int lhs = parse_expr();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (*cur != ',')
            return lhs;
        cur++;
        int rhs = parse_expr();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_COMMA, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 読み取ったばかりの識別子 (ident_buf) が、指定した単語と
 * 一致するか。while や putc の予約語の判定に使う */
int ident_is(char *word) {
    int i = 0;
    while (word[i] != '\0') {
        if (i >= ident_len || ident_buf[i] != word[i])
            return 0;
        i++;
    }
    return i == ident_len;
}

/* 期待する1文字があるか確かめて、あれば進む。無ければエラー */
int expect_char(char c, char *msg) {
    skip_spaces();
    if (*cur != c) {
        errmsg = msg;
        return 0;
    }
    cur++;
    return 1;
}

/* 文を1つ読む関数は互いに呼び合う (while の本体が文の並びで、
 * その文にまた while がありうる) ので、先に宣言だけ置く */
/* ラベルの名前の一致だけを見る小物 (v68) */
static int label_name_eq(int i, char *name, int len) {
    if (label_name_len[i] != len)
        return 0;
    int j = 0;
    while (j < len && label_names[i * 32 + j] == name[j])
        j++;
    return j == len;
}

/* 解析中の関数に属するラベルを探し、無ければ作る
 * (v68)。名前は ident_buf / ident_len にある前提。
 * 作れなければ (上限) -1 を返す */
static int label_intern(void) {
    for (int i = 0; i < nlabels; i++) {
        if (label_owner[i] == parse_cur_func &&
            label_name_eq(i, ident_buf, ident_len))
            return i;
    }
    if (nlabels >= cap_labels) {
        errmsg = "ラベルが多すぎます";
        return -1;
    }
    int i = nlabels++;
    for (int j = 0; j < ident_len; j++)
        label_names[i * 32 + j] = ident_buf[j];
    label_name_len[i] = ident_len;
    label_owner[i] = parse_cur_func;
    label_defined[i] = 0;
    label_used[i] = 0;
    return i;
}

int parse_stmt(void);
int parse_typedef(void);  /* typedef (本体は宣言の節、v36) */
int parse_struct_def(void);  /* 構造体の定義 (同上、v37) */
int parse_enum_def(void);  /* enum の定義 (同上、v47) */
int parse_decl_stmt(void);   /* 宣言文 (同上、v37) */
int parse_stmt_list(int in_brace);
int parse_body(void);  /* 制御文の本体 (v25) */
int eval_const(int node, long *out);  /* 定数式の評価
                             * (本体は宣言の節。switch の
                             * case ラベルで使うため、v43 で
                             * 先行宣言を追加) */
int qual_resolve(int raw, int trailing, int plevel);
                             /* 修飾子の解決 (本体は宣言の節、v64) */
int scan_trailing_quals(void);  /* 宣言で * の後ろの修飾子 (同上) */
int parse_fptr_decl(int ret_et, int ret_pl, int ret_st,
                    int ret_fs, char *name_out, int *len_out,
                    int *arr_out, int *sig_out);
                             /* 関数ポインタの宣言子 (同上) */
void sl_reset(void);  /* static 対応表の初期化 (同上) */

/* parse の状態 (v20): break / continue が許される深さと、
 * return が許される場所を parse の時点で確かめるために持つ */
static int parse_loop_depth;  /* while / for の本体の中なら 1 以上 */
static int parse_switch_depth; /* switch の本体の中なら 1 以上 (v43) */
static int parse_in_func;     /* 関数の本体の中なら 1 */

/* switch の中、ループやブロックの中に置かれた
 * case / default ラベルの控え (Duff's device、
 * 2026-12-25)。case は文ではなくラベルなので、
 * switch の { } の中なら do ループの中でも
 * 置ける。入れ子の文の中で見つけたラベルは
 * ここに積み、switch の解析の終わりに空の
 * case 群として足す。生成側は文の並びの中の
 * NODE_CASE の印を見て飛び先を確定する */
static int parse_case_stack_val[256];
static char parse_case_stack_def[256];
static int parse_case_stack_n;

/* 今の位置の先 (空白の後ろ) に '*' があるか (v25)。
 * キャストと (void) 判定の先読みに使う */
int is_ptr_ahead(void) {
    char *p = cur;
    while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')
        p++;
    return *p == '*';
}

/* 型を1つ読む: { 修飾子 } 型の言葉 { 型の言葉 } { * }
 * 型の言葉そのものは従来どおり読み捨てるが、修飾子
 * (static / const / volatile) は v64 から意味を
 * 持つので parse_type_quals に残す。
 * 単語が型でなければ 0 を返す */
/* 型を表す言葉かどうか (v16 で語彙を増やした: long /
 * unsigned / signed / short。型そのものは従来どおり
 * 読み捨てるが、宣言の形として受け付ける)。
 * __signed / __signed__ は C17 には無い GNU/BSD 拡張で、
 * signed と同じ扱いで受ける (Berkeley DB 1.85 の
 * db.h の typedef __signed char int8_t; が入口。
 * 拡張の振る舞いの自前実装は doc/clean-room.md の
 * 「GNU 拡張と GPL の関係」の線引き内) */
int is_type_word(void) {
    return ident_is("void") || ident_is("char") ||
           ident_is("int") || ident_is("long") ||
           ident_is("short") || ident_is("unsigned") ||
           ident_is("signed") || ident_is("__signed") ||
           ident_is("__signed__") ||
           ident_is("int16") || ident_is("uint16") ||
           ident_is("int32") || ident_is("uint32") ||
           ident_is("int64") || ident_is("uint64") ||
           ident_is("float") || ident_is("double");
}

/* 幅つきの型の言葉なら、その型タグを返す (v35)。
 * 違えば 0 */
static int sized_type_etype(void) {
    if (ident_is("int16"))  return 2 + 32;
    if (ident_is("uint16")) return 2 + 16 + 32;
    if (ident_is("int32"))  return 4 + 32;
    if (ident_is("uint32")) return 4 + 16 + 32;
    if (ident_is("int64"))  return 8 + 32;
    if (ident_is("uint64")) return 8 + 16 + 32;
    return 0;
}

/* 型の言葉1つで名目幅を更新する (typedef 再定義の
 * 同一性コード用)。char 1 / short 2 / int 4 /
 * long 8。short int や long int の並びでは
 * short / long が勝つ。言葉が幅を決めなければ
 * 今の値をそのまま返す */
static int nominal_width_word(int nw) {
    if (ident_is("char"))
        return 1;
    if (ident_is("short"))
        return 2;
    if (ident_is("long"))
        return 8;
    if (ident_is("int") && nw == 0)
        return 4;
    return nw;
}

/* 直前に読んだ型の情報 (v21): 宣言が変数を作るときに使う。
 * 先読みで呼ばれた場合は上書きされるが、本読みで最後に
 * 残るのが正しい値になる */
/* 今読んだ識別子が typedef 名かどうか (v36) */
int is_typedef_name(void) {
    return find_typedef(ident_buf, ident_len) >= 0;
}

int parse_type_bsize;   /* 型の大きさ (LP64 の幅、構造体はその大きさ) */
int parse_type_fsig;    /* 型そのものが関数ポインタなら
                                * その署名番号 + 1 (v44、0 = なし) */
int parse_type_tid;     /* 型の同一性コード (名簿の
                                * tdef_tid と同じ符号化。
                                * typedef 再定義の判定用) */
enum {
    TID_NONE = 0,       /* struct / union / 関数ポインタ */
    TID_FLOAT = 68,
    TID_DOUBLE = 72,
    TID_VOID = 90,
    TID_ENUM_BASE = 100
};
/* parse_type_struct は前方で宣言済み (v37) */
/* parse_type_plevel と parse_type_etype は前方で宣言済み */

int parse_type_decl_stars;  /* 型の後ろで読んだ
                                * 宣言子の * の数 (コンマ宣言で
                                * 2つ目以降に足さないため) */
int parse_type(void) {
    parse_type_decl_stars = 0;
    parse_type_struct = -1;
    parse_type_fsig = 0;
    parse_type_quals = 0;
    parse_type_tid = TID_NONE;
    if (!is_ident_start(*cur))
        return 0;
    if (!parse_ident())
        return 0;
    /* 修飾子の並び (v64、設計は doc/qualifiers.md):
     * static / const / volatile を複数・順不同で
     * 読み、生ビットを parse_type_quals に残す
     * (v25〜v63 は1つだけ読み捨てていた) */
    while (ident_is("const") || ident_is("static") ||
           ident_is("volatile") || ident_is("extern") || ident_is("register")) {
        if (ident_is("static"))
            parse_type_quals |= 1;
        else if (ident_is("const"))
            parse_type_quals |= 2;
        else if (ident_is("extern"))
            parse_type_quals |= 8;
        else if (ident_is("register"))
            ;  /* register は読み捨てる (tail 移植) */
        else
            parse_type_quals |= 4;
        skip_spaces();
        if (!is_ident_start(*cur))
            return 0;
        if (!parse_ident())
            return 0;
    }
    if (ident_is("struct") || ident_is("union")) {
        /* struct / union タグ (v37、union は v47):
         * タグ表を引く。型タグと大きさは構造体の
         * ものを入れ、ポインタ段数は後ろの * で
         * 数える。キーワードとタグの種別 (struct か
         * union か) が食い違えば型ではない */
        int want_union = ident_is("union");
        char *kw = cur - ident_len;  /* キーワードの頭 */
        skip_spaces();
        if (*cur != '{') {
            /* タグつき定義 (struct タグ { ... } 名前;
             * の形。Berkeley DB 1.85 の CIRCLEQ_HEAD
             * がメンバの型として展開する形) かどうか
             * 先読みする。定義でなければタグの頭へ
             * 戻して下の通常の読みへ */
            char *save = cur;
            if (!parse_ident())
                return 0;
            skip_spaces();
            if (*cur != '{')
                cur = save;
        }
        if (*cur == '{') {
            /* 定義つき型: 無名 (struct { ... } 名前;
             * tail の read.c と、queue マクロ
             * CIRCLEQ_ENTRY がメンバの型として展開
             * する形) とタグつきの両方。キーワードの
             * 頭へ戻して定義として読む */
            cur = kw;
            int save_no_semi = struct_def_no_semi;
            struct_def_no_semi = 1;
            int ok = parse_struct_def();
            struct_def_no_semi = save_no_semi;
            if (ok < 0)
                return 0;
            /* メンバの中で前方タグや内側の匿名
             * 構造体が登録されると最後のタグが
             * 自分とは限らないので、定義側が
             * 残した番号を使う */
            int tg = struct_def_tag;
            skip_spaces();
            int stars = 0;
            while (*cur == '*') {
                stars++;
                cur++;
                skip_spaces();
            }
            parse_type_struct = tg;
            parse_type_etype = 8;
            parse_type_bsize = stag_size[tg];
            parse_type_plevel = stars;
            parse_type_decl_stars = stars;
            return 1;
        }
        if (!parse_ident())
            return 0;
        int tg = find_struct_tag(ident_buf, ident_len);
        if (tg < 0) {
            /* 定義前のタグは未完成のまま登録する
             * (前方 typedef・相互参照のため)。
             * 大きさは完成するまで 0 で、実体化する
             * 場所 (宣言・sizeof・値メンバ等) が
             * stag_complete を見て止める */
            tg = register_struct_tag(ident_buf, ident_len,
                                     want_union);
            if (tg < 0)
                return 0;
        }
        if (want_union != (stag_union[tg] != 0))
            return 0;
        skip_spaces();
        int stars = 0;
        while (*cur == '*') {  /* ポインタの印を数える */
            stars++;
            cur++;
            skip_spaces();
        }
        parse_type_struct = tg;
        parse_type_etype = 8;
        parse_type_bsize = stag_size[tg];
        parse_type_plevel = stars;
            parse_type_decl_stars = stars;
        return 1;
    }
    if (ident_is("enum")) {
        /* enum タグ (v47): 中身は int と同じ4バイト。タグ表に
         * あることだけ確かめ、型タグ 4+32・大きさ 4 で
         * 返す。ポインタ段数は後ろの * で数える。
         * 定義つき (enum { ... } 名前; と
         * enum タグ { ... } 名前;) も型として受ける
         * (匿名構造体メンバと同じ作法) */
        char *kw = cur - ident_len;
        skip_spaces();
        if (*cur != '{') {
            char *save = cur;
            if (!parse_ident())
                return 0;
            skip_spaces();
            if (*cur != '{')
                cur = save;
        }
        int tg;
        if (*cur == '{') {
            cur = kw;
            int save_no_semi = enum_def_no_semi;
            enum_def_no_semi = 1;
            int ok = parse_enum_def();
            enum_def_no_semi = save_no_semi;
            if (ok < 0)
                return 0;
            tg = enum_def_tag;
        } else {
            if (!parse_ident())
                return 0;
            tg = find_enum_tag(ident_buf, ident_len);
            if (tg < 0)
                return 0;
        }
        skip_spaces();
        int stars = 0;
        while (*cur == '*') {  /* ポインタの印を数える */
            stars++;
            cur++;
            skip_spaces();
        }
        parse_type_struct = -1;
        /* enum は int と同じ4バイト (LP64 化の
         * 決定事項1。列挙子は符号つき32ビット
         * 範囲に限る現行の割り切りで収まる) */
        parse_type_etype = 4 + 32;
        parse_type_bsize = 4;
        parse_type_plevel = stars;
        parse_type_tid = TID_ENUM_BASE + tg;
            parse_type_decl_stars = stars;
        return 1;
    }
    if (!is_type_word()) {
        /* typedef 名なら名簿を引く (v36)。型の言葉の
         * 続き (unsigned long のような組み合わせ) は
         * 無く、後ろの * だけがポインタ段数に足される */
        int td = find_typedef(ident_buf, ident_len);
        if (td < 0)
            return 0;
        skip_spaces();
        int stars = 0;
        while (*cur == '*') {  /* ポインタの印を数える */
            stars++;
            cur++;
            skip_spaces();
        }
        parse_type_quals |= tdef_qual[td];  /* typedef に
                             * 付いた修飾子を引き継ぐ (v64) */
        parse_type_etype = tdef_etype[td];
        parse_type_bsize = tdef_bsize[td];
        if (tdef_struct[td] > 0)
            /* 前方 typedef の時点では大きさが 0 だった
             * 可能性があるので、今の大きさを引き直す
             * (完成前なら 0 のまま) */
            parse_type_bsize = stag_size[tdef_struct[td] - 1];
        parse_type_plevel = tdef_plevel[td] + stars;
        parse_type_decl_stars = stars;
        parse_type_struct = tdef_struct[td] - 1;
        parse_type_fsig = tdef_fsig[td];
        parse_type_tid = tdef_tid[td];
        return 1;
    }
    int has_char = ident_is("char");
    int uns = ident_is("unsigned");  /* 古典スペルの
                             * unsigned の印 (v54)。
                             * 型の言葉の並びのどこかに
                             * unsigned があれば拾う */
    int sgn = ident_is("signed") || ident_is("__signed") ||
              ident_is("__signed__");  /* signed の明示
                             * (plain char と signed char の
                             * 区別に使う。LP64 化) */
    int nlong = ident_is("long") ? 1 : 0;  /* long の
                             * 個数 (long と long long の
                             * 同一性の区別、決定事項2) */
    int sized = sized_type_etype();  /* 幅つきの型 (v35) */
    int nw = nominal_width_word(0);  /* 名目幅 */
    int is_void = ident_is("void");
    int dbl = ident_is("double") ? 8 + 64 :
              ident_is("float") ? 4 + 64 : 0;  /* float / double:
                             * 型タグは大きさ (4/8) + 浮動小数点の印 64 */
    /* 型の言葉が続く間は読み進める (unsigned long や
     * long long のような組み合わせを受けるため) */
    for (;;) {
        skip_spaces();
        if (!is_ident_start(*cur))
            break;
        /* 次の言葉を取ってみて、型の言葉でなければ
         * カーソルを戻す (それは変数名や関数名のはず) */
        char *save = cur;
        if (!parse_ident())
            return 0;
        if (!is_type_word()) {
            cur = save;
            break;
        }
        if (ident_is("char"))
            has_char = 1;
        if (ident_is("unsigned"))
            uns = 1;
        if (ident_is("signed") || ident_is("__signed") ||
            ident_is("__signed__"))
            sgn = 1;
        if (ident_is("long"))
            nlong++;
        nw = nominal_width_word(nw);
        int sk = sized_type_etype();
        if (sk)
            sized = sk;
        if (ident_is("double"))
            dbl = 8 + 64;
        if (ident_is("float"))
            dbl = 4 + 64;
    }
    skip_spaces();
    int stars = 0;
    while (*cur == '*') {  /* ポインタの印を数える (v21) */
        stars++;
        cur++;
        skip_spaces();
    }
    if (dbl) {
        /* float / double があれば、それが型そのもの (long
         * double のような並びも double として受ける) */
        parse_type_etype = dbl;
        parse_type_bsize = dbl & 15;
        parse_type_tid = (dbl & 15) == 4 ? TID_FLOAT : TID_DOUBLE;
    } else if (sized) {
        /* 幅つきの型があれば、それが型そのもの。
         * int64 / uint64 の同一性コードは専用の
         * 41 / 57 にし、long (8 / 24) とも
         * long long (9 / 25) とも付け直しを
         * 受ける (判定は parse_typedef 側。
         * libc の int64 と移植元の long long の
         * 二重定義を通すため) */
        parse_type_etype = sized;
        parse_type_bsize = sized & 15;
        if ((sized & 15) == 8)
            parse_type_tid = 41 + (sized & 16);
        else
            parse_type_tid = (sized & 15) + (sized & 16);
    } else if (is_void) {
        parse_type_bsize = 8;
        parse_type_etype = 8;
        parse_type_tid = TID_VOID;
    } else {
        /* 古典スペルは名目幅どおりの大きさにする
         * (LP64 化 2026-12-26、doc/int-width-design.md:
         * char 1 / short 2 / int 4 / long・long long 8。
         * 幅つき型と同じ型タグの符号化で、正規化と
         * W 形式がそのまま効く。plain char は現行
         * ターゲット RISC-V の ABI どおり符号なし、
         * signed char は符号つきで区別する。
         * 同一性コード (tid) では char と signed char
         * を区別しない従来の割り切りを保つ (先に
         * 登録された表現が残る) */
        if (nw == 0)
            nw = 4;  /* unsigned / signed だけの形 */
        parse_type_bsize = nw;
        parse_type_etype = nw + 32;
        if (uns || (has_char && !sgn))
            parse_type_etype += 16;
        if (nlong >= 2)
            parse_type_tid = 9 + (uns ? 16 : 0);
        else
            parse_type_tid = nw + (uns ? 16 : 0);
    }
    parse_type_plevel = stars;
            parse_type_decl_stars = stars;
    return 1;
}

/* 関数ポインタの引数の並びを読む (v44)。本体は
 * 宣言子の後ろに置く (互いに呼び合うため先行宣言) */


/* 関数定義、またはプロトタイプ (宣言) を読む:
 *   型 名前 ( [引数の並び] ) { 文の並び }   定義
 *   型 名前 ( [引数の並び] ) ;              宣言だけ (v24)
 *   型 名前 ( 引数名の並び ) 引数の型宣言... { 文の並び }
 *     K&R 形式の定義 (-std 段1、設計は
 *     doc/std-option-design.md)。C17 6.9.1 の
 *     identifier-list と declaration-list の形で、
 *     C89〜C17 モードで受けて警告し、C23 モード
 *     ではエラーにする (C23 で削除された形)。
 *     読み取った型は通常のプロトタイプ付き定義と
 *     同じ内部表現に落とす。暗黙 int は受けない:
 *     戻り値の型・引数の型宣言・変数の型の省略は
 *     どのモードでもエラーである。
 *     引数昇格の意味: K&R 形式では呼び出し側が
 *     char / short を int に、float を double に
 *     昇格して渡し (C17 6.5.2.2 の既定の引数
 *     昇格)、定義側は昇格後の値を宣言の型へ
 *     変換して受け取る。iwac は LP64
 *     (char 1 / short 2 / int 4 バイト) で、
 *     引数は渡す側で宣言の型の正規形に揃えて
 *     渡すため、char / short 引数も定義側では
 *     宣言の型の値として受け取れる。float 型
 *     自体がまだ無く double だけである。
 *     意味はここと man に明記し、char / short /
 *     double 引数の受け渡しをテストで固定する。
 * 成功したら 1、失敗したら 0。関数は本体を読む前に名簿へ
 * 載せるので、自分自身を呼ぶ (再帰の) 形も読める。
 * 宣言が先にあれば、定義はその名簿の続きとして読む。
 * 相互再帰 (互いを呼び合う関数) は宣言で可能になる。
 * 引数は8つまで (v22 で4つ、v25 で8つに拡大。a0〜a7)。
 * 定義では引数の名前が変数として
 * 名簿に載る。宣言では名前は省略でき、あっても捨てる */
int parse_funcdef(void) {
    if (!parse_type()) {
        errmsg = "関数は 型 名前 ( 引数 ) { } の形で書きます";
        return 0;
    }
    skip_spaces();
    if (!parse_ident()) {
        errmsg = "関数の名前が必要です";
        return 0;
    }
    char name_buf[32];
    int name_len = ident_len;
    for (int i = 0; i < name_len; i++)
        name_buf[i] = ident_buf[i];
    /* 名簿にあれば、その関数の続き (宣言済みなら定義が
     * 来たことになる、v24)。本体が既にあれば二重定義 */
    int f = find_func(name_buf, name_len);
    int is_new = 0;
    if (f < 0) {
        if (nfunc >= cap_funcs) {
            errmsg = func_big_msg;
            return 0;
        }
        f = nfunc++;
        is_new = 1;
        for (int i = 0; i < name_len; i++)
            func_names[f * 32 + i] = name_buf[i];
        func_name_len[f] = name_len;
        func_nparams[f] = 0;
        func_body[f] = -1;
        func_nlocals[f] = 0;
        func_arr_bytes[f] = 0;
        func_has_body[f] = 0;
        func_file[f] = (char)parse_file_idx;
        func_called[f] = 0;
    }
    if (is_new && (parse_type_quals & 1))
        func_static[f] = 1;  /* ファイル範囲 static (v64)。
                              * 先に宣言があるときは、そちらの
                              * リンケージが勝つ (C の作法。
                              * decls.c の宣言と断片の static
                              * 定義の合併がこれに当たる) */
    func_ret_etype[f] = parse_type_etype;  /* 戻り値の型 (v35) */
    int ret_pl = parse_type_plevel;   /* 署名用に控える (v44) */
    int ret_st = parse_type_struct;
    int ret_fs = parse_type_fsig;
    /* 戻り値の構造体 (v37、v45 で値返しを解禁)。
     * ポインタ段数が 1 以上なら構造体へのポインタ
     * 返しで、値返し (sret) ではない (v71。FILE *
     * fopen のような形がこれ) */
    func_ret_struct[f] = ret_pl == 0 ? parse_type_struct + 1 : 0;
    if (!expect_char('(', "関数名の後には ( が必要です"))
        return 0;
    /* 引数はまず「型と名前」を集めるだけにする。変数
     * としての登録は、本体のある定義だと分かった後で
     * 行う (宣言だけのプロトタイプでは、引数の名前は
     * 意味を持たないため。名前の省略も宣言では許す) */
    char pnames[8][32];
    int plens[8];
    int pbs[8];
    int pet[8];   /* 引数の型タグ (v35) */
    int ppl[8];
    int pst[8];   /* 引数の構造体番号 (v37) */
    int pfs[8];   /* 引数の関数ポインタ署名 + 1 (v44) */
    int pqu[8];   /* 引数の修飾子 (v64、qual_resolve 済み) */
    int np = 0;
    int variadic = 0;  /* 可変長 (v66) */
    int params_done = 0;  /* (void) は引数なしと同義 (v25) */
    int kr = 0;  /* K&R 形式の定義 (-std 段1) */
    skip_spaces();
    if (*cur == ')') {
        cur++;  /* 引数なし */
        params_done = 1;
    } else {
        skip_spaces();
        char *save_v = cur;
        if (parse_ident() && ident_is("void") && !is_ptr_ahead()) {
            /* 先読み '(void)': 型が void だけで、後に名前も
             * * も続かないなら引数なしの宣言 (C の書き方)。
             * void 型の引数が1つ、の形は iwac では使わない */
            skip_spaces();
            if (*cur == ')')
                params_done = 1;
        }
        if (!params_done)
            cur = save_v;  /* (void) でなければ読み直す */
    }
    if (!params_done) {
        /* K&R 形式の見分け (-std 段1): 括弧の中の
         * 最初の言葉が型 (型の言葉・修飾子・struct /
         * union / enum・typedef 名) でなければ、
         * 引数名の並びとみなす。typedef 名と同名の
         * 引数は型として読まれる (C の名前の隠蔽と
         * 同じ) ので、プロトタイプの読み方になる */
        skip_spaces();
        char *save_kr = cur;
        if (is_ident_start(*cur) && parse_ident() &&
            !is_type_word() && !ident_is("const") &&
            !ident_is("static") && !ident_is("volatile") &&
            !ident_is("extern") && !ident_is("register") &&
            !ident_is("struct") && !ident_is("union") &&
            !ident_is("enum") && !is_typedef_name())
            kr = 1;
        cur = save_kr;
    }
    if (params_done) {
        if (*cur == ')')
            cur++;  /* ')' を消費する */
    } else if (kr) {
        int pinfo[56];  /* 引数ごとに7個 (parse_kr_params) */
        if (!parse_kr_params(&pnames[0][0], pinfo, &np))
            return 0;
        for (int k = 0; k < np; k++) {
            plens[k] = pinfo[k * 7 + 0];
            pbs[k] = pinfo[k * 7 + 1];
            pet[k] = pinfo[k * 7 + 2];
            ppl[k] = pinfo[k * 7 + 3];
            pst[k] = pinfo[k * 7 + 4];
            pfs[k] = pinfo[k * 7 + 5];
            pqu[k] = pinfo[k * 7 + 6];
        }
    } else {
        /* 引数の並び: 型 [名前] (, 型 [名前])* (v22 で複数) */
        for (;;) {
            if (np >= 8) {
                errmsg = "引数は8つまでです";
                return 0;
            }
            skip_spaces();  /* カンマの後の空白 (parse_type は
                             * 空白を飛ばして始まらないため) */
            if (cur[0] == '.' && cur[1] == '.' &&
                cur[2] == '.') {
                /* 可変長 (v66): ... は最後に1つだけ。
                 * va_start のために名前つきが1つ以上要る */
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
                errmsg = "引数は 型 名前 の形で書きます";
                return 0;
            }
            pbs[np] = parse_type_bsize;
            pet[np] = parse_type_etype;
            ppl[np] = parse_type_plevel;
            pst[np] = parse_type_struct;
            pfs[np] = parse_type_fsig;
            pqu[np] = qual_resolve(parse_type_quals,
                                   scan_trailing_quals(),
                                   parse_type_plevel);
            /* 構造体の引数は値渡し (v45 で解禁) */
            plens[np] = 0;
            skip_spaces();
            if (*cur == '(') {
                /* 関数ポインタ引数の直接の形 (v44):
                 * 型 (*名前) (引数の型の並び) */
                int dsig;
                int darr;
                if (!parse_fptr_decl(pet[np], ppl[np], pst[np],
                                     pfs[np], pnames[np],
                                     &plens[np], &darr, &dsig))
                    return 0;
                if (darr >= 0) {
                    errmsg = "関数ポインタの配列は引数にできません";
                    return 0;
                }
                pbs[np] = 8;
                pet[np] = 8;
                ppl[np] = 0;
                pst[np] = -1;
                pfs[np] = dsig + 1;
            } else if (is_ident_start(*cur)) {
                if (!parse_ident())
                    return 0;
                plens[np] = ident_len;
                for (int i = 0; i < ident_len; i++)
                    pnames[np][i] = ident_buf[i];
            }
            skip_spaces();
            if (*cur == '[') {
                /* 配列の形の引数 (v76): char *argv[] は
                 * char **argv と同じ。C では引数の配列は
                 * 先頭要素へのポインタに化けるので、
                 * 段数を1つ増やす。大きさは書いても
                 * 読み捨てる */
                cur++;
                skip_spaces();
                if (*cur != ']') {
                    if (parse_const_value() < 0)
                        return 0;
                }
                if (!expect_char(']', "引数の [ の後には ] が必要です"))
                    return 0;
                /* 要素の大きさは歩幅になるので残す
                 * (int a[] は 4 バイト歩幅。LP64 化で
                 * int が 8 バイトでなくなったため、
                 * 一律 8 にすると添字がずれる)。
                 * 要素自体がポインタのときだけ 8 */
                if (ppl[np] >= 1)
                    pbs[np] = 8;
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
    }
    if (!is_new && func_nparams[f] != np) {
        errmsg = "宣言と定義で引数の数が合いません";
        return 0;
    }
    if (!is_new && sig_variadic[func_sig[f]] != variadic) {
        errmsg = "宣言と定義で可変長 (...) の有無が合いません";
        return 0;
    }
    if (variadic && ret_st >= 0 && ret_pl == 0) {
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
    func_nparams[f] = np;
    /* 署名を引く (v44): 関数ポインタとの照合に使う */
    for (int i = 0; i < np; i++) {
        sig_scr_pet[i] = pet[i];
        sig_scr_ppl[i] = ppl[i];
        sig_scr_pst[i] = pst[i];
        sig_scr_pfs[i] = pfs[i];
    }
    func_sig[f] = sig_intern(func_ret_etype[f], ret_pl, ret_st,
                             ret_fs, np, variadic);
    if (func_sig[f] < 0)
        return 0;
    skip_spaces();
    if (*cur == ';') {
        /* プロトタイプ (宣言だけ、v24)。本体は後から
         * 定義されてもよいし、最後まで無ければ外部の
         * 関数として、呼び出しが残れば生成でエラー */
        cur++;
        return 1;
    }
    if (!expect_char('{', "関数の本体は { で始めるか、宣言は ; で終えます"))
        return 0;
    /* 定義が来た。既に本体があれば二重定義 (v33:
     * プロトタイプは定義の前でも後でもよいが、
     * 本体は1つだけ。C の作法と同じ) */
    if (func_has_body[f]) {
        errmsg = "同じ名前の関数が二つあります";
        return 0;
    }
    /* 定義では値の引数・戻り値の構造体が完成して
     * いなければならない (宣言だけなら未完成でも
     * よい。ポインタはどちらでもよい) */
    if (ret_st >= 0 && ret_pl == 0 &&
        stag_complete[ret_st] != 1) {
        errmsg = "未完成の構造体を値で返す関数は定義できません";
        return 0;
    }
    for (int k = 0; k < np; k++) {
        if (pst[k] >= 0 && ppl[k] == 0 &&
            stag_complete[pst[k]] != 1) {
            errmsg = "未完成の構造体を値で受ける関数は定義できません";
            return 0;
        }
    }
    /* 定義: 引数の変数を登録する (名前が必須) */
    int save_cur_func = parse_cur_func;
    parse_cur_func = f;
    for (int k = 0; k < np; k++) {
        if (plens[k] == 0) {
            errmsg = "引数の名前が必要です";
            return 0;
        }
        /* 構造体の引数は複数スロットを占める (v45) */
        int pnslots = (pst[k] >= 0 && ppl[k] == 0)
            ? (stag_size[pst[k]] + 7) / 8 : 1;
        int var = define_var_full(pnames[k], plens[k], pbs[k],
                                  ppl[k], 1, pet[k], pst[k], pnslots);
        if (var < 0)
            return 0;
        var_fsig[var] = (char)pfs[k];
        var_qual[var] = (char)pqu[k];
        func_param_var[f * 8 + k] = var;
    }
    /* main という名前の関数は特別扱い (v12): プログラムの
     * 入口になる。入口そのものの生成は gen_all が行う
     * (main を呼び出す jal を置く)。v22 からは main も
     * 引数を持てる: KosabaOS ターゲットでは入口が決め打ち
     * の argv を a0 / a1 に渡す (gen_all の説明参照)。
     * ベアメタルでは引数は用意されない (値は不定) */
    if (name_len == 4 && name_buf[0] == 'm' && name_buf[1] == 'a' &&
        name_buf[2] == 'i' && name_buf[3] == 'n') {
        prog_main = f;
    }
    int save_in_func = parse_in_func;
    parse_in_func = 1;
    int body = parse_stmt_list(1);
    parse_in_func = save_in_func;
    parse_cur_func = save_cur_func;
    if (body == -2)
        return 0;
    /* ラベルの後始末 (v68): この関数で使われたのに
     * 定義が無いラベルがあればエラーにする */
    for (int i = 0; i < nlabels; i++) {
        if (label_owner[i] == f && label_used[i] &&
            !label_defined[i]) {
            errmsg = "goto の飛び先のラベルが定義されていません";
            return 0;
        }
    }
    func_body[f] = body;
    func_has_body[f] = 1;
    func_file[f] = (char)parse_file_idx;
    if (kr)
        /* 受けるが警告する (-std 段1の決定)。
         * 本体まで読めた定義ごとに1回出す */
        warn_msg("K&R形式の関数定義を受けました (C23ではエラーになります。プロトタイプ付きの定義への書き換えを勧めます)");
    return 1;
}


/* for の初期化部・更新部の1つ分を読む。
 * 形は式 (代入の段) そのもの: 変数・メンバ (. と ->)・
 * 要素・*ポインタへの代入と複合代入、++/--、呼び出し、
 * キャスト越しの書き込みまで、式として書けるものは
 * 全部書ける (Berkeley DB 1.85 hash.c の
 * bucket++, hashp->cndx = 1 が入口。以前は変数への
 * 代入と ++/-- と *先 だけの専用の読み方だった)。
 * 式でないものが2つ残る:
 *   putc ( 式 ) -- 組み込みの出力文 (初期化部では
 *     以前から書けた)
 *   未宣言の名前 = 式 -- 代入文と同じく、その場で
 *     変数として名簿に載せる (右辺を読んでから)。
 *     宣言済みの名前は式の代入として読むので、
 *     構造体の丸ごと代入も同じ道を通る
 * 失敗したら -1 */
static int parse_for_piece(void) {
    skip_spaces();
    if (is_ident_start(*cur)) {
        char *save = cur;
        if (parse_ident()) {
            char name_buf[32];
            int name_len = ident_len;
            for (int i = 0; i < name_len; i++)
                name_buf[i] = ident_buf[i];
            int is_putc = ident_is("putc");
            skip_spaces();
            if (is_putc && *cur == '(') {
                cur++;
                int expr = parse_expr();
                if (expr < 0)
                    return -1;
                if (!expect_char(')',
                                 "putc の式の後には ) が必要です"))
                    return -1;
                return new_node(NODE_PUTC, 0, expr, 0);
            }
            if (*cur == '=' && cur[1] != '=' &&
                find_var(name_buf, name_len) < 0 &&
                find_array(name_buf, name_len) < 0 &&
                find_func(name_buf, name_len) < 0 &&
                find_enum_const(name_buf, name_len) < 0) {
                cur++;
                int expr = parse_expr();
                if (expr < 0)
                    return -1;
                int var = define_var(name_buf, name_len);
                if (var < 0)
                    return -1;
                return new_node(NODE_ASSIGN, var, expr, 0);
            }
        }
        cur = save;
    }
    return parse_expr();
}

/* for の初期化部・更新部を読む: 1つ分をカンマで
 * 繋いだもの (カンマ演算子)。値は捨てる場所なので、
 * 繋ぎは NODE_COMMA で表す。1つだけならそのまま返す
 * (更新部の ++ や代入を最適化が見分けられる形を
 * 保つため)。失敗したら -1 */
static int parse_for_clause(void) {
    int lhs = parse_for_piece();
    if (lhs < 0)
        return -1;
    for (;;) {
        skip_spaces();
        if (*cur != ',')
            return lhs;
        cur++;
        int rhs = parse_for_piece();
        if (rhs < 0)
            return -1;
        lhs = new_node(NODE_COMMA, 0, lhs, rhs);
        if (lhs < 0)
            return -1;
    }
}

/* 文を1つ読み、その AST ノードを返す。失敗したら -1。
 * 呼び出し時点でカーソルは文の頭にあること */
/* 制御文の本体を読む (v25): { 文の並び } でも文1つでも
 * よい (C の本来の形)。失敗したら -2、空の本体なら -1、
 * それ以外は本体の先頭ノードを返す (parse_stmt_list と
 * 同じ約束)。v24 までは { } が必須だった */
static int parse_body(void) {
    skip_spaces();
    if (*cur == ';') {
        cur++;  /* 空の本体 while (...) ; (tail 移植) */
        return new_node(NODE_NUM, 0, 0, 0);
    }
    if (*cur == '{') {
        cur++;
        scope_enter();
        int body = parse_stmt_list(1);
        scope_exit();
        return body;
    }
    int s = parse_stmt();
    if (s < 0)
        return -2;
    return s;
}

int parse_stmt(void) {
    skip_spaces();
    if (*cur == '{') {
        /* 裸のブロック (v25): { 文の並び } 自体が文になる。
         * 中身の並びをそのまま返す。スコープを作る (v73) */
        cur++;
        scope_enter();
        int body = parse_stmt_list(1);
        scope_exit();
        if (body == -2)
            return -1;
        return body;
    }
    if (*cur == '(') {
        /* 式の文 (v75): (void)f(); のような形。
         * 式を読んで ; で終わり、値は捨てる */
        int e = parse_expr();
        if (e < 0)
            return -1;
        if (!expect_char(';', "式の文の終わりには ; が必要です"))
            return -1;
        return e;
    }
    if (is_ident_start(*cur)) {
        /* 型で始まる文は宣言 (関数定義は頭専用で、
         * parse_stmt_list がそちらへ振り分ける) */
        char *tsave = cur;
        if (parse_ident() &&
            (is_type_word() || ident_is("const") || ident_is("static") || ident_is("volatile") || ident_is("extern") || ident_is("register") ||
             is_typedef_name() || ident_is("struct") ||
             ident_is("union") || ident_is("enum"))) {
            cur = tsave;
            return parse_decl_stmt();
        }
        cur = tsave;
    }
    if (*cur == '*') {
        /* キャスト越しの書き込み文
         * (*(int *)p = 42;、Berkeley DB 1.85 の
         * *(u_int32_t *)dest = ...、2026-12-25):
         * 相手が '(' で始まる形は、代入式として
         * そのまま読む。複合代入 (*(int *)p += 1;)
         * も同じ道で、書く幅はキャスト先の型で
         * 決まる (deref_etype がキャストを見る) */
        char *star_save = cur;
        cur++;
        skip_spaces();
        if (*cur == '(') {
            cur = star_save;
            int e = parse_expr();
            if (e < 0)
                return -1;
            if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                return -1;
            return e;
        }
        cur = star_save;
        /* メモリ書き込み文: * 先 = 式 ;
         * 先は変数 (ポインタ) か数 (絶対アドレス)。
         * デバイスへ書くのはこの形: *0x10000000 = c; は
         * 「UART の送信窓口へ c を置く = 送信する」になる */
        cur++;
        skip_spaces();
        int addr = parse_primary_node();
        if (addr < 0)
            return -1;
        int akind = node_kind[addr];
        if (akind != NODE_VAR && akind != NODE_NUM &&
            akind != NODE_POSTINC && akind != NODE_POSTDEC) {
            /* *要素 = 値 / *メンバ = 値 の形
             * (*a[i] = v;、2026-12-25): 代入式
             * としてそのまま読む */
            cur = star_save;
            int e = parse_expr();
            if (e < 0)
                return -1;
            if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                return -1;
            return e;
        }
        int pre_post = 0;
        if (akind == NODE_POSTINC || akind == NODE_POSTDEC) {
            /* *p++ は後置の段が包んで来る */
            pre_post = akind;
            addr = new_node(NODE_VAR, node_val[addr], 0, 0);
            if (addr < 0)
                return -1;
            akind = NODE_VAR;
        }
        if (akind != NODE_VAR && akind != NODE_NUM) {
            errmsg = "書き込む先は変数 (ポインタ) かアドレス (数) です";
            return -1;
        }
        /* *p++ = 式 ; (tail 移植): 書いてから進める */
        skip_spaces();
        int post = pre_post;
        if (akind == NODE_VAR &&
            ((cur[0] == '+' && cur[1] == '+') ||
             (cur[0] == '-' && cur[1] == '-'))) {
            post = cur[0] == '+' ? NODE_POSTINC : NODE_POSTDEC;
            cur += 2;
        }
        /* *先 op= 式 ; の複合代入も受ける。左辺は
         * *先 の形にして NODE_CASSIGN へ渡す */
        {
            int cop = -1;
            int clen = 2;
            if (cur[0] == '<' && cur[1] == '<' && cur[2] == '=') {
                cop = NODE_SHL;
                clen = 3;
            } else if (cur[0] == '>' && cur[1] == '>' &&
                       cur[2] == '=') {
                cop = NODE_SHR;
                clen = 3;
            } else if (cur[1] == '=' && cur[0] != '=') {
                if (cur[0] == '+') cop = NODE_ADD;
                else if (cur[0] == '-') cop = NODE_SUB;
                else if (cur[0] == '*') cop = NODE_MUL;
                else if (cur[0] == '/') cop = NODE_DIV;
                else if (cur[0] == '%') cop = NODE_MOD;
                else if (cur[0] == '&') cop = NODE_AND;
                else if (cur[0] == '|') cop = NODE_OR;
                else if (cur[0] == '^') cop = NODE_XOR;
            }
            if (cop >= 0) {
                cur += clen;
                int cval = parse_expr();
                if (cval < 0)
                    return -1;
                if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                    return -1;
                int deref = new_node(NODE_DEREF, 0, addr, 0);
                if (deref < 0)
                    return -1;
                int ca = new_node(NODE_CASSIGN, cop, deref, cval);
                if (ca >= 0 && post) {
                    int inc = new_node(post, node_val[addr], 0, 0);
                    if (inc < 0)
                        return -1;
                    node_next[ca] = inc;
                }
                return ca;
            }
        }
        skip_spaces();
        if (*cur != '=' || cur[1] == '=') {
            /* 代入ではない *式 の文 (*p; 等)。
             * 式の文として読み直す */
            cur = star_save;
            int e = parse_expr();
            if (e < 0)
                return -1;
            if (!expect_char(';', "文の終わりには ; が必要です"))
                return -1;
            return e;
        }
        if (!expect_char('=', "メモリ書き込みは *先 = 式 ; の形です"))
            return -1;
        int val = parse_expr();
        if (val < 0)
            return -1;
        if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
            return -1;
        int store = new_node(NODE_STORE, 0, addr, val);
        if (post && store >= 0) {
            int inc = new_node(post, node_val[addr], 0, 0);
            if (inc < 0)
                return -1;
            node_next[store] = inc;
        }
        return store;
    }
    if ((cur[0] == '+' && cur[1] == '+') ||
        (cur[0] == '-' && cur[1] == '-')) {
        /* 前置の増減文: ++ 名前 ; / -- 名前 ; (v19) */
        int e = parse_unary_expr();
        if (e < 0)
            return -1;
        if (!expect_char(';', "文の終わりには ; が必要です"))
            return -1;
        return e;
    }
    char *stmt_name_start = cur;  /* 要素の増減文の読み直し用 */
    if (!parse_ident())
        return -1;

    if (ident_is("do")) {
        /* do 本体 while ( 条件 ); (v48)。本体は
         * { } か文1つ (while と同じ parse_body)。
         * 条件は後ろで読むので、ノードの欄は
         * NODE_WHILE と同じ (lhs = 条件、rhs = 本体) */
        parse_loop_depth++;
        int body = parse_body();
        parse_loop_depth--;
        if (body == -2)
            return -1;
        skip_spaces();
        if (!is_ident_start(*cur) || !parse_ident() ||
            !ident_is("while")) {
            errmsg = "do の後には while が必要です";
            return -1;
        }
        if (!expect_char('(', "while の後には ( が必要です"))
            return -1;
        int cond = parse_expr();
        if (cond < 0)
            return -1;
        if (!expect_char(')', "while の条件の後には ) が必要です"))
            return -1;
        if (!expect_char(';', "do-while の終わりには ; が必要です"))
            return -1;
        return new_node(NODE_DOWHILE, 0, cond, body);
    }

    if (ident_is("while")) {
        /* while ( 条件 ) 本体。本体は { } か文1つ (v25) */
        if (!expect_char('(', "while の後には ( が必要です"))
            return -1;
        int cond = parse_expr();
        if (cond < 0)
            return -1;
        if (!expect_char(')', "while の条件の後には ) が必要です"))
            return -1;
        parse_loop_depth++;
        int body = parse_body();
        parse_loop_depth--;
        if (body == -2)
            return -1;
        return new_node(NODE_WHILE, 0, cond, body);
    }

    if (ident_is("putc")) {
        /* putc ( 式 ); -- 組み込みの出力文 */
        if (!expect_char('(', "putc の後には ( が必要です"))
            return -1;
        int expr = parse_expr();
        if (expr < 0)
            return -1;
        if (!expect_char(')', "putc の式の後には ) が必要です"))
            return -1;
        if (!expect_char(';', "putc 文の終わりには ; が必要です"))
            return -1;
        return new_node(NODE_PUTC, 0, expr, 0);
    }

    if (ident_is("if")) {
        /* if ( 条件 ) 本体 [ else 本体 ] (v25)。
         * 本体は { } でも文1つでもよい。else if は
         * 「else の本体が if 文1つ」として自然に読める */
        if (!expect_char('(', "if の後には ( が必要です"))
            return -1;
        int cond = parse_expr();
        if (cond < 0)
            return -1;
        if (!expect_char(')', "if の条件の後には ) が必要です"))
            return -1;
        int then_body = parse_body();
        if (then_body == -2)
            return -1;
        /* else があるかを先読みする (無ければ巻き戻す) */
        int else_body = -1;
        char *save = cur;
        skip_spaces();
        if (is_ident_start(*cur) && parse_ident() &&
            ident_is("else")) {
            else_body = parse_body();
            if (else_body == -2)
                return -1;
        } else {
            cur = save;  /* else ではなかった */
        }
        return new_node(NODE_IF, else_body, cond, then_body);
    }

    if (ident_is("for")) {
        /* for ( 初期化 ; 条件 ; 更新 ) { 本体 } (v20)。
         * while への読み替えで作る: 初期化は for の前に1回、
         * 更新は本体の最後に (NODE_FORSTEP で包んで) 繋ぐ。
         * 条件が空なら「数の 1」(= 常に成り立つ) にする。
         * 3つの欄はどれも式で、カンマ演算子で繋げる
         * (C17 6.8.5.3)。初期化だけは宣言でもよい */
        if (!expect_char('(', "for の後には ( が必要です"))
            return -1;
        int init = -1;
        skip_spaces();
        if (*cur == ';') {
            cur++;  /* 初期化なし */
        } else {
            /* 型で始まれば宣言つきの初期化 (for (int i = 0; …)、
             * v21 で対応。typedef 名・struct / union / enum
             * で始まる宣言も同じ)。それ以外は式
             * (カンマ演算子で繋げる) */
            char *save = cur;
            int is_decl = is_ident_start(*cur) && parse_ident() &&
                          (is_type_word() || ident_is("const") || ident_is("static") || ident_is("volatile") || ident_is("extern") || ident_is("register") ||
                           is_typedef_name() || ident_is("struct") ||
                           ident_is("union") || ident_is("enum"));
            cur = save;
            if (is_decl) {
                init = parse_decl_stmt();  /* ';' まで読む */
            } else {
                init = parse_for_clause();
                if (init >= 0 &&
                    !expect_char(';',
                                 "for の初期化の後には ; が必要です"))
                    return -1;
            }
            if (init < 0)
                return -1;
        }
        int cond;
        skip_spaces();
        if (*cur == ';') {
            cond = new_node(NODE_NUM, 1, 0, 0);
            if (cond < 0)
                return -1;
            cur++;  /* 条件なし = 常に成り立つ */
        } else {
            cond = parse_comma_expr();
            if (cond < 0)
                return -1;
            if (!expect_char(';', "for の条件の後には ; が必要です"))
                return -1;
        }
        skip_spaces();
        int step = -1;
        if (*cur != ')') {
            step = parse_for_clause();
            if (step < 0)
                return -1;
        }
        if (!expect_char(')', "for の後には ) が必要です"))
            return -1;
        parse_loop_depth++;
        int body = parse_body();
        parse_loop_depth--;
        if (body == -2)
            return -1;
        if (step >= 0) {
            /* 更新は本体の最後に繋ぐ。continue の飛び先が
             * この文の頭になる (生成側の約束)。カンマで
             * 繋いだ更新も1つの式 (NODE_COMMA) なので
             * 包みは1つでよい */
            int wrap = new_node(NODE_FORSTEP, step, 0, 0);
            if (wrap < 0)
                return -1;
            if (body < 0)
                body = wrap;
            else {
                int tail = body;
                while (node_next[tail] >= 0)
                    tail = node_next[tail];
                node_next[tail] = wrap;
            }
        }
        return new_node(NODE_FOR, init, cond, body);
    }

    if (ident_is("switch")) {
        /* switch ( 制御式 ) { case 群... } (v43、設計は
         * doc/switch.md)。本体は { } 必須。case / default の
         * ラベルで区切られた文の並びを NODE_CASE の連鎖にし、
         * NODE_SWITCH の rhs に置く。ラベルの定数は
         * eval_const で確定し、重複はエラーにする */
        if (!expect_char('(', "switch の後には ( が必要です"))
            return -1;
        int cond = parse_expr();
        if (cond < 0)
            return -1;
        if (!expect_char(')', "switch の制御式の後には ) が必要です"))
            return -1;
        skip_spaces();
        if (*cur != '{') {
            errmsg = "switch の本体は { } で書きます";
            return -1;
        }
        cur++;
        parse_switch_depth++;
        scope_enter();
        int case_base = parse_case_stack_n;
        int groups = -1;
        int gtail = -1;
        int group = -1;   /* 今の NODE_CASE */
        int stail = -1;   /* 今の case の文の末尾 */
        int seen_default = 0;
        int failed = 0;
        for (;;) {
            skip_spaces();
            if (*cur == ';') {
                cur++;  /* 空文 (マクロ展開の { ... }; ) */
                continue;
            }
            if (*cur == '}') {
                cur++;
                break;
            }
            if (*cur == '\0') {
                errmsg = "switch の本体が } で閉じていません";
                failed = 1;
                break;
            }
            /* ラベルかどうかを先読みする */
            char *save = cur;
            int is_label = 0;
            int is_default = 0;
            int label_val = 0;
            if (is_ident_start(*cur) && parse_ident()) {
                if (ident_is("case")) {
                    int e = parse_expr();
                    if (e < 0) {
                        failed = 1;
                        break;
                    }
                    long v;
                    if (eval_const(e, &v) != 1) {
                        errmsg = "case の後には定数が必要です";
                        failed = 1;
                        break;
                    }
                    if (v > 2147483647L || v < -2147483647L - 1) {
                        errmsg = "case の値が大きすぎます";
                        failed = 1;
                        break;
                    }
                    label_val = (int)v;
                    is_label = 1;
                } else if (ident_is("default")) {
                    is_default = 1;
                    is_label = 1;
                }
            }
            if (is_label) {
                if (!expect_char(':',
                                 "case / default の後には : が必要です")) {
                    failed = 1;
                    break;
                }
                if (is_default) {
                    if (seen_default) {
                        errmsg = "default は1つだけです";
                        failed = 1;
                        break;
                    }
                    seen_default = 1;
                } else {
                    int dup = 0;
                    for (int g = groups; g != -1; g = node_next[g]) {
                        if (node_rhs[g] == 0 &&
                            node_val[g] == label_val)
                            dup = 1;
                    }
                    if (dup) {
                        errmsg = "case の値が重なっています";
                        failed = 1;
                        break;
                    }
                }
                int gnode = new_node(NODE_CASE, label_val, -1,
                                     is_default);
                if (gnode < 0) {
                    failed = 1;
                    break;
                }
                if (groups < 0)
                    groups = gnode;
                else
                    node_next[gtail] = gnode;
                gtail = gnode;
                group = gnode;
                stail = -1;
                continue;
            }
            cur = save;  /* ラベルではなかった。文として読む */
            if (group < 0) {
                errmsg = "switch の本体は case か default から書きます";
                failed = 1;
                break;
            }
            int s = parse_stmt();
            if (s < 0) {
                failed = 1;
                break;
            }
            if (node_lhs[group] < 0)
                node_lhs[group] = s;
            else
                node_next[stail] = s;
            stail = s;
            while (node_next[stail] >= 0)
                stail = node_next[stail];
        }
        /* ループやブロックの中で見つけた case /
         * default (Duff's device) を、空の case 群
         * として末尾に足す。飛び先は生成側が文の
         * 並びの中の印 (NODE_CASE) で確定する。
         * 重複の検査もここでする */
        for (int i = case_base; i < parse_case_stack_n && !failed; i++) {
            int is_default = parse_case_stack_def[i];
            int label_val = parse_case_stack_val[i];
            if (is_default) {
                if (seen_default) {
                    errmsg = "default は1つだけです";
                    failed = 1;
                    break;
                }
                seen_default = 1;
            } else {
                for (int g = groups; g != -1; g = node_next[g]) {
                    if ((node_rhs[g] == 0 || node_rhs[g] == 2) &&
                        node_val[g] == label_val) {
                        errmsg = "case の値が重なっています";
                        failed = 1;
                    }
                }
                if (failed)
                    break;
            }
            /* rhs は 2 = 入れ子の case、3 = 入れ子の
             * default (直下は 0 / 1)。飛び先は文の
             * 並びの中の印で確定する */
            int gnode = new_node(NODE_CASE, label_val, -1,
                                 is_default ? 3 : 2);
            if (gnode < 0) {
                failed = 1;
                break;
            }
            if (groups < 0)
                groups = gnode;
            else
                node_next[gtail] = gnode;
            gtail = gnode;
        }
        parse_case_stack_n = case_base;
        parse_switch_depth--;
        scope_exit();
        if (failed)
            return -1;
        return new_node(NODE_SWITCH, 0, cond, groups);
    }

    if (ident_is("case") || ident_is("default")) {
        /* switch の中、ループやブロックの中の
         * ラベル (Duff's device、2026-12-25)。
         * switch 本体の直下のラベルは switch の
         * 解析が先に受けるので、ここへ来るのは
         * 入れ子の文の中のものだけ。控えに積み、
         * 印のノードを文の並びに置く */
        if (parse_switch_depth == 0) {
            errmsg = "case と default は switch の中でだけ使えます";
            return -1;
        }
        int is_default = ident_is("default");
        int label_val = 0;
        if (!is_default) {
            int e = parse_expr();
            if (e < 0)
                return -1;
            long v;
            if (eval_const(e, &v) != 1) {
                errmsg = "case の後には定数が必要です";
                return -1;
            }
            if (v > 2147483647L || v < -2147483647L - 1) {
                errmsg = "case の値が大きすぎます";
                return -1;
            }
            label_val = (int)v;
        }
        if (!expect_char(':',
                         "case / default の後には : が必要です"))
            return -1;
        if (parse_case_stack_n >= 256) {
            errmsg = "case が多すぎます";
            return -1;
        }
        parse_case_stack_val[parse_case_stack_n] = label_val;
        parse_case_stack_def[parse_case_stack_n] = is_default;
        parse_case_stack_n++;
        return new_node(NODE_CASE, label_val, -1,
                        is_default ? 3 : 2);
    }

    if (ident_is("break")) {
        if (parse_loop_depth == 0 && parse_switch_depth == 0) {
            errmsg = "break はループか switch の中でだけ使えます";
            return -1;
        }
        if (!expect_char(';', "break の後には ; が必要です"))
            return -1;
        return new_node(NODE_BREAK, 0, 0, 0);
    }

    if (ident_is("continue")) {
        if (parse_loop_depth == 0) {
            errmsg = "continue はループの中でだけ使えます";
            return -1;
        }
        if (!expect_char(';', "continue の後には ; が必要です"))
            return -1;
        return new_node(NODE_CONTINUE, 0, 0, 0);
    }

    if (ident_is("return")) {
        /* return (v20 で値なし、v22 で戻り値つきも)。
         * 値があれば NODE_RETURN の node_lhs に式を置く */
        if (!parse_in_func) {
            errmsg = "return は関数の中でだけ使えます";
            return -1;
        }
        skip_spaces();
        if (*cur == ';') {
            cur++;
            return new_node(NODE_RETURN, 0, -1, 0);
        }
        int val = parse_expr();
        if (val < 0)
            return -1;
        if (!expect_char(';', "return の後には ; が必要です"))
            return -1;
        return new_node(NODE_RETURN, 0, val, 0);
    }

    if (ident_is("goto")) {
        /* goto ラベル ; (v68、設計は doc/goto.md)。
         * 飛び先は関数単位の名前。定義の有無は関数の
         * 解析の終わりに検査する (前方ジャンプがある
         * ので、その場では決められない) */
        if (!parse_in_func) {
            errmsg = "goto は関数の中でだけ使えます";
            return -1;
        }
        skip_spaces();
        if (!is_ident_start(*cur)) {
            errmsg = "goto の後にはラベルの名前が必要です";
            return -1;
        }
        if (!parse_ident())
            return -1;
        int lb = label_intern();
        if (lb < 0)
            return -1;
        label_used[lb] = 1;
        if (parse_cur_func >= 0)
            func_has_goto[parse_cur_func] = 1;
        if (!expect_char(';', "goto の後には ; が必要です"))
            return -1;
        return new_node(NODE_GOTO, lb, 0, 0);
    }

    /* ラベルの定義 (v68): 文頭の名前の次が ':' なら
     * ラベルとして読む。名前は文頭で読んだ識別子が
     * ident_buf に残っている。三項演算子の ':' は
     * 式の中にしか現れないので衝突しない */
    skip_spaces();
    if (*cur == ':') {
        cur++;
        if (!parse_in_func) {
            errmsg = "ラベルは関数の中でだけ使えます";
            return -1;
        }
        int lb = label_intern();
        if (lb < 0)
            return -1;
        if (label_defined[lb]) {
            errmsg = "同じラベルが二重に定義されています";
            return -1;
        }
        label_defined[lb] = 1;
        if (parse_cur_func >= 0)
            func_has_goto[parse_cur_func] = 1;
        return new_node(NODE_LABEL, lb, 0, 0);
    }

    char name_buf[32];
    int name_len = ident_len;
    for (int i = 0; i < name_len; i++)
        name_buf[i] = ident_buf[i];

    /* メンバへの書き込み・増減文 (v37): 名前から始まる
     * designator に . か -> が含まれていたら (先読みで
     * 確かめる)、頭に戻して後置の段で読み直し、= なら
     * 要素への書き込み (ELEM_STORE) にする */
    {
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
        }
        if (ok && has &&
            ((*p == '=' && p[1] != '=') ||
             (p[0] == '+' && p[1] == '+') ||
             (p[0] == '-' && p[1] == '-') ||
             (p[1] == '=' && (p[0] == '+' || p[0] == '-' ||
                              p[0] == '*' || p[0] == '/' ||
                              p[0] == '%' || p[0] == '&' ||
                              p[0] == '|' || p[0] == '^')) ||
             (p[2] == '=' && ((p[0] == '<' && p[1] == '<') ||
                              (p[0] == '>' && p[1] == '>'))))) {
            cur = stmt_name_start;
            int d = parse_postfix_expr();
            if (d < 0)
                return -1;
            skip_spaces();
            int mcop = -1;
            int mlen = 2;
            if (cur[0] == '<' && cur[1] == '<' && cur[2] == '=') {
                mcop = NODE_SHL;
                mlen = 3;
            } else if (cur[0] == '>' && cur[1] == '>' &&
                       cur[2] == '=') {
                mcop = NODE_SHR;
                mlen = 3;
            } else if (cur[1] == '=' && cur[0] != '=') {
                if (cur[0] == '+') mcop = NODE_ADD;
                else if (cur[0] == '-') mcop = NODE_SUB;
                else if (cur[0] == '*') mcop = NODE_MUL;
                else if (cur[0] == '/') mcop = NODE_DIV;
                else if (cur[0] == '%') mcop = NODE_MOD;
                else if (cur[0] == '&') mcop = NODE_AND;
                else if (cur[0] == '|') mcop = NODE_OR;
                else if (cur[0] == '^') mcop = NODE_XOR;
            }
            if ((*cur == '=' && cur[1] != '=') || mcop >= 0) {
                cur += mcop >= 0 ? mlen : 1;
                int val = parse_expr();
                if (val < 0)
                    return -1;
                if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                    return -1;
                if (node_kind[d] != NODE_MEMBER &&
                    node_kind[d] != NODE_MELEM &&
                    node_kind[d] != NODE_DEREF) {
                    errmsg = "メンバへの書き込みの形が違います";
                    return -1;
                }
                if (mcop >= 0)
                    /* 複合代入は住所を1回だけ作る
                     * 専用ノード (左辺評価1回) */
                    return new_node(NODE_CASSIGN, mcop, d, val);
                if (node_kind[d] == NODE_DEREF)
                    /* ポインタメンバの要素への書き込み文
                     * (p->dir[i] = 値;): 左辺は
                     * *(p->dir + i) なので、式としての
                     * 代入と同じく住所への書き込み
                     * (NODE_STORE) にする。if の条件式の
                     * 中では以前から通っていた形
                     * (Berkeley DB 1.85 hash.c。
                     * 2026-12-25) */
                    return new_node(NODE_STORE, 0,
                                    node_lhs[d], val);
                return new_node(NODE_ELEM_STORE, 0, d, val);
            }
            if (!expect_char(';', "文の終わりには ; が必要です"))
                return -1;
            return d;  /* ++ / -- は後置の段が包んだ */
        }
    }

    /* 名前の次が '[' なら、要素への書き込み文:
     * 配列なら 名前 [ 添字 ] = 式 ; (2次元は [ 行 ] [ 列 ])、
     * ポインタ変数なら 名前 [ 添字 ] = 式 ; (v23) */
    skip_spaces();
    if (*cur == '[') {
        /* 要素への増減文 (v25) と複合代入文: 名前
         * [ 添字 ] ++ ; / 名前 [ 添字 ] op= 式 ; の
         * 形は、添字列の後ろを先読みして見分ける。
         * 当たりなら巻き戻して式として読み直す
         * (後置の道具が要素への増減ノードを、代入の
         * 段が NODE_CASSIGN を作る) */
        {
            char *p = cur;
            int depth = 0;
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
            if (depth == 0 &&
                ((p[0] == '+' && p[1] == '+') ||
                 (p[0] == '-' && p[1] == '-') ||
                 (p[1] == '=' && (p[0] == '+' || p[0] == '-' ||
                                  p[0] == '*' || p[0] == '/' ||
                                  p[0] == '%' || p[0] == '&' ||
                                  p[0] == '|' || p[0] == '^')) ||
                 (p[2] == '=' && ((p[0] == '<' && p[1] == '<') ||
                                  (p[0] == '>' && p[1] == '>'))))) {
                /* 名前の頭に戻して式として読み直す */
                cur = stmt_name_start;
                int e = parse_expr();
                if (e < 0)
                    return -1;
                if (!expect_char(';', "文の終わりには ; が必要です"))
                    return -1;
                return e;
            }
        }
        int a = find_array(name_buf, name_len);
        if (a >= 0) {
            cur++;
            int idx = parse_expr();
            if (idx < 0)
                return -1;
            if (!expect_char(']', "添字の後には ] が必要です"))
                return -1;
            skip_spaces();
            if (*cur == '[' && arr_cols[a] == 0 &&
                arr_plevel[a] >= 1) {
                /* ポインタの配列への二重添字 (v77):
                 * args[0][1] = c。式として読み直す */
                cur = stmt_name_start;
                int e = parse_expr();
                if (e < 0)
                    return -1;
                if (!expect_char(';', "文の終わりには ; が必要です"))
                    return -1;
                return e;
            }
            if (*cur == '[') {
                /* 2次元の要素への書き込み (v23)。
                 * 要素を表す式ノードを包んで文にする */
                if (arr_cols[a] == 0) {
                    errmsg = "1次元の配列に付けられる添字は1つだけです";
                    return -1;
                }
                cur++;
                int idx2 = parse_expr();
                if (idx2 < 0)
                    return -1;
                if (!expect_char(']', "添字の後には ] が必要です"))
                    return -1;
                if (!expect_char('=', "要素への書き込みは 名前[行][列] = 式 ; の形です"))
                    return -1;
                int val = parse_expr();
                if (val < 0)
                    return -1;
                if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                    return -1;
                int elem = new_node(NODE_INDEX2, a, idx, idx2);
                return new_node(NODE_ELEM_STORE, 0, elem, val);
            }
            if (!expect_char('=', "配列への書き込みは 名前[添字] = 式 ; の形です"))
                return -1;
            int val = parse_expr();
            if (val < 0)
                return -1;
            if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
                return -1;
            return new_node(NODE_INDEX_STORE, a, idx, val);
        }
        /* ポインタの添字書き込み (v23) */
        int var = find_var(name_buf, name_len);
        if (var < 0 || var_plevel[var] < 1) {
            errmsg = "添字 [ ] を付けられるのは配列かポインタだけです";
            return -1;
        }
        cur++;
        int idx = parse_expr();
        if (idx < 0)
            return -1;
        if (!expect_char(']', "添字の後には ] が必要です"))
            return -1;
        skip_spaces();
        if (*cur == '[' && var_plevel[var] >= 2) {
            /* ポインタのポインタへの二重添字 (v77):
             * argv[i][0] = c。式として読み直す */
            cur = stmt_name_start;
            int e = parse_expr();
            if (e < 0)
                return -1;
            if (!expect_char(';', "文の終わりには ; が必要です"))
                return -1;
            return e;
        }
        if (!expect_char('=', "要素への書き込みは 名前[添字] = 式 ; の形です"))
            return -1;
        int val = parse_expr();
        if (val < 0)
            return -1;
        if (!expect_char(';', "書き込み文の終わりには ; が必要です"))
            return -1;
        int elem = new_node(NODE_PINDEX, var, 0, idx);
        return new_node(NODE_ELEM_STORE, 0, elem, val);
    }

    /* 名前の次が '(' なら、関数の呼び出し文:
     * 名前 ( [式の並び] ) ; 。作るノードは式としての
     * 呼び出し (parse_primary_node) と同じ NODE_CALL で、
     * 文の位置では戻り値を捨てる。関数は定義済みのもの
     * だけ呼べる (「使う前に定義」の約束は関数も同じ) */
    if (*cur == '(') {
        if (ident_is("syscall3") || ident_is("va_start") ||
            ident_is("va_arg") || ident_is("va_end")) {
            /* 組み込みの呼び出し文 (v27、va_* は v66):
             * 式として読み直して、戻り値は捨てる */
            cur = stmt_name_start;
            int e = parse_primary_node();
            if (e < 0)
                return -1;
            if (!expect_char(';', "呼び出し文の終わりには ; が必要です"))
                return -1;
            return e;
        }
        int f = find_func(name_buf, name_len);
        if (f < 0) {
            errmsg = "定義されていない関数が呼ばれました";
            return -1;
        }
        cur++;
        int args;
        if (!parse_call_list(f, &args))
            return -1;
        if (!expect_char(';', "呼び出し文の終わりには ; が必要です"))
            return -1;
        return new_node(NODE_CALL, f, args, 0);
    }

    /* 名前の次が ++ / -- なら、後置の増減文 (v19):
     * 名前 ++ ; / 名前 -- ; */
    skip_spaces();
    if ((cur[0] == '+' && cur[1] == '+') ||
        (cur[0] == '-' && cur[1] == '-')) {
        int var = find_var(name_buf, name_len);
        if (var < 0) {
            errmsg = "代入されていない変数が使われました";
            return -1;
        }
        int kind = cur[0] == '+' ? NODE_POSTINC : NODE_POSTDEC;
        cur += 2;
        if (!expect_char(';', "文の終わりには ; が必要です"))
            return -1;
        return new_node(kind, var, 0, 0);
    }

    /* 複合代入 (v25): 名前 op= 式 ; は
     * 名前 = 名前 op 式 ; と同じ意味として読む。
     * 対象は変数だけ (要素への複合代入は扱わない) */
    {
        int cop = -1;
        int clen = 0;
        if (cur[0] == '+' && cur[1] == '=') { cop = NODE_ADD; clen = 2; }
        else if (cur[0] == '-' && cur[1] == '=') { cop = NODE_SUB; clen = 2; }
        else if (cur[0] == '*' && cur[1] == '=') { cop = NODE_MUL; clen = 2; }
        else if (cur[0] == '/' && cur[1] == '=') { cop = NODE_DIV; clen = 2; }
        else if (cur[0] == '%' && cur[1] == '=') { cop = NODE_MOD; clen = 2; }
        else if (cur[0] == '<' && cur[1] == '<' && cur[2] == '=') { cop = NODE_SHL; clen = 3; }
        else if (cur[0] == '>' && cur[1] == '>' && cur[2] == '=') { cop = NODE_SHR; clen = 3; }
        else if (cur[0] == '&' && cur[1] == '=') { cop = NODE_AND; clen = 2; }
        else if (cur[0] == '|' && cur[1] == '=') { cop = NODE_OR; clen = 2; }
        else if (cur[0] == '^' && cur[1] == '=') { cop = NODE_XOR; clen = 2; }
        if (cop >= 0) {
            cur += clen;
            int cvar = find_var(name_buf, name_len);
            if (cvar < 0) {
                errmsg = "代入されていない変数が使われました";
                return -1;
            }
            int cexpr = parse_expr();
            if (cexpr < 0)
                return -1;
            int self = new_node(NODE_VAR, cvar, 0, 0);
            if (self < 0)
                return -1;
            int comb = new_node(cop, 0, self, cexpr);
            if (comb < 0)
                return -1;
            int anode = new_node(NODE_ASSIGN, cvar, comb, 0);
            if (anode < 0)
                return -1;
            skip_spaces();
            if (*cur == ',') {
                /* コンマ式の文 (head の
                 * argc -= optind, argv += optind;) */
                cur++;
                int rest = parse_stmt();
                if (rest < 0)
                    return -1;
                node_next[anode] = rest;
                return anode;
            }
            if (!expect_char(';', "代入文の終わりには ; が必要です"))
                return -1;
            return anode;
        }
    }

    /* 残る形は代入文: 名前 = 式 ;
     * 右辺を先に読んでから名簿に載せる (右辺の中で代入先
     * 自身を使うのは、初回代入ではまだ値が無いのでエラーに
     * なるのが正しい)。再代入では名簿に既にあるので読める */
    if (!expect_char('=', "文は 代入 (名前 = 式 ;) か while か putc か呼び出しです"))
        return -1;
    int expr = parse_expr();
    if (expr < 0)
        return -1;
    int var = define_var(name_buf, name_len);
    if (var < 0)
        return -1;
    int anode = new_node(NODE_ASSIGN, var, expr, 0);
    if (anode < 0)
        return -1;
    skip_spaces();
    if (*cur == ',') {
        cur++;
        int rest = parse_stmt();
        if (rest < 0)
            return -1;
        node_next[anode] = rest;
        return anode;
    }
    if (!expect_char(';', "代入文の終わりには ; が必要です"))
        return -1;
    return anode;
}

/* プログラム全体を読む。成功したら 1、失敗したら 0。
 * 結果は prog_stmts / prog_final / prog_has_final に置く */
int parse_program(char *program) {
    cur = program;
    nnode = 0;
    nvar = 0;
    ntdef = 0;
    nstag = 0;  /* 構造体もファイルごとに数え直す (v37) */
    nsmem = 0;
    var_nglobal = 0;
    parse_cur_func = -1;
    nstr = 0;
    str_used = 0;
    nfunc = 0;
    sl_reset();  /* 関数内 static の対応表も数え直す (v64) */
    narr = 0;
    arr_used = 0;
    arr_init_used = 0;
    arr_init_end = 0;
    prog_stmts = -1;
    prog_final = -1;
    prog_has_final = 0;
    prog_main = -1;
    has_var_inits = 0;
    lex_failed = 0;
    skip_spaces();

    /* v0 互換: プログラムが丸ごと1文字 (数字以外) なら、
     * その文字コードを数のノードとして扱う。
     * (この互換のため、1文字の変数名だけのプログラムは
     * 「その変数の値」ではなく「その文字コード」になる) */
    if (cur[0] != '\0' && cur[1] == '\0' && !is_digit(cur[0])) {
        prog_final = new_node(NODE_NUM, (unsigned char)cur[0], 0, 0);
        if (prog_final < 0)
            return 0;
        prog_has_final = 1;
        return 1;
    }

    int head = parse_stmt_list(0);
    if (head == -2)
        return 0;
    if (lex_failed)
        return 0;  /* 字句の失敗 (コメントの閉じ忘れ等) */
    if (head == -1 && !prog_has_final && nfunc == 0) {
        /* 文も式も無い = 空のプログラム。文だけのプログラムは
         * よいが、空は書き間違いとしてエラーにしておく */
        errmsg = "プログラムが空です";
        return 0;
    }
    if (prog_main >= 0 && (head != -1 || prog_has_final)) {
        /* main の形と、外に文を書く形の混ぜ書きは禁止。
         * どちらかに統一する (C の作法に合わせる) */
        errmsg = "main があるプログラムでは、文は main の中に書きます";
        return 0;
    }
    prog_stmts = head;
    return 1;
}

