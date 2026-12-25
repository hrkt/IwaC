/* errno.h -- エラー番号 (設計は doc/libc.md)
 *
 * OS のシステムコールは失敗を -1 で返すだけで
 * 理由を分けないので、libc の受け口
 * (kosaba_io.c) が呼び出しの種類から大まかに
 * 割り当てる。warn の表示に使うのが主な用途。
 */
#ifndef ERRNO_H
#define ERRNO_H

#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34
#define ESPIPE 29
#define ENOSYS 78
#define EXDEV 18
#define ENOTEMPTY 39
#define ELOOP 40
#define ENAMETOOLONG 36
#define EOPNOTSUPP 95
#define EILSEQ 84
/* ファイル形式が合わない (BSD 拡張、値は
 * OpenBSD の並び)。Berkeley DB 1.85 が
 * ヘッダの検証失敗に使う (2026-12-25) */
#define EFTYPE 79

/* extern ではなく仮定義で宣言する (iwac は
 * extern 宣言と定義が同じ TU にあると未代入
 * 扱いになる。仮定義は合併される) */
int errno;

char *strerror(int errnum);

#endif
