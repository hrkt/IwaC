# userland -- コマンド類

KosabaOS 上で動くコマンドの置き場。
examples/ には hello 系のサンプルだけを残し、
真面目に作るコマンドはここへ置く。

- own/ -- 自作コマンド (fgrep、kod、ktime、
  gzip / gunzip / zcat、diff、env / printenv。
  将来 kyacc もここ)
- ports/ -- 本物の移植 (OpenBSD 等。
  cat、wc、ls、od、小物、kill)

命名規則: ni 接頭辞は Nish 内蔵、k 接頭辞は
自作の別実装、素の名前は本物の移植。
移植は元ソースとの差分を最小限にし、
足りない分は libc / 言語側へ足す。
libc 自体は独自実装。
