#!/usr/bin/env python3
"""patch-host.py -- patch コマンドの相互運用

自作 patch (userland/own/patch/patch.c + 核
libc/patchcore.c) と自作 diff をホストの C
コンパイラで組み、ホスト diff / git diff を
ブラックボックスの相手にする。比べるのは適用
結果、reject の有無、終了ステータス、元ファイル
の保全である。

ケース ID:
PH-01 自作 diff unified の往復
PH-02 自作 diff normal の往復
PH-03 ホスト diff -u の適用
PH-04 git diff (複数ファイル・作成・削除)
PH-05 offset と fuzz
PH-06 逆適用と適用済み検出 (-N)
PH-07 reject と元ファイルの保全
PH-08 --dry-run で書き換わらない
PH-09 パスの安全 (../ と絶対パス)
PH-10 -p の剥がしと対象引数の明示
PH-11 バックアップ (.orig は -b のときだけ)
PH-12 自分たちのソースでの往復 (自給の題材)

使い方: python3 test/patch-host.py
"""
import os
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


def build(tmp, sources, exe_name):
    paths = []
    for src in sources:
        dst = os.path.join(tmp, os.path.basename(src))
        with open(os.path.join(ROOT, src)) as f:
            text = f.read()
        text = text.replace("#include <patchcore.h>",
            '#include "patchcore.h"')
        text = text.replace("#include <diffseq.h>",
            '#include "diffseq.h"')
        with open(dst, "w") as f:
            f.write(text)
        if src.endswith(".c"):
            paths.append(dst)
    exe = os.path.join(tmp, exe_name)
    subprocess.run(
        ["gcc", "-std=c11", "-D_POSIX_C_SOURCE=200809L",
         "-O2", "-Wall", "-Wextra", "-o", exe] + paths,
        check=True)
    return exe


def run(exe, args, inp=None, cwd=None):
    p = subprocess.run([exe] + args, input=inp,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, cwd=cwd)
    return p.returncode, p.stdout, p.stderr


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def main():
    tmp = tempfile.mkdtemp(prefix="patch-host-")
    try:
        mypatch = build(tmp, [
            "userland/own/patch/patch.c",
            "libc/patchcore.c", "libc/patchcore.h"],
            "mypatch")
        mydiff = build(tmp, [
            "userland/own/diff/diff.c",
            "libc/diffseq.c", "libc/diffseq.h"],
            "mydiff")
        work = os.path.join(tmp, "work")
        os.makedirs(work)

        a = b"alpha\nbeta\ngamma\ndelta\n"
        b = b"alpha\nBETA\ngamma\ndelta\nepsilon\n"

        # PH-01 自作 diff unified の往復
        write(os.path.join(work, "a.txt"), a)
        write(os.path.join(work, "b.txt"), b)
        rc, patch, _ = run(mydiff,
            ["-u", "-L", "a/f.txt", "-L", "b/f.txt",
             "a.txt", "b.txt"], cwd=work)
        write(os.path.join(work, "f.txt"), a)
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 0 and
            read(os.path.join(work, "f.txt")) == b,
            "PH-01", err.decode(errors="replace"))

        # PH-02 自作 diff normal の往復
        rc, patch, _ = run(mydiff, ["a.txt", "b.txt"],
            cwd=work)
        write(os.path.join(work, "f.txt"), a)
        rc, out, err = run(mypatch, ["f.txt"],
            inp=patch, cwd=work)
        check(rc == 0 and
            read(os.path.join(work, "f.txt")) == b,
            "PH-02", err.decode(errors="replace"))

        # PH-03 ホスト diff -u の適用
        p = subprocess.run(
            ["diff", "-u", "--label", "a/f.txt",
             "--label", "b/f.txt", "a.txt", "b.txt"],
            stdout=subprocess.PIPE, cwd=work)
        write(os.path.join(work, "f.txt"), a)
        rc, out, err = run(mypatch, ["-p1"],
            inp=p.stdout, cwd=work)
        check(rc == 0 and
            read(os.path.join(work, "f.txt")) == b,
            "PH-03", err.decode(errors="replace"))

        # PH-04 git diff (複数・作成・削除)
        repo = os.path.join(tmp, "repo")
        os.makedirs(repo)
        def git(*args):
            subprocess.run(["git"] + list(args), cwd=repo,
                check=True, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE)
        git("init", "-q")
        git("config", "user.email", "t@example.com")
        git("config", "user.name", "t")
        write(os.path.join(repo, "keep.txt"), a)
        write(os.path.join(repo, "gone.txt"), b"bye\n")
        git("add", ".")
        git("commit", "-qm", "one")
        write(os.path.join(repo, "keep.txt"), b)
        write(os.path.join(repo, "sub/new.txt"),
            b"hello\n")
        os.unlink(os.path.join(repo, "gone.txt"))
        git("add", "-A")
        p = subprocess.run(["git", "diff", "--cached"],
            cwd=repo, stdout=subprocess.PIPE)
        target = os.path.join(tmp, "target")
        write(os.path.join(target, "keep.txt"), a)
        write(os.path.join(target, "gone.txt"), b"bye\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=p.stdout, cwd=target)
        check(rc == 0, "PH-04",
            err.decode(errors="replace"))
        check(read(os.path.join(target, "keep.txt"))
            == b, "PH-04")
        check(read(os.path.join(target, "sub/new.txt"))
            == b"hello\n", "PH-04")
        check(not os.path.exists(
            os.path.join(target, "gone.txt")), "PH-04")

        # PH-05 offset と fuzz
        patch = (b"--- a/f.txt\n+++ b/f.txt\n"
            b"@@ -1,5 +1,5 @@\n c1\n c2\n-beta\n+BETA\n"
            b" c3\n c4\n")
        write(os.path.join(work, "f.txt"),
            b"head\nX1\nc2\nbeta\nc3\nX4\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 0 and read(os.path.join(
            work, "f.txt")) ==
            b"head\nX1\nc2\nBETA\nc3\nX4\n", "PH-05",
            err.decode(errors="replace"))

        # PH-06 逆適用と適用済み検出
        patch = (b"--- a/f.txt\n+++ b/f.txt\n"
            b"@@ -1,3 +1,3 @@\n alpha\n-beta\n+BETA\n"
            b" gamma\n")
        write(os.path.join(work, "f.txt"),
            b"alpha\nBETA\ngamma\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 1 and read(os.path.join(
            work, "f.txt")) == b"alpha\nBETA\ngamma\n",
            "PH-06")
        rc, out, err = run(mypatch, ["-p1", "-N"],
            inp=patch, cwd=work)
        check(rc == 0, "PH-06")
        rc, out, err = run(mypatch, ["-p1", "-R"],
            inp=patch, cwd=work)
        check(rc == 0 and read(os.path.join(
            work, "f.txt")) == b"alpha\nbeta\ngamma\n",
            "PH-06")

        # PH-07 reject と元ファイルの保全
        write(os.path.join(work, "f.txt"),
            b"alpha\nWRONG\ngamma\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 1 and read(os.path.join(
            work, "f.txt")) == b"alpha\nWRONG\ngamma\n",
            "PH-07")
        check(os.path.exists(
            os.path.join(work, "f.txt.rej")), "PH-07")

        # PH-08 --dry-run
        write(os.path.join(work, "f.txt"),
            b"alpha\nbeta\ngamma\n")
        rc, out, err = run(mypatch,
            ["-p1", "--dry-run"], inp=patch, cwd=work)
        check(rc == 0 and read(os.path.join(
            work, "f.txt")) == b"alpha\nbeta\ngamma\n",
            "PH-08")

        # PH-09 パスの安全
        evil = (b"--- a/../evil.txt\n+++ b/../evil.txt\n"
            b"@@ -1 +1 @@\n-x\n+y\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=evil, cwd=work)
        check(rc == 2 and not os.path.exists(
            os.path.join(tmp, "evil.txt")), "PH-09")
        evil = (b"--- /tmp/evil.txt\n+++ /tmp/evil.txt\n"
            b"@@ -1 +1 @@\n-x\n+y\n")
        rc, out, err = run(mypatch, ["-p0"],
            inp=evil, cwd=work)
        check(rc == 2, "PH-09")

        # PH-10 -p の剥がしと対象引数の明示
        write(os.path.join(work, "deep/f.txt"),
            b"alpha\nbeta\ngamma\n")
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch.replace(b"a/f.txt",
                b"a/deep/f.txt").replace(b"b/f.txt",
                b"b/deep/f.txt"), cwd=work)
        check(rc == 0 and read(os.path.join(
            work, "deep/f.txt")) ==
            b"alpha\nBETA\ngamma\n", "PH-10",
            err.decode(errors="replace"))

        # PH-11 バックアップ
        write(os.path.join(work, "f.txt"),
            b"alpha\nbeta\ngamma\n")
        for suffix in (".orig", ".rej"):
            pth = os.path.join(work, "f.txt" + suffix)
            if os.path.exists(pth):
                os.unlink(pth)
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 0 and not os.path.exists(
            os.path.join(work, "f.txt.orig")), "PH-11")
        write(os.path.join(work, "f.txt"),
            b"alpha\nbeta\ngamma\n")
        rc, out, err = run(mypatch, ["-p1", "-b"],
            inp=patch, cwd=work)
        check(rc == 0 and read(os.path.join(
            work, "f.txt.orig")) ==
            b"alpha\nbeta\ngamma\n", "PH-11")

        # PH-12 自分たちのソースでの往復
        with open(os.path.join(ROOT,
                "libc/patchcore.c"), "rb") as f:
            src = f.read()
        lines = src.split(b"\n")
        lines[10] = b"/* changed line for test */"
        changed = b"\n".join(lines)
        write(os.path.join(work, "src.c"), src)
        write(os.path.join(work, "src2.c"), changed)
        rc, patch, _ = run(mydiff,
            ["-u", "-L", "a/src.c", "-L", "b/src.c",
             "src.c", "src2.c"], cwd=work)
        rc, out, err = run(mypatch, ["-p1"],
            inp=patch, cwd=work)
        check(rc == 0 and
            read(os.path.join(work, "src.c")) == changed,
            "PH-12", err.decode(errors="replace"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if fails == 0:
        print("ALL OK %d checks" % checks)
    else:
        print("FAILURES %d of %d" % (fails, checks))
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
