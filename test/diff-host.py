#!/usr/bin/env python3
"""diff-host.py -- diff コマンドとホスト diff の相互運用

自作 diff (userland/own/diff/diff.c + 核
libc/diffseq.c) をホストの C コンパイラで組み、
ホスト diff をブラックボックスの相手にする。
出力の完全一致は求めない。確認の本筋は
(1) 終了ステータスが合う、(2) 自作の unified
出力を適用すると相手ファイルに一致する、
(3) 変更行数がホスト diff と同じ (最小) こと。
ケース ID は doc/diff-inventory.md の DC-01
から DC-12 に対応する。

使い方: python3 test/diff-host.py
"""
import os
import random
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(
    os.path.abspath(__file__)))
checks = 0
fails = 0


def check(cond, cid, detail=""):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print("FAIL %s %s" % (cid, detail))


def build(tmp):
    for src, dst in [
            ("userland/own/diff/diff.c", "diff.c"),
            ("libc/diffseq.c", "diffseq.c"),
            ("libc/diffseq.h", "diffseq.h")]:
        with open(os.path.join(ROOT, src)) as f:
            text = f.read()
        text = text.replace("#include <diffseq.h>",
            '#include "diffseq.h"')
        with open(os.path.join(tmp, dst), "w") as f:
            f.write(text)
    exe = os.path.join(tmp, "mydiff")
    subprocess.run(
        ["gcc", "-std=c11",
         "-D_POSIX_C_SOURCE=200809L", "-O2",
         "-Wall", "-Wextra", "-o", exe,
         os.path.join(tmp, "diff.c"),
         os.path.join(tmp, "diffseq.c")],
        check=True)
    return exe


def run(exe, args, inp=None, cwd=None):
    p = subprocess.run([exe] + args, input=inp,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, cwd=cwd)
    return p.returncode, p.stdout, p.stderr


def split_keepends(data):
    lines = []
    start = 0
    for i, byte in enumerate(data):
        if byte == 10:
            lines.append(data[start:i + 1])
            start = i + 1
    if start < len(data):
        lines.append(data[start:])
    return lines


def apply_unified(a_data, diff_out):
    """unified 出力を a に適用して結果を返す。
    形式が壊れていれば None。"""
    a_lines = split_keepends(a_data)
    out = []
    ai = 0
    last_tag = None
    lines = split_keepends(diff_out)
    i = 0
    if not lines:
        return a_data
    if not lines[0].startswith(b"--- "):
        return None
    i = 2  # --- と +++ を飛ばす
    while i < len(lines):
        line = lines[i]
        i += 1
        if line.startswith(b"@@ "):
            # @@ -a,b +c,d @@ から a の開始位置を取る
            try:
                head = line.split(b"@@")[1].strip()
                apart = head.split()[0][1:]
                astart = int(apart.split(b",")[0])
                alen = int(apart.split(b",")[1]) \
                    if b"," in apart else 1
            except Exception:
                return None
            target = astart - 1 if alen > 0 else astart
            if target < ai:
                return None
            while ai < target:
                out.append(a_lines[ai])
                ai += 1
            continue
        if line.startswith(b"\\ "):
            # 印は直前の行への注記。削除行への印は
            # 出力側に効かない
            if last_tag in (b" ", b"+") and out and \
                    out[-1].endswith(b"\n"):
                out[-1] = out[-1][:-1]
            continue
        if not line:
            return None
        tag = line[:1]
        last_tag = tag
        body = line[1:]
        if tag == b" ":
            if ai >= len(a_lines) or \
                    a_lines[ai] != body:
                # 末尾改行なしの行は印の行が続く
                if ai >= len(a_lines) or \
                        a_lines[ai] + b"\n" != body:
                    return None
            out.append(body)
            ai += 1
        elif tag == b"-":
            if ai >= len(a_lines):
                return None
            ai += 1
        elif tag == b"+":
            out.append(body)
        else:
            return None
    while ai < len(a_lines):
        out.append(a_lines[ai])
        ai += 1
    return b"".join(out)


def changed_lines(diff_out):
    n = 0
    for line in split_keepends(diff_out):
        if line[:1] in (b"+", b"-") and \
                not line.startswith(b"+++ ") and \
                not line.startswith(b"--- "):
            n += 1
    return n


def compare_pair(exe, tmp, a_data, b_data, cid):
    """自作とホストで終了ステータス・適用結果・
    変更行数を比べる。"""
    pa = os.path.join(tmp, "a.txt")
    pb = os.path.join(tmp, "b.txt")
    with open(pa, "wb") as f:
        f.write(a_data)
    with open(pb, "wb") as f:
        f.write(b_data)
    rc, out, _ = run(exe, ["-u", pa, pb])
    hrc, hout, _ = run("diff", ["--minimal", "-u", pa, pb])
    check(rc == hrc, cid,
        "exit %d != host %d" % (rc, hrc))
    if rc == 0:
        check(out == b"", cid, "same but output")
        return
    check(apply_unified(a_data, out) == b_data, cid,
        "apply mismatch")
    check(changed_lines(out) == changed_lines(hout),
        cid, "changed %d != host %d" %
        (changed_lines(out), changed_lines(hout)))
    # normal 形式でも終了ステータスが合うこと
    rc2, _, _ = run(exe, [pa, pb])
    check(rc2 == hrc, cid, "normal exit")


def main():
    tmp = tempfile.mkdtemp(prefix="diff-host-")
    try:
        exe = build(tmp)
        # DC-01: 基本の差分と同一
        compare_pair(exe, tmp, b"a\nb\nc\nd\ne\n",
            b"a\nx\nc\nd\nf\n", "DC-01")
        compare_pair(exe, tmp, b"same\n", b"same\n",
            "DC-01")
        compare_pair(exe, tmp, b"", b"", "DC-01")
        compare_pair(exe, tmp, b"", b"x\ny\n", "DC-01")
        compare_pair(exe, tmp, b"x\ny\n", b"", "DC-01")
        # DC-02: 末尾改行なし
        compare_pair(exe, tmp, b"a\nb\n", b"a\nb",
            "DC-02")
        compare_pair(exe, tmp, b"a\nb", b"a\nc",
            "DC-02")
        compare_pair(exe, tmp, b"a\nb", b"a\nb\n",
            "DC-02")
        # DC-03: 繰り返し行
        compare_pair(exe, tmp, b"x\n" * 50,
            b"x\n" * 49 + b"y\n", "DC-03")
        compare_pair(exe, tmp,
            b"a\nb\na\nb\na\nb\n",
            b"b\na\nb\na\nb\na\n", "DC-03")
        # DC-04: 合成乱数 (固定シード)
        rng = random.Random(20261220)
        for _ in range(60):
            alpha = ["l%d\n" % i
                     for i in range(rng.choice(
                         [2, 5, 20]))]
            a = [rng.choice(alpha)
                 for _ in range(rng.randrange(0, 60))]
            b = list(a)
            for _ in range(rng.randrange(0, 10)):
                op = rng.randrange(3)
                if op == 0 and b:
                    b.pop(rng.randrange(len(b)))
                elif op == 1:
                    b.insert(rng.randrange(len(b) + 1),
                        rng.choice(alpha))
                elif b:
                    b[rng.randrange(len(b))] = \
                        rng.choice(alpha)
            compare_pair(exe, tmp,
                "".join(a).encode(),
                "".join(b).encode(), "DC-04")
        # DC-05: 自給の題材 (自分たちのソース)
        with open(os.path.join(
                ROOT, "doc/diff-inventory.md"),
                "rb") as f:
            src = f.read()
        lines = split_keepends(src)
        mod = lines[:50] + [b"inserted line\n"] + \
            lines[60:120] + lines[130:]
        compare_pair(exe, tmp, src, b"".join(mod),
            "DC-05")
        with open(os.path.join(ROOT, "libc/deflate.c"),
                "rb") as f:
            other = f.read()
        with open(os.path.join(ROOT, "libc/diffseq.c"),
                "rb") as f:
            mine = f.read()
        compare_pair(exe, tmp, other, mine, "DC-05")
        # DC-06: 大きな入力 (1万行、散らばった変更)
        big_a = b"".join(b"line %d\n" % i
                          for i in range(10000))
        blines = split_keepends(big_a)
        for i in range(0, 10000, 100):
            blines[i] = b"changed %d\n" % i
        compare_pair(exe, tmp, big_a,
            b"".join(blines), "DC-06")

        pa = os.path.join(tmp, "a.txt")
        pb = os.path.join(tmp, "b.txt")
        with open(pa, "wb") as f:
            f.write(b"a\nb\nc\n")
        with open(pb, "wb") as f:
            f.write(b"a\nx\nc\n")
        # DC-07: normal 形式の形
        rc, out, _ = run(exe, [pa, pb])
        check(rc == 1 and out ==
            b"2c2\n< b\n---\n> x\n", "DC-07",
            repr(out))
        # DC-08: -q と -L
        rc, out, _ = run(exe, ["-q", pa, pb])
        check(rc == 1 and b"differ" in out, "DC-08")
        rc, out, _ = run(exe, ["-q", pa, pa])
        check(rc == 0 and out == b"", "DC-08")
        rc, out, _ = run(exe,
            ["-u", "-L", "old", "-L", "new", pa, pb])
        check(out.startswith(b"--- old\n+++ new\n"),
            "DC-08", repr(out[:30]))
        # DC-09: -U0 と文脈の結合
        rc, out, _ = run(exe, ["-U0", pa, pb])
        check(b"@@ -2 +2 @@" in out, "DC-09",
            repr(out))
        check(b"\n a\n" not in out, "DC-09")
        # DC-10: バイナリ判定と -a
        with open(pa, "wb") as f:
            f.write(b"a\x00b\n")
        with open(pb, "wb") as f:
            f.write(b"a\x00c\n")
        rc, out, _ = run(exe, [pa, pb])
        check(rc == 1 and
            out.startswith(b"Binary files"), "DC-10",
            repr(out))
        rc, out, _ = run(exe, ["-a", "-u", pa, pb])
        check(rc == 1 and b"@@" in out, "DC-10")
        rc, out, _ = run(exe, [pa, pa])
        check(rc == 0 and out == b"", "DC-10")
        # DC-11: stdin と片方ディレクトリ
        with open(pa, "wb") as f:
            f.write(b"a\nb\n")
        rc, out, _ = run(exe, ["-u", "-", pa],
            inp=b"a\nx\n")
        check(rc == 1 and b"-x" in out and
            b"+b" in out, "DC-11", repr(out))
        rc, out, _ = run(exe, ["-", "-"], inp=b"a\n")
        check(rc == 0, "DC-11")
        sub = os.path.join(tmp, "sub")
        os.mkdir(sub)
        with open(os.path.join(sub, "a.txt"),
                "wb") as f:
            f.write(b"a\nz\n")
        rc, out, _ = run(exe, [sub, pa])
        check(rc == 1 and b"< z" in out, "DC-11",
            repr(out))
        rc, out, _ = run(exe, [pa, sub])
        check(rc == 1 and b"> z" in out, "DC-11",
            repr(out))
        # DC-12: エラーは終了ステータス2
        rc, _, _ = run(exe,
            [os.path.join(tmp, "nope"), pa])
        check(rc == 2, "DC-12")
        rc, _, _ = run(exe, [sub, sub])
        check(rc == 2, "DC-12")
        rc, _, _ = run(exe, [pa])
        check(rc == 2, "DC-12")
        rc, _, _ = run(exe, ["-z", pa, pb])
        check(rc == 2, "DC-12")
        rc, _, _ = run(exe, ["-U", "x", pa, pb])
        check(rc == 2, "DC-12")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if fails:
        print("%d FAILS (%d checks)" % (fails, checks))
        return 1
    print("ALL OK %d checks" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
