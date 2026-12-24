# chmod(1)

## 名前

chmod - ファイルのモードを変える

## 書式

```
chmod [-h] [-R [-H | -L | -P]] mode file ...
```

## 説明

file のモードを mode に変える。mode は
8進数か、[ugoa][+-=][rwxXst] をカンマで
つないだ形を受ける。-R でディレクトリの
中も辿る。

実行ビットを立てるのはこのコマンドの
役目で、`chmod +x file` の形が使える。

## 割り切り

同じ本体が argv[0] で chown / chgrp /
chflags にもなるが、所有者とファイル
フラグの実体が KosabaOS に無いので、
それらの名前で起動するとエラーになる。
シンボリックリンクが無いので -h / -H /
-L / -P の区別は効かない。

## 準拠

POSIX の chmod に準拠する形で、OpenBSD の
本体を移植したもの。
