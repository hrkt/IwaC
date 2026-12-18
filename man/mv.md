# mv(1)

## 名前

mv - ファイルを移動する

## 書式

```
mv [-fiv] source target
mv [-fiv] source ... directory
```

## 説明

source を target へ移動する。target が
ディレクトリなら、その中へ同じ名前で移す。
-i は上書き前に聞く、-f は聞かずに上書き
する、-v は移動したものを表示する。

通常ファイルは libc の rename (コピー +
unlink) で移る。ディレクトリは内蔵の
cp + rm で移すので、移動の途中では
コピー先と元が両方存在する。

## 準拠

POSIX の mv に準拠する形で、OpenBSD の
本体を移植したもの。割り切り:

- rename がコピー+unlink なので、移動は
  原子的ではない。時刻と所有者は写らない
- シンボリックリンクは OS に無い
