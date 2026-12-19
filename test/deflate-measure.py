#!/usr/bin/env python3
"""deflate-measure.py -- 圧縮率と速度の物差し

核 (libc/deflate.c) をホストの C コンパイラで
組み、入力の種類ごとに元サイズ、圧縮後サイズ、
圧縮率、所要時間を出す。チューニングの前後で
同じ題材を測り直すための道具で、合否判定は
しない。ホスト gzip の数字はブラックボックスの
比較として並べる。

題材の固定方法 (自給の形):
- 合成入力は種を固定した生成で再現する。
- ソース一式は、指定コミットの git archive
  (tar 形式) をそのまま入力にする。コミットを
  指定すれば同じ入力が再生成できる。
- バイナリは --binary label=path で渡す。
  iwac 本体はそのコミットで ./build.sh した
  ./iwac、KosabaOS はそのコミットでビルドした
  カーネル ELF や rootfs イメージを渡す。
  大きなバイナリ自体はリポジトリに置かない。

使い方:
  python3 test/deflate-measure.py \\
    --iwac-commit <commit> \\
    --kosaba-repo ~/workspace/kosaba-os/os \\
    --kosaba-commit <commit> \\
    --binary iwac=./iwac \\
    --binary kosaba-kernel=<path>
"""
import argparse
import gzip
import os
import random
import subprocess
import sys
import tempfile
import time

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include "deflate.h"
static struct deflate_deflate_work work;
static struct gzip_deflate st;
int main(int argc, char **argv) {
    static unsigned char in[65536];
    static unsigned char out[65536];
    gzip_deflate_init(&st, &work, 0, NULL,
                      argc > 1 ? atoi(argv[1]) : 0);
    for (;;) {
        size_t n = fread(in, 1, sizeof(in), stdin);
        int finish = feof(stdin) != 0;
        size_t pos = 0;
        if (n == 0 && !finish) return 3;
        for (;;) {
            size_t used, produced;
            int r = gzip_deflate(&st, in + pos, n - pos,
                                 finish, &used, out,
                                 sizeof(out), &produced);
            if (produced > 0)
                fwrite(out, 1, produced, stdout);
            pos += used;
            if (r == DEFLATE_STREAM_END) return 0;
            if (r < 0) return 1;
            if (r == DEFLATE_NEED_INPUT) break;
        }
        if (finish) return 2;
    }
}
"""


def build(tmp, root):
    inc = os.path.join(tmp, "include")
    os.mkdir(inc)
    with open(os.path.join(root, "libc", "deflate.h"),
              "rb") as f:
        header = f.read()
    with open(os.path.join(inc, "deflate.h"), "wb") as f:
        f.write(header)
    src = os.path.join(tmp, "measure-harness.c")
    with open(src, "w") as f:
        f.write(HARNESS)
    exe = os.path.join(tmp, "measure-harness")
    cc = os.environ.get("CC", "cc")
    subprocess.run(
        [cc, "-std=c11", "-Wall", "-Wextra", "-O2",
         "-I", inc, "-o", exe, src,
         os.path.join(root, "libc", "deflate.c")],
        check=True)
    return exe


def git_archive(repo, commit):
    return subprocess.run(
        ["git", "-C", repo, "archive",
         "--format=tar", commit],
        capture_output=True, check=True).stdout


def git_head(repo):
    return subprocess.run(
        ["git", "-C", repo, "rev-parse", "--short",
         "HEAD"], capture_output=True,
        check=True).stdout.decode().strip()


def inputs(args, root):
    rng = random.Random(20261220)
    doc = open(os.path.join(
        root, "doc", "compression-design.md"),
        "rb").read()
    cases = [
        ("empty", b""),
        ("text-repeat", b"hello hello hello\n" * 10000),
        ("doc-x20", doc * 20),
        ("random-200k", rng.randbytes(200000)),
        ("zeros-1m", b"\x00" * 1000000),
    ]
    if args.iwac_commit:
        cases.append((
            f"iwac-source@{args.iwac_commit}",
            git_archive(args.iwac_repo,
                        args.iwac_commit)))
    if args.kosaba_commit:
        cases.append((
            f"kosaba-source@{args.kosaba_commit}",
            git_archive(args.kosaba_repo,
                        args.kosaba_commit)))
    for spec in args.binary or []:
        label, path = spec.split("=", 1)
        with open(os.path.expanduser(path), "rb") as f:
            cases.append((label, f.read()))
    return cases


def measure(exe, data, max_chain):
    best = None
    out = b""
    for _ in range(3):
        start = time.perf_counter()
        p = subprocess.run(
            [exe, str(max_chain)], input=data,
            capture_output=True, check=True)
        elapsed = time.perf_counter() - start
        out = p.stdout
        if best is None or elapsed < best:
            best = elapsed
    if gzip.decompress(out) != data:
        raise SystemExit("roundtrip mismatch")
    return len(out), best


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--iwac-repo",
                        default=os.path.dirname(
                            os.path.dirname(
                                os.path.abspath(__file__))))
    parser.add_argument("--iwac-commit", default="")
    parser.add_argument("--kosaba-repo", default="")
    parser.add_argument("--kosaba-commit", default="")
    parser.add_argument("--binary", action="append")
    parser.add_argument("--max-chain", type=int,
                        default=0)
    args = parser.parse_args()
    root = os.path.dirname(os.path.dirname(
        os.path.abspath(__file__)))
    print(f"iwac repo HEAD: {git_head(args.iwac_repo)}")
    if args.kosaba_repo:
        print("kosaba repo HEAD: "
              f"{git_head(args.kosaba_repo)}")
    print(f"max_chain: {args.max_chain or 'default'}")
    print("| input | original | own | ratio | "
          "own ms | host gzip -6 | ratio |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    with tempfile.TemporaryDirectory() as tmp:
        exe = build(tmp, root)
        for label, data in inputs(args, root):
            own, elapsed = measure(
                exe, data, args.max_chain)
            host = len(gzip.compress(
                data, compresslevel=6, mtime=0))
            ratio = own / len(data) if data else 0
            hratio = host / len(data) if data else 0
            print(f"| {label} | {len(data)} | {own} | "
                  f"{ratio:.3f} | {elapsed * 1000:.1f} | "
                  f"{host} | {hratio:.3f} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
