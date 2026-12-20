# od -- OpenBSD od (hexdump) の移植

OpenBSD の usr.bin/hexdump を元の形のまま
持ってきたもの。od は hexdump と同じ
プログラムで、argv[0] が od で終わるときに
od の書式 (oldsyntax) で動く。
ライセンスは各ファイル冒頭の BSD ライセンス
のまま。

自前実装の方は userland/own/kod/ に kod として
残してある。

## ビルド

```
./iwac -I libc -I userland/ports/od \
  userland/ports/od/hexdump.c userland/ports/od/conv.c \
  userland/ports/od/display.c userland/ports/od/hexsyntax.c \
  userland/ports/od/odsyntax.c userland/ports/od/parse.c \
  libc/stdio.c libc/fmt_float.c libc/string.c libc/stdlib.c \
  libc/ctype.c libc/errno.c libc/err.c \
  libc/getopt.c libc/locale.c libc/stat.c \
  libc/malloc.c libc/strdup.c libc/getline.c \
  libc/kosaba_io.c > od.elf
```

od として使うときは、実行時の argv[0] が
od で終わる名前で起動する (od.elf のままでも
末尾が od ではないので hexdump 書式になる。
od という名前で置くこと)。

## 元ソースとの差分

言語制限の回避のみ:

- hexdump.h に sys/types.h と stdint.h の
  include を追加 (u_int / off_t / int64_t)
- (void) キャスト文を外した (43 か所)
- char const * を const char * に (conv.c)
- ポインタ配列の初期化子が無いので、
  conv.c の制御文字名は 3 文字固定の文字列を
  並べた 1 本に、odsyntax.c の -t 形式表は
  関数 odfmt() で返す形に
- *pr->cchar への書き込み等、メンバ経由の
  書き込みが書けない所は小さい関数を経由
  (conv.c の setcchar、display.c の setchar、
  odsyntax.c の setfmtchar)
- float が無いので display.c の f4 は double
  (libc printf の %f も未対応なので、浮動
  小数点形式の表示は割り切り)
- 複合代入を式の中で使う形を分けた
  (display.c の need -= n)
- *argvp += optind を *argvp = *argvp + optind に
- 大きさ無しの配列初期化子に大きさを明記
  (odsyntax.c の empty / padding)
- 関数内 enum をファイル範囲へ (parse.c)

不足分は libc 側へ足した (strrchr、strdup /
strndup、asprintf / vasprintf、fgetln、
setvbuf、fseeko / ftello、BSD 型名)。
libc 0.3.0。

## 版選択の記録

対象は usr.bin/hexdump 一式 (2014〜2022 の各 rev)
。選んだ理由の明示的な記録は無い (推測: 自作 kod の対として当時取得した版)
。float と printf %f の不足による割り切りは、printf 浮動小数点の実装で解消済み。
方針と棚卸しは doc/ports.md。
