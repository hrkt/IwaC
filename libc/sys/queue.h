/* sys/queue.h -- BSD のリストマクロ (設計は doc/libc.md)
 *
 * SLIST は tee が使う簡略形 (head も entry も
 * struct type * そのもの)。CIRCLEQ は BSD の
 * 本来の形で、Berkeley DB 1.85 の mpool が
 * CIRCLEQ_ENTRY(_bkt) hq; の形で使うために
 * 足した (匿名構造体メンバを受ける iwac 側の
 * 対応と対)。マクロの意味は BSD の queue(3) の
 * 仕様どおりで、実装は自前。LIST / TAILQ /
 * STAILQ はまだ無い。
 *
 * CIRCLEQ は head 自体を番兵の要素として使う
 * 循環二重リストで、空のときは first / last の
 * 両方が head 自身を指す。要素の entry の
 * cqe_next / cqe_prev は、端では head を指す。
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

#define CIRCLEQ_HEAD(name, type) \
    struct name { \
        struct type *cqh_first; \
        struct type *cqh_last; \
    }
#define CIRCLEQ_ENTRY(type) \
    struct { \
        struct type *cqe_next; \
        struct type *cqe_prev; \
    }
#define CIRCLEQ_INIT(head) do { \
    (head)->cqh_first = (void *)(head); \
    (head)->cqh_last = (void *)(head); \
} while (0)
#define CIRCLEQ_FIRST(head) ((head)->cqh_first)
#define CIRCLEQ_LAST(head) ((head)->cqh_last)
#define CIRCLEQ_NEXT(elm, field) ((elm)->field.cqe_next)
#define CIRCLEQ_PREV(elm, field) ((elm)->field.cqe_prev)
#define CIRCLEQ_EMPTY(head) \
    ((head)->cqh_first == (void *)(head))
#define CIRCLEQ_FOREACH(var, head, field) \
    for (var = CIRCLEQ_FIRST(head); \
         (var) != (void *)(head); \
         var = CIRCLEQ_NEXT(var, field))
#define CIRCLEQ_INSERT_HEAD(head, elm, field) do { \
    (elm)->field.cqe_next = (head)->cqh_first; \
    (elm)->field.cqe_prev = (void *)(head); \
    if ((head)->cqh_last == (void *)(head)) \
        (head)->cqh_last = (elm); \
    else \
        (head)->cqh_first->field.cqe_prev = (elm); \
    (head)->cqh_first = (elm); \
} while (0)
#define CIRCLEQ_INSERT_TAIL(head, elm, field) do { \
    (elm)->field.cqe_next = (void *)(head); \
    (elm)->field.cqe_prev = (head)->cqh_last; \
    if ((head)->cqh_first == (void *)(head)) \
        (head)->cqh_first = (elm); \
    else \
        (head)->cqh_last->field.cqe_next = (elm); \
    (head)->cqh_last = (elm); \
} while (0)
#define CIRCLEQ_INSERT_AFTER(head, listelm, elm, field) do { \
    (elm)->field.cqe_next = (listelm)->field.cqe_next; \
    (elm)->field.cqe_prev = (listelm); \
    if ((listelm)->field.cqe_next == (void *)(head)) \
        (head)->cqh_last = (elm); \
    else \
        (listelm)->field.cqe_next->field.cqe_prev = (elm); \
    (listelm)->field.cqe_next = (elm); \
} while (0)
#define CIRCLEQ_INSERT_BEFORE(head, listelm, elm, field) do { \
    (elm)->field.cqe_prev = (listelm)->field.cqe_prev; \
    (elm)->field.cqe_next = (listelm); \
    if ((listelm)->field.cqe_prev == (void *)(head)) \
        (head)->cqh_first = (elm); \
    else \
        (listelm)->field.cqe_prev->field.cqe_next = (elm); \
    (listelm)->field.cqe_prev = (elm); \
} while (0)
#define CIRCLEQ_REMOVE(head, elm, field) do { \
    if ((elm)->field.cqe_next == (void *)(head)) \
        (head)->cqh_last = (elm)->field.cqe_prev; \
    else \
        (elm)->field.cqe_next->field.cqe_prev = \
            (elm)->field.cqe_prev; \
    if ((elm)->field.cqe_prev == (void *)(head)) \
        (head)->cqh_first = (elm)->field.cqe_next; \
    else \
        (elm)->field.cqe_prev->field.cqe_next = \
            (elm)->field.cqe_next; \
} while (0)

#endif
