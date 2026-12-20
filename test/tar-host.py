#!/usr/bin/env python3
"""tar-host.py -- tar コマンドの相互運用

自作 tar (userland/own/tar/tar.c + 核
libc/tarcore.c + gzip 核 libc/deflate.c) を
ホストの C コンパイラで組み、ホスト tar を
ブラックボックスの相手にする。比べるのは
相互に読めることと展開結果の一致で、出力
バイト列の完全一致は求めない。

ケース ID:
TH-01 自作往復 (空ファイル・空ディレクトリ・
      実行ビット・大きいファイル)
TH-02 自作 tar.gz 往復と gzip 自動判定
TH-03 ホスト ustar を自作で展開
TH-04 ホスト pax (長い名前) を自作で展開
TH-05 ホスト GNU 形式 (長い名前) を自作で展開
TH-06 ホスト tar.gz を自作で、自作をホストで
TH-07 stdin / stdout とモード文字形式
TH-08 メンバー指定 (完全一致・接頭辞・不在)
TH-09 展開の安全規則
TH-10 -C とアーカイブ自体の除外
TH-11 一覧表示と verbose の行き先
TH-12 自分たちのソース一式 (自給の題材)
TH-13 壊れたアーカイブ
TH-14 引数の形

使い方: python3 test/tar-host.py
"""
import os
import shutil
import stat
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
    paths = []
    for src in ["userland/own/tar/tar.c",
                "libc/tarcore.c", "libc/tarcore.h",
                "libc/deflate.c", "libc/deflate.h"]:
        dst = os.path.join(tmp, os.path.basename(src))
        with open(os.path.join(ROOT, src)) as f:
            text = f.read()
        text = text.replace("#include <tarcore.h>",
                            '#include "tarcore.h"')
        text = text.replace("#include <deflate.h>",
                            '#include "deflate.h"')
        with open(dst, "w") as f:
            f.write(text)
        if src.endswith(".c"):
            paths.append(dst)
    exe = os.path.join(tmp, "mytar")
    subprocess.run(
        ["gcc", "-std=c11",
         "-D_POSIX_C_SOURCE=200809L",
         "-O2", "-Wall", "-Wextra",
         "-o", exe] + paths, check=True)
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


def tree(root):
    """相対パス -> (種別, 中身) の辞書"""
    result = {}
    for base, dirs, files in os.walk(root):
        for d in dirs:
            p = os.path.relpath(
                os.path.join(base, d), root)
            result[p] = ("dir", None)
        for fn in files:
            p = os.path.relpath(
                os.path.join(base, fn), root)
            result[p] = ("file",
                         read(os.path.join(base, fn)))
    return result


def make_tree(src):
    write(os.path.join(src, "a.txt"), b"hello\n")
    write(os.path.join(src, "empty"), b"")
    write(os.path.join(src, "sub", "b.txt"),
          b"world" * 100)
    write(os.path.join(src, "big.bin"),
          bytes(i % 251 for i in range(50000)))
    os.makedirs(os.path.join(src, "emptydir"))
    os.chmod(os.path.join(src, "a.txt"), 0o755)


def craft_member(name, data, typeflag=b"0",
                 mode=0o644, linkname=b""):
    """手組みの ustar メンバー1つ"""
    block = bytearray(512)
    block[0:len(name)] = name
    block[100:108] = b"%07o\0" % mode
    block[108:116] = b"%07o\0" % 1000
    block[116:124] = b"%07o\0" % 100
    block[124:136] = b"%011o\0" % len(data)
    block[136:148] = b"%011o\0" % 1234567
    block[156:157] = typeflag
    block[157:157 + len(linkname)] = linkname
    block[257:263] = b"ustar\0"
    block[263:265] = b"00"
    for i in range(148, 156):
        block[i] = 0x20
    block[148:156] = b"%06o\0 " % sum(block)
    padded = (len(data) + 511) // 512 * 512
    return bytes(block) + data + b"\0" * (padded - len(data))


def main():
    tmp = tempfile.mkdtemp(prefix="tar-host-")
    try:
        mytar = build(tmp)
        host_tar = shutil.which("tar")
        check(host_tar is not None, "TH-00",
              "host tar not found")
        work = os.path.join(tmp, "work")
        os.makedirs(work)
        src = os.path.join(work, "src")
        make_tree(src)
        expect = tree(src)

        # TH-01 自作往復
        rc, out, err = run(
            mytar, ["cf", "mine.tar", "-C", "src", "."],
            cwd=work)
        check(rc == 0, "TH-01a",
              err.decode(errors="replace"))
        out1 = os.path.join(work, "out1")
        os.makedirs(out1)
        rc, out, err = run(
            mytar, ["xf", "../mine.tar"], cwd=out1)
        check(rc == 0 and tree(out1) == expect,
              "TH-01b", err.decode(errors="replace"))
        mode = stat.S_IMODE(os.stat(
            os.path.join(out1, "a.txt")).st_mode)
        check(mode & 0o111 != 0, "TH-01c",
              oct(mode))

        # TH-02 自作 tar.gz 往復と自動判定
        rc, out, err = run(
            mytar,
            ["czf", "mine.tgz", "-C", "src", "."],
            cwd=work)
        check(rc == 0, "TH-02a",
              err.decode(errors="replace"))
        out2 = os.path.join(work, "out2")
        os.makedirs(out2)
        # -z 無指定でも gzip を自動判定する
        rc, out, err = run(
            mytar, ["xf", "../mine.tgz"], cwd=out2)
        check(rc == 0 and tree(out2) == expect,
              "TH-02b", err.decode(errors="replace"))
        # -z 指定で素の tar はエラー
        rc, out, err = run(
            mytar, ["tzf", "mine.tar"], cwd=work)
        check(rc != 0, "TH-02c")

        # TH-03 ホスト ustar を自作で展開
        rc, out, err = run(
            host_tar,
            ["--format=ustar", "-cf", "host-ustar.tar",
             "-C", "src", "."], cwd=work)
        check(rc == 0, "TH-03a",
              err.decode(errors="replace"))
        out3 = os.path.join(work, "out3")
        os.makedirs(out3)
        rc, out, err = run(
            mytar, ["xf", "../host-ustar.tar"],
            cwd=out3)
        check(rc == 0 and tree(out3) == expect,
              "TH-03b", err.decode(errors="replace"))

        # TH-04 / TH-05 長い名前 (要素31以下、
        # 全体128以下) の pax / GNU 形式
        long_src = os.path.join(work, "longsrc")
        long_rel = os.path.join(
            "a" * 28, "b" * 28, "c" * 28,
            "d" * 20 + ".txt")
        write(os.path.join(long_src, long_rel),
              b"long name\n")
        for fmt, cid in [("pax", "TH-04"),
                         ("gnu", "TH-05")]:
            archive = "host-%s.tar" % fmt
            rc, out, err = run(
                host_tar,
                ["--format=%s" % fmt, "-cf", archive,
                 "-C", "longsrc", "."], cwd=work)
            check(rc == 0, cid + "a",
                  err.decode(errors="replace"))
            outd = os.path.join(work, "out-" + fmt)
            os.makedirs(outd)
            rc, out, err = run(
                mytar, ["xf", "../" + archive],
                cwd=outd)
            check(rc == 0 and
                  read(os.path.join(outd, long_rel)) ==
                  b"long name\n", cid + "b",
                  err.decode(errors="replace"))

        # TH-06 ホスト tar.gz を自作で、自作を
        # ホストで (一覧と展開)
        rc, out, err = run(
            host_tar,
            ["-czf", "host.tgz", "-C", "src", "."],
            cwd=work)
        out6 = os.path.join(work, "out6")
        os.makedirs(out6)
        rc, out, err = run(
            mytar, ["xf", "../host.tgz"], cwd=out6)
        check(rc == 0 and tree(out6) == expect,
              "TH-06a", err.decode(errors="replace"))
        rc, out, err = run(
            host_tar, ["-tzf", "mine.tgz"], cwd=work)
        check(rc == 0 and b"a.txt" in out, "TH-06b",
              err.decode(errors="replace"))
        out6b = os.path.join(work, "out6b")
        os.makedirs(out6b)
        rc, out, err = run(
            host_tar, ["-xzf", "../mine.tgz"],
            cwd=out6b)
        check(rc == 0 and tree(out6b) == expect,
              "TH-06c", err.decode(errors="replace"))
        out6c = os.path.join(work, "out6c")
        os.makedirs(out6c)
        rc, out, err = run(
            host_tar, ["-xf", "../mine.tar"],
            cwd=out6c)
        check(rc == 0 and tree(out6c) == expect,
              "TH-06d", err.decode(errors="replace"))

        # TH-07 stdin / stdout
        rc, archive_bytes, err = run(
            mytar, ["-c", "-z", "-C", "src", "."],
            cwd=work)
        check(rc == 0 and
              archive_bytes[:2] == b"\x1f\x8b",
              "TH-07a", err.decode(errors="replace"))
        out7 = os.path.join(work, "out7")
        os.makedirs(out7)
        rc, out, err = run(
            mytar, ["-x"], inp=archive_bytes,
            cwd=out7)
        check(rc == 0 and tree(out7) == expect,
              "TH-07b", err.decode(errors="replace"))
        rc, out, err = run(
            mytar, ["t"], inp=archive_bytes, cwd=work)
        check(rc == 0 and b"a.txt" in out, "TH-07c")

        # TH-08 メンバー指定
        rc, out, err = run(
            mytar, ["tf", "mine.tar", "a.txt"],
            cwd=work)
        check(rc == 0 and out == b"./a.txt\n",
              "TH-08a", repr(out))
        rc, out, err = run(
            mytar, ["tf", "mine.tar", "sub"],
            cwd=work)
        check(rc == 0 and b"b.txt" in out,
              "TH-08b", repr(out))
        rc, out, err = run(
            mytar, ["tf", "mine.tar", "nosuch"],
            cwd=work)
        check(rc != 0, "TH-08c")
        out8 = os.path.join(work, "out8")
        os.makedirs(out8)
        rc, out, err = run(
            mytar, ["xf", "../mine.tar", "sub/b.txt"],
            cwd=out8)
        check(rc == 0 and
              read(os.path.join(
                  out8, "sub", "b.txt")) ==
              b"world" * 100 and
              not os.path.exists(
                  os.path.join(out8, "a.txt")),
              "TH-08d", err.decode(errors="replace"))

        # TH-09 展開の安全規則
        evil = b"".join([
            craft_member(b"/abs.txt", b"abs"),
            craft_member(b"../escape.txt", b"esc"),
            craft_member(b"a/../../escape2.txt",
                         b"esc2"),
            craft_member(b"good.txt", b"good",
                         mode=0o4755),
            craft_member(b"x" * 40 + b".txt",
                         b"long"),
            craft_member(b"link", b"", b"2",
                         linkname=b"/etc/passwd"),
            craft_member(b"after.txt", b"after"),
        ]) + b"\0" * 1024
        write(os.path.join(work, "evil.tar"), evil)
        out9 = os.path.join(work, "out9")
        os.makedirs(out9)
        rc, out, err = run(
            mytar, ["xf", "../evil.tar"], cwd=out9)
        check(rc != 0, "TH-09a")
        check(not os.path.exists(
            os.path.join(work, "escape.txt")) and
            not os.path.exists(
                os.path.join(out9, "abs.txt")),
            "TH-09b")
        check(read(os.path.join(out9, "good.txt")) ==
              b"good", "TH-09c")
        mode = stat.S_IMODE(os.stat(
            os.path.join(out9, "good.txt")).st_mode)
        check(mode & 0o4000 == 0 and
              mode & 0o111 != 0, "TH-09d", oct(mode))
        # 長すぎる要素と symlink は飛ばして続行
        check(read(os.path.join(
            out9, "after.txt")) == b"after" and
            not os.path.lexists(
                os.path.join(out9, "link")),
            "TH-09e")
        # 上書きと、ファイルの上にディレクトリ
        write(os.path.join(out9, "good.txt"),
              b"old contents longer")
        overwrite = craft_member(
            b"good.txt", b"new!") + b"\0" * 1024
        write(os.path.join(work, "overwrite.tar"),
              overwrite)
        rc, out, err = run(
            mytar, ["xf", "../overwrite.tar"],
            cwd=out9)
        check(rc == 0 and
              read(os.path.join(out9, "good.txt")) ==
              b"new!", "TH-09f")
        conflict = craft_member(
            b"good.txt/inner.txt", b"x") + b"\0" * 1024
        write(os.path.join(work, "conflict.tar"),
              conflict)
        rc, out, err = run(
            mytar, ["xf", "../conflict.tar"], cwd=out9)
        check(rc != 0 and
              read(os.path.join(out9, "good.txt")) ==
              b"new!", "TH-09g")

        # TH-10 -C 複数とアーカイブ自体の除外
        other = os.path.join(work, "other")
        write(os.path.join(other, "c.txt"), b"c\n")
        rc, out, err = run(
            mytar,
            ["cf", "multi.tar", "-C", "src", "a.txt",
             "-C", "../other", "c.txt"], cwd=work)
        check(rc == 0, "TH-10a",
              err.decode(errors="replace"))
        rc, out, err = run(
            mytar, ["tf", "multi.tar"], cwd=work)
        check(out == b"a.txt\nc.txt\n", "TH-10b",
              repr(out))
        # アーカイブが走査対象の中にあっても
        # 自分自身は格納しない
        rc, out, err = run(
            mytar,
            ["cf", "src/self.tar", "-C", "src", "."],
            cwd=work)
        check(rc == 0, "TH-10c",
              err.decode(errors="replace"))
        rc, out, err = run(
            mytar, ["tf", "src/self.tar"], cwd=work)
        check(b"self.tar" not in out, "TH-10d",
              repr(out))
        os.unlink(os.path.join(src, "self.tar"))

        # TH-11 一覧と verbose
        rc, out, err = run(
            mytar, ["tvf", "mine.tar"], cwd=work)
        check(rc == 0 and b"a.txt" in out and
              b"rwx" in out, "TH-11a", repr(out[:200]))
        rc, archive_bytes, err = run(
            mytar, ["-cv", "-C", "src", "a.txt"],
            cwd=work)
        check(rc == 0 and b"a.txt" in err and
              archive_bytes[257:262] == b"ustar",
              "TH-11b", repr(err[:200]))

        # TH-12 自分たちのソース一式 (自給)
        sources = ["libc/tarcore.c", "libc/tarcore.h",
                   "libc/deflate.c", "libc/deflate.h",
                   "userland/own/tar/tar.c",
                   "doc/tar-inventory.md"]
        rc, out, err = run(
            mytar,
            ["czf", "sources.tgz", "-C", ROOT] +
            sources, cwd=work)
        check(rc == 0, "TH-12a",
              err.decode(errors="replace"))
        sources_tgz = os.path.join(
            work, "sources.tgz")
        out12 = os.path.join(work, "out12")
        os.makedirs(out12)
        rc, out, err = run(
            host_tar, ["-xzf", sources_tgz],
            cwd=out12)
        check(rc == 0, "TH-12b",
              err.decode(errors="replace"))
        for rel in sources:
            check(read(os.path.join(out12, rel)) ==
                  read(os.path.join(ROOT, rel)),
                  "TH-12c", rel)
        # 逆向き: ホスト pax で固めて自作で展開
        rc, out, err = run(
            host_tar,
            ["--format=pax", "-czf",
             os.path.join(work, "sources-host.tgz")] +
            sources, cwd=ROOT)
        out12b = os.path.join(work, "out12b")
        os.makedirs(out12b)
        rc, out, err = run(
            mytar,
            ["xf", "../sources-host.tgz"], cwd=out12b)
        check(rc == 0, "TH-12d",
              err.decode(errors="replace"))
        for rel in sources:
            check(read(os.path.join(out12b, rel)) ==
                  read(os.path.join(ROOT, rel)),
                  "TH-12e", rel)

        # TH-13 壊れたアーカイブ
        good = read(os.path.join(work, "mine.tar"))
        write(os.path.join(work, "trunc.tar"),
              good[:1000])
        rc, out, err = run(
            mytar, ["tf", "trunc.tar"], cwd=work)
        check(rc != 0, "TH-13a")
        bad = bytearray(good)
        bad[10] = ord("z")
        write(os.path.join(work, "badsum.tar"),
              bytes(bad))
        rc, out, err = run(
            mytar, ["tf", "badsum.tar"], cwd=work)
        check(rc != 0 and b"checksum" in err,
              "TH-13b", repr(err[:200]))
        write(os.path.join(work, "garbage.tar"),
              good + b"garbage")
        rc, out, err = run(
            mytar, ["tf", "garbage.tar"], cwd=work)
        check(rc != 0, "TH-13c")

        # TH-14 引数の形
        rc, out, err = run(mytar, [], cwd=work)
        check(rc != 0, "TH-14a")
        rc, out, err = run(
            mytar, ["-Qf", "mine.tar"], cwd=work)
        check(rc != 0, "TH-14b")
        rc, out, err = run(
            mytar, ["-t", "-f", "mine.tar"],
            cwd=work)
        check(rc == 0 and b"a.txt" in out, "TH-14c")
        rc, out, err = run(
            mytar, ["cf", "empty.tar"], cwd=work)
        check(rc != 0, "TH-14d")
        rc, out, err = run(
            mytar, ["cf", "abs.tar", "/etc/hostname"],
            cwd=work)
        if rc == 0:
            rc2, out, err = run(
                mytar, ["tf", "abs.tar"], cwd=work)
            check(b"etc/hostname" in out and
                  not out.startswith(b"/"), "TH-14e",
                  repr(out))
        rc, out, err = run(
            mytar,
            ["-C", "src", "-cf", "../cfirst.tar",
             "a.txt"], cwd=work)
        check(rc == 0, "TH-14f",
              err.decode(errors="replace"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if fails == 0:
        print("ALL OK %d checks" % checks)
    else:
        print("%d FAILS" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
