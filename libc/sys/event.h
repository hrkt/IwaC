/* sys/event.h -- kqueue の互換ヘッダ (設計は doc/libc.md)
 *
 * KosabaOS に kqueue は無い。kqueue() が失敗を
 * 返す形にして、tail -f のような利用側が
 * sleep で回す旧来の経路へ落ちるようにする。
 */
#ifndef SYS_EVENT_H
#define SYS_EVENT_H

#define EVFILT_READ (-1)
#define EVFILT_VNODE (-4)
#define EV_ADD 0x0001
#define EV_ENABLE 0x0004
#define EV_CLEAR 0x0020
#define NOTE_DELETE 0x00000001
#define NOTE_RENAME 0x00000008

struct kevent {
    long ident;
    short filter;
    unsigned short flags;
    unsigned int fflags;
    long data;
    void *udata;
};

int kqueue(void);
int kevent(int kq, struct kevent *changelist, int nchanges,
           struct kevent *eventlist, int nevents, void *timeout);

#endif
