# queue - BSD のリストマクロ

## Synopsis

```c
#include <sys/queue.h>

CIRCLEQ_HEAD(name, type)
CIRCLEQ_ENTRY(type)
CIRCLEQ_INIT(head)
CIRCLEQ_FIRST(head)
CIRCLEQ_LAST(head)
CIRCLEQ_NEXT(elm, field)
CIRCLEQ_PREV(elm, field)
CIRCLEQ_EMPTY(head)
CIRCLEQ_FOREACH(var, head, field)
CIRCLEQ_INSERT_HEAD(head, elm, field)
CIRCLEQ_INSERT_TAIL(head, elm, field)
CIRCLEQ_INSERT_AFTER(head, listelm, elm, field)
CIRCLEQ_INSERT_BEFORE(head, listelm, elm, field)
CIRCLEQ_REMOVE(head, elm, field)
```

## Description

CIRCLEQ は head 自体を番兵の要素として使う
循環二重リストである。要素の構造体に
`CIRCLEQ_ENTRY(type) field;` と書き、head は
`CIRCLEQ_HEAD(name, type) head;` と書く。
空のときは first / last の両方が head 自身を
指し、要素の next / prev は端で head を指す。
CIRCLEQ_FOREACH は head に戻るまで辿る。

挿入と削除のマクロは文として使う
(do { ... } while (0) の形)。引数は複数回
評価されることがあるので、副作用のある式は
渡さない。

SLIST は tee が使う簡略形で、head も entry も
`struct type *` そのものである
(SLIST_HEAD / SLIST_ENTRY / SLIST_INIT /
SLIST_INSERT_HEAD / SLIST_FOREACH)。

## POSIX 準拠と割り切り

queue.h は POSIX ではなく BSD の仕様
(queue(3)) に合わせている。CIRCLEQ は本来の
形だが、LIST / TAILQ / STAILQ はまだ無い。
SLIST は本来の形 (head 構造体と slh_first)
ではなく簡略形で、BSD のソースをそのまま
持ってくると合わないことがある。
