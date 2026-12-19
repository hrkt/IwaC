#!/usr/bin/env python3
"""deflate-host.py -- 核とホスト gzip の相互運用テスト

主成果物である核 (libc/deflate.c) をホストの C
コンパイラで組み、ホスト gzip が作った入力を
伸長して一致を見る (D0-33 / D0-34)。ホスト
gzip はブラックボックスの相手としてだけ使う。
逆向き (自作圧縮) は段1なので対象外。

使い方: python3 test/deflate-host.py
"""
import gzip
import io
import os
import random
import subprocess
import sys
import tempfile

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include "deflate.h"
static unsigned char window[DEFLATE_WINDOW_SIZE];
static struct gzip_inflate st;
int main(int argc, char **argv) {
    static unsigned char in[65536];
    static unsigned char out[65536];
    size_t in_chunk = argc > 1 ? (size_t)atoi(argv[1]) : sizeof(in);
    size_t out_chunk = argc > 2 ? (size_t)atoi(argv[2]) : sizeof(out);
    if (in_chunk == 0 || in_chunk > sizeof(in)) in_chunk = sizeof(in);
    if (out_chunk == 0 || out_chunk > sizeof(out)) out_chunk = sizeof(out);
    gzip_inflate_init(&st, window);
    for (;;) {
        size_t n = fread(in, 1, in_chunk, stdin);
        int finish = feof(stdin) != 0;
        size_t pos = 0;
        if (n == 0 && !finish) return 3;
        for (;;) {
            size_t used, produced;
            int r = gzip_inflate(&st, in + pos, n - pos, finish,
                                 &used, out, out_chunk, &produced);
            if (produced > 0) fwrite(out, 1, produced, stdout);
            pos += used;
            if (r == DEFLATE_STREAM_END) return 0;
            if (r < 0) return 1;
            if (r == DEFLATE_NEED_INPUT) break;
        }
        if (finish) return 2;
    }
}
"""


def build(tmp):
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    inc = os.path.join(tmp, "include")
    os.mkdir(inc)
    with open(os.path.join(root, "libc", "deflate.h"), "rb") as f:
        header = f.read()
    with open(os.path.join(inc, "deflate.h"), "wb") as f:
        f.write(header)
    harness = os.path.join(tmp, "harness.c")
    with open(harness, "w") as f:
        f.write(HARNESS)
    exe = os.path.join(tmp, "harness")
    cc = os.environ.get("CC", "cc")
    subprocess.run(
        [cc, "-std=c11", "-Wall", "-Wextra", "-O2",
         "-I", inc, "-o", exe, harness,
         os.path.join(root, "libc", "deflate.c")],
        check=True)
    # 核単体テストもホストで回す
    test_exe = os.path.join(tmp, "deflate-test")
    subprocess.run(
        [cc, "-std=c11", "-Wall", "-Wextra", "-O2",
         "-I", inc, "-o", test_exe,
         os.path.join(root, "test", "deflate-test.c"),
         os.path.join(root, "libc", "deflate.c")],
        check=True)
    return exe, test_exe


def run(exe, data, in_chunk=0, out_chunk=0):
    return subprocess.run(
        [exe, str(in_chunk), str(out_chunk)],
        input=data, capture_output=True)


def main():
    random.seed(20261219)
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    with open(os.path.join(root, "doc", "compression-design.md"),
              "rb") as f:
        doc = f.read()
    cases = [
        ("empty", b""),
        ("one", b"a"),
        ("all-bytes", bytes(range(256))),
        ("text", b"hello hello hello\n" * 100),
        ("repeated", b"abc" * 40000),
        ("random", random.randbytes(200000)),
        ("large", doc * 20),
        ("window", bytes(i % 251 for i in range(100000))),
    ]
    checks = 0
    fails = 0

    def expect(cond, label):
        nonlocal checks, fails
        checks += 1
        if not cond:
            fails += 1
            print("FAIL", label)

    with tempfile.TemporaryDirectory() as tmp:
        exe, test_exe = build(tmp)
        p = subprocess.run([test_exe], capture_output=True)
        expect(p.returncode == 0 and b"ALL OK" in p.stdout,
               "core unit test on host")
        print(p.stdout.decode().strip())

        # D0-33 / D0-34: 圧縮レベル違い、大きな入力、
        # 乱数寄りデータ。gzip コマンドでも作る。
        for name, data in cases:
            for level in (0, 1, 6, 9):
                gz = gzip.compress(data, compresslevel=level,
                                   mtime=0)
                p = run(exe, gz)
                expect(p.returncode == 0 and p.stdout == data,
                       f"D0-33 {name} level {level}")
        for level in (1, 6, 9):
            data = cases[4][1]
            gz = subprocess.run(
                ["gzip", f"-{level}", "-c"], input=data,
                capture_output=True, check=True).stdout
            p = run(exe, gz)
            expect(p.returncode == 0 and p.stdout == data,
                   f"D0-33 gzip command level {level}")

        # 名前付きヘッダ (FNAME)
        buf = io.BytesIO()
        with gzip.GzipFile(filename="name.txt", mode="wb",
                           fileobj=buf, mtime=0) as f:
            f.write(b"named\n")
        p = run(exe, buf.getvalue())
        expect(p.returncode == 0 and p.stdout == b"named\n",
               "D0-27 filename")

        # 複数メンバー連結
        gz = (gzip.compress(b"one\n", mtime=0) +
              gzip.compress(b"", mtime=0) +
              gzip.compress(b"two\n", mtime=0))
        p = run(exe, gz)
        expect(p.returncode == 0 and p.stdout == b"one\ntwo\n",
               "D0-31 multi-member")

        # 小さい入出力単位 (パイプ相当)
        data = cases[3][1]
        gz = gzip.compress(data, compresslevel=9, mtime=0)
        p = run(exe, gz, in_chunk=1, out_chunk=1)
        expect(p.returncode == 0 and p.stdout == data,
               "D0-36 byte by byte")
        p = run(exe, gz, in_chunk=7, out_chunk=13)
        expect(p.returncode == 0 and p.stdout == data,
               "D0-36 small chunks")

        # 壊れた入力はエラーになる
        good = gzip.compress(b"hello\n" * 100, mtime=0)
        bad_crc = good[:-8] + bytes([good[-8] ^ 1]) + good[-7:]
        expect(run(exe, bad_crc).returncode != 0, "D0-30 crc")
        expect(run(exe, good + b"x").returncode != 0,
               "D0-32 trailing")
        expect(run(exe, good[:len(good) // 2]).returncode != 0,
               "D0-26 truncated")
        expect(run(exe, b"not gzip").returncode != 0,
               "D0-29 magic")

    if fails:
        print(f"{fails} FAILS of {checks} checks")
        return 1
    print(f"ALL OK {checks} checks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
