/* sys/queue.h -- BSD のリストマクロ (設計は doc/libc.md)
 *
 * tee が使う SLIST だけ。マクロは元の BSD の形に
 * 寄せる。
 */
#ifndef SYS_QUEUE_H
#define SYS_QUEUE_H

#define SLIST_HEAD(name, type) struct type *
#define SLIST_ENTRY(type) struct type *
#define SLIST_INIT(head) ((head)[0] = 0)
#define SLIST_INSERT_HEAD(head, elm, field) \
    (elm)->field = (head)[0]; (head)[0] = (elm)
#define SLIST_FOREACH(var, head, field) \
    for ((var) = (head)[0]; (var); \
         (var) = (var)->field)

#endif
