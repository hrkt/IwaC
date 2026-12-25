/* kosaba_malloc.c -- iwac で訳す側の malloc / free (v65)
 *
 * iwac の表は v65 から起動時に malloc で確保する。
 * gcc で組む側は kosaba_lib.c の malloc が供給するが、
 * 分割セルフホスト (断片を nori でつなぐ側) には
 * iwac のサブセットで書いた供給元が要る。それが
 * このファイルで、方式は kosaba_lib.c と同じ
 * (静的アリーナを bump で配り、先頭1語に大きさを
 * 記録する。free は末尾のブロックだけ巻き戻し、
 * それ以外は何もしない。iwac の確保と解放は
 * LIFO で対になるので、これで足りる)。
 *
 * アリーナの大きさは frag プリセットのピーク
 * (1,133,776 バイト、2026-12-26 wrap 実測) に
 * 余裕を乗せた 1,310,720 バイトで、
 * build-frag.sh の -DARENA_BYTES と揃えてある。
 * 旧 917,504 は cap の引き上げに追随せず
 * ピークを超えたため広げた
 * リンクするのは iwac の断片を組むときだけで、
 * nori や通常のプログラムは kosaba_rt.c だけで
 * 組む (このファイルは含めない)。
 *
 * 外部関数は使わない。宣言もこのファイルの中で
 * 完結する (iwac のソース規律と同じ) */

static long malloc_arena[163840];  /* 1,310,720 / 8 */
static long malloc_used;

void *malloc(long n) {
    if (n <= 0)
        return 0;
    long words = (n + 7) / 8 + 1;  /* 先頭1語は記録用 */
    if (malloc_used + words > 163840)
        return 0;
    long *blk = &malloc_arena[malloc_used];
    blk[0] = words;
    malloc_used += words;
    return (void *)(blk + 1);
}

void free(void *p) {
    if (!p)
        return;
    long *blk = (long *)p - 1;
    if (blk + blk[0] == &malloc_arena[malloc_used])
        malloc_used = (long)(blk - malloc_arena);
}
