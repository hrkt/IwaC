/* malloc.c -- malloc 一族 (設計は doc/libc.md)
 *
 * 土台は KosabaOS の匿名 mmap (syscall 24/25)。
 * 256KB 単位で領域 (チャンク) を取り、その中を
 * boundary tag 式の free list で配る:
 *
 *   [見出し 16][中身][末尾 8]  の繰り返し
 *   見出しと末尾に「大きさ | 印」を置く
 *   (印: 1 = 使用中、2 = mmap 直取り)
 *
 * 大きさは 16 の倍数、中身は 16 バイト整列。
 * 解放時は前後の空きと合体する。128KB 以上の
 * 要求は mmap で直接取り、free で munmap する
 * (大きいバッファがアリーナを汚さないため)。
 * チャンクは OS へ返さない (プログラム終了で
 * OS が全部回収する)。
 *
 * malloc(0) は最小ブロックを返す。
 * realloc(p, 0) は free して NULL を返す。
 *
 * sys/mman.h は入れない (#define の上限 64 に
 * 当たるため)。mmap の引数は数値で書く:
 * prot 3 = PROT_READ | PROT_WRITE、
 * flags 34 = MAP_PRIVATE | MAP_ANONYMOUS、
 * 失敗は (void *)-1。
 */
void *mmap(void *addr, unsigned long length, int prot,
           int flags, int fd, long offset);
int munmap(void *addr, unsigned long length);
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define FLAG_USED 1
#define FLAG_MMAP 2
#define SIZE_MASK (-16)
#define MIN_BLOCK 48
#define CHUNK_BYTES 262144
#define MMAP_THRESHOLD 131072

static long *free_head;  /* 空きブロックの見出しの並び。
                          * 中身の先頭2語が次/前の見出し */

/* 見出しから off バイト先のアドレス。
 * (long)hdr + off と直接書くとポインタ演算の
 * 倍率 (8倍) が残る場合があるため、long の
 * 変数を経由する (実測で確認した iwac の癖) */
static long *blk_at(long *hdr, long off) {
    long addr;
    addr = (long)hdr;
    return (long *)(addr + off);
}

static long blk_size(long *hdr) {
    return hdr[0] & SIZE_MASK;
}

static void blk_set(long *hdr, long size, long flags) {
    long *foot;
    hdr[0] = size | flags;
    foot = blk_at(hdr, size - 8);
    foot[0] = size | flags;
}

static void list_remove(long *hdr) {
    long *next;
    long *prev;
    next = (long *)hdr[2];
    prev = (long *)hdr[3];
    if (prev != NULL)
        prev[2] = (long)next;
    else
        free_head = next;
    if (next != NULL)
        next[3] = (long)prev;
}

static void list_insert(long *hdr) {
    hdr[2] = (long)free_head;
    hdr[3] = 0;
    if (free_head != NULL)
        free_head[3] = (long)hdr;
    free_head = hdr;
}

/* 空きブロック hdr (大きさ size) から need バイト
 * 分を切り取って使用中にする。余りが小さければ
 * 丸ごと使う。戻り値は中身のアドレス */
static void *carve(long *hdr, long size, long need) {
    list_remove(hdr);
    if (size - need >= MIN_BLOCK) {
        long *rest;
        rest = blk_at(hdr, need);
        blk_set(hdr, need, FLAG_USED);
        blk_set(rest, size - need, 0);
        list_insert(rest);
    } else {
        blk_set(hdr, size, FLAG_USED);
    }
    return (void *)(hdr + 2);
}

/* 新しいチャンクを mmap で取り、空きとして
 * 並びへ入れる。need は最低限要るブロックの
 * 大きさ。成功したらそのブロックの見出し */
static long *grow_chunk(long need) {
    long len;
    char *base;
    long *sentinel;
    long *hdr;
    long *epi;
    len = CHUNK_BYTES;
    while (len - 32 < need)
        len = len + CHUNK_BYTES;
    base = mmap(NULL, len, 3, 34, -1, 0);
    if (base == (void *)-1)
        return NULL;
    /* 先頭と末尾に使用中の番人を置いて、
     * 合体の判定が領域の外を読まないようにする */
    sentinel = (long *)base;
    sentinel[0] = 16 | FLAG_USED;
    sentinel[1] = 16 | FLAG_USED;
    epi = (long *)(base + len - 16);
    epi[0] = 16 | FLAG_USED;
    epi[1] = 16 | FLAG_USED;
    hdr = (long *)(base + 16);
    blk_set(hdr, len - 32, 0);
    list_insert(hdr);
    return hdr;
}

void *malloc(size_t size) {
    long need;
    long *hdr;
    if (size >= MMAP_THRESHOLD) {
        long len;
        char *base;
        len = (size + 16 + 4095) & (-4096);
        base = mmap(NULL, len, 3, 34, -1, 0);
        if (base == (void *)-1) {
            errno = ENOMEM;
            return NULL;
        }
        hdr = (long *)base;
        hdr[0] = len | FLAG_USED | FLAG_MMAP;
        hdr[1] = 0;
        return (void *)(hdr + 2);
    }
    need = (size + 24 + 15) & (-16);
    if (need < MIN_BLOCK)
        need = MIN_BLOCK;
    hdr = free_head;
    while (hdr != NULL) {
        if (blk_size(hdr) >= need)
            return carve(hdr, blk_size(hdr), need);
        hdr = (long *)hdr[2];
    }
    hdr = grow_chunk(need);
    if (hdr == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    return carve(hdr, blk_size(hdr), need);
}

void free(void *ptr) {
    long *hdr;
    long size;
    long *next;
    long prev_foot;
    if (ptr == NULL)
        return;
    hdr = (long *)ptr - 2;
    if (hdr[0] & FLAG_MMAP) {
        munmap((void *)hdr, hdr[0] & SIZE_MASK);
        return;
    }
    size = blk_size(hdr);
    /* 後ろの空きと合体する */
    next = blk_at(hdr, size);
    if (!(next[0] & FLAG_USED)) {
        list_remove(next);
        size = size + blk_size(next);
    }
    /* 前の空きと合体する (前の末尾が直前にある) */
    prev_foot = hdr[-1];
    if (!(prev_foot & FLAG_USED)) {
        long *prev;
        prev = blk_at(hdr, -(prev_foot & SIZE_MASK));
        list_remove(prev);
        size = size + (prev_foot & SIZE_MASK);
        hdr = prev;
    }
    blk_set(hdr, size, 0);
    list_insert(hdr);
}

void *calloc(size_t nmemb, size_t size) {
    void *p;
    long total;
    if (nmemb != 0 && size > 1073741824 / nmemb) {
        errno = ENOMEM;
        return NULL;
    }
    total = nmemb * size;
    p = malloc(total);
    if (p != NULL)
        memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    long *hdr;
    long cur_size;
    long need;
    void *newp;
    long copy;
    if (ptr == NULL)
        return malloc(size);
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    hdr = (long *)ptr - 2;
    if (hdr[0] & FLAG_MMAP) {
        newp = malloc(size);
        if (newp == NULL)
            return NULL;
        copy = (hdr[0] & SIZE_MASK) - 16;
        if (copy > size)
            copy = size;
        memcpy(newp, ptr, copy);
        free(ptr);
        return newp;
    }
    cur_size = blk_size(hdr);
    need = (size + 24 + 15) & (-16);
    if (need < MIN_BLOCK)
        need = MIN_BLOCK;
    if (need <= cur_size) {
        /* 縮める。余りが十分あれば切り離して
         * 空きへ戻す (後ろとの合体は free に
         * 任せるため、一時ブロックを作る) */
        if (cur_size - need >= MIN_BLOCK) {
            long *rest;
            blk_set(hdr, need, FLAG_USED);
            rest = blk_at(hdr, need);
            blk_set(rest, cur_size - need, FLAG_USED);
            free((void *)(rest + 2));
        }
        return ptr;
    }
    /* 後ろの空きを取り込んで伸ばせるか */
    {
        long *next;
        next = blk_at(hdr, cur_size);
        if (!(next[0] & FLAG_USED) &&
            cur_size + blk_size(next) >= need) {
            long total;
            total = cur_size + blk_size(next);
            list_remove(next);
            if (total - need >= MIN_BLOCK) {
                long *rest;
                blk_set(hdr, need, FLAG_USED);
                rest = blk_at(hdr, need);
                blk_set(rest, total - need, 0);
                list_insert(rest);
            } else {
                blk_set(hdr, total, FLAG_USED);
            }
            return ptr;
        }
    }
    newp = malloc(size);
    if (newp == NULL)
        return NULL;
    copy = cur_size - 24;
    if (copy > size)
        copy = size;
    memcpy(newp, ptr, copy);
    free(ptr);
    return newp;
}
