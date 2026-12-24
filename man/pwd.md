# pwd(1)

## 名前

pwd - 現在のディレクトリを出す

## 書式

```
pwd [-LP]
```

## 説明

現在のディレクトリの絶対パスを出す。
-L は $PWD が正しければそれを使い、
-P (既定) は getcwd の実体を出す。

libc の getcwd は buf に NULL を渡すと
malloc して返す形も受ける (呼び出し側が
free する)。

## 準拠

POSIX の pwd に準拠する形で、OpenBSD の
本体を移植したもの。
