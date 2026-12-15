/* stat.c -- 種類判定 (sys/stat.h)
 *
 * 本来は関数マクロだが、iwac はまだ関数マクロを
 * 読めないので、同じ名前の関数として用意する。
 * fstat / stat / lstat の実体は kosaba_io.c
 * (システムコール 64 / 65 の受け口)。
 */
#include <sys/stat.h>

int S_ISREG(int m) {
    return (m & S_IFMT) == S_IFREG;
}

int S_ISDIR(int m) {
    return (m & S_IFMT) == S_IFDIR;
}

int S_ISCHR(int m) {
    return (m & S_IFMT) == S_IFCHR;
}
