# endian(3)

## 名前

endian - バイト順の名前

## 書式

```c
#include <machine/endian.h>
/* または */
#include <endian.h>
```

sys/param.h と sys/types.h からも見える。

## 説明

LITTLE_ENDIAN (1234)、BIG_ENDIAN (4321)、
PDP_ENDIAN (3412)、BYTE_ORDER を定義する
(BSD の形。POSIX には無い)。対象は RISC-V で
KosabaOS が動く構成はリトルエンディアン
固定なので、BYTE_ORDER は LITTLE_ENDIAN。

値はファイル形式に書かれる値と比べるための
名前で、Berkeley DB 1.85 の lorder
(データベースのバイト順) がこの値を持つ。

あわせて sys/param.h に MAXPATHLEN (1024、
limits.h の PATH_MAX と同じ。末尾の NUL を
含む長さ) がある。errno.h には EFTYPE
(79、OpenBSD の並び。ファイル形式が
合わない) がある。どちらも BSD 拡張で、
Berkeley DB 1.85 が使う。

## 準拠

BSD の形。POSIX には無い。
