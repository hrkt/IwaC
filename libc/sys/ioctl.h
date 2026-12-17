/* sys/ioctl.h -- 端末制御の互換ヘッダ
 * (設計は doc/libc.md)
 *
 * ls が端末幅を聞く形だけ置く。ioctl 自体は
 * まだ無く、常に -1 を返す (端末幅は既定値)。
 * 制御は専用 syscall、という /dev 設計の
 * 中間系の方針は変えない。
 */
#ifndef SYS_IOCTL_H
#define SYS_IOCTL_H

#define TIOCGWINSZ 0x5413

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

int ioctl(int fd, unsigned long request, ...);

#endif
