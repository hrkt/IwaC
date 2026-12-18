// hello-libc.c -- libc を使った Hello World
//
// 入門 C 言語の形そのまま。printf は libc
// (設計は doc/libc.md) が受け持つ。
//
// 使い方 (KosabaOS 用 ELF):
//   iwac -I libc examples/hello-libc.c \
//        libc/stdio.c libc/fmt_float.c libc/string.c libc/malloc.c libc/kosaba_io.c > hello.elf
// できた hello.elf を KosabaOS で run すると
// コンソールに Hello, World! と出る。

#include <stdio.h>

int main(void) {
    printf("Hello, World!\n");
    return 0;
}
