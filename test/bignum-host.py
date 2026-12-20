#!/usr/bin/env python3
"""bignum-host.py -- 多倍長核と dc の相互運用

自作 dc (userland/own/dc/dc.c + 核
libc/bignum.c + libc/decnum.c) と核単体
テスト (test/bignum-test.c) をホストの C
コンパイラで組み、Python の多倍長整数を
ブラックボックスの相手にする。ホストに dc
が無い環境でも回る形で、dc の仕様側の
期待値は POSIX bc の scale 規則を Python
側に写したモデルと既知の値で作る。

ケース ID:
BH-01 核単体テスト (ホスト実行)
BH-02 ランダムな大きい整数の四則・剰余・
      べき乗・平方根 (固定シード、数百〜
      数千桁、Python 整数と比較)
BH-03 ランダムな10進小数の四則・剰余・
      べき乗・平方根 (scale 規則モデルと
      比較)
BH-04 既知の値 (100!、2^1000、円周率の桁)
BH-05 dc のスタック・レジスタ・配列・
      文字列実行・条件分岐
BH-06 dc の入力/出力基数と scale 設定
BH-07 dc のエラー回復と終了状態、上限、
      ! シェル実行の拒否

使い方: python3 test/bignum-host.py
"""
import math
import os
import random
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
        print("FAIL", cid, detail)


def build(tmp):
    """核と dc と単体テストをホスト用に組む。
    include は同梱ヘッダを指す形に書き換える。"""
    files = {
        "bignum.h": "libc/bignum.h",
        "bignum.c": "libc/bignum.c",
        "decnum.h": "libc/decnum.h",
        "decnum.c": "libc/decnum.c",
        "dc.c": "userland/own/dc/dc.c",
        "bignum-test.c": "test/bignum-test.c",
    }
    for name, rel in files.items():
        with open(os.path.join(ROOT, rel)) as f:
            src = f.read()
        src = src.replace("#include <bignum.h>",
                          '#include "bignum.h"')
        src = src.replace("#include <decnum.h>",
                          '#include "decnum.h"')
        with open(os.path.join(tmp, name), "w") as f:
            f.write(src)
    cc = os.environ.get("CC", "cc")
    for out, srcs in [
            ("dc", ["dc.c", "bignum.c", "decnum.c"]),
            ("bt", ["bignum-test.c", "bignum.c",
                    "decnum.c"])]:
        r = subprocess.run(
            [cc, "-O2", "-Wall", "-o",
             os.path.join(tmp, out)] +
            [os.path.join(tmp, s) for s in srcs],
            capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout, r.stderr)
            raise SystemExit("host build failed")
    return os.path.join(tmp, "dc"), os.path.join(
        tmp, "bt")


def run_dc(dc, expr, args=None, stdin=None):
    cmd = [dc]
    if args:
        cmd += args
    if expr is not None:
        cmd += ["-e", expr]
    r = subprocess.run(cmd, input=stdin,
                       capture_output=True, text=True,
                       timeout=60)
    return r.returncode, r.stdout, r.stderr


def dc_num(v, scale):
    """(整数, scale) を dc 入力の文字列にする。
    負数は _ を付ける (dc の形)。"""
    sign = "_" if v < 0 else ""
    s = str(abs(v)).rjust(scale + 1, "0")
    if scale:
        s = s[:-scale] + "." + s[-scale:]
    return sign + s


def fmt_dec(v, scale):
    """dec_format (基数10) と同じ表示。
    整数部ゼロで scale 正なら先頭ゼロ無し。"""
    sign = "-" if v < 0 else ""
    s = str(abs(v)).rjust(scale + 1, "0")
    if scale == 0:
        return sign + s
    ip, fp = s[:-scale], s[-scale:]
    if ip == "0":
        return sign + "." + fp
    return sign + ip + "." + fp


def trunc_div(a, b):
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


def dec_op(op, a, sa, b, sb, scale):
    """POSIX bc Operations の scale 規則モデル。
    a, b は scale 付き整数。戻りは (値, scale)。"""
    if op in "+-":
        rs = max(sa, sb)
        av = a * 10 ** (rs - sa)
        bv = b * 10 ** (rs - sb)
        return (av + bv if op == "+" else av - bv), rs
    if op == "*":
        rs = min(sa + sb, max(scale, sa, sb))
        v = a * b
        drop = sa + sb - rs
        return trunc_div(v, 10 ** drop), rs
    if op == "/":
        rs = scale
        v = trunc_div(a * 10 ** (sb + rs), b * 10 ** sa)
        return v, rs
    if op == "%":
        q, qs = dec_op("/", a, sa, b, sb, scale)
        prod, ps = dec_op("*", q, qs, b, sb,
                          max(scale + sb, sa))
        return dec_op("-", a, sa, prod, ps, scale)
    raise ValueError(op)


def dec_pow(a, sa, e, scale):
    if e == 0:
        return 1, 0
    if e < 0:
        v, vs = dec_pow(a, sa, -e, scale + sa * (-e))
        return dec_op("/", 1, 0, v, vs, scale)
    rs = min(sa * e, max(scale, sa))
    v = a ** e
    return trunc_div(v, 10 ** (sa * e - rs)), rs


def dec_sqrt(a, sa, scale):
    rs = max(sa, scale)
    v = math.isqrt(a * 10 ** (2 * rs - sa))
    return v, rs


def rand_int(rng, digits):
    s = str(rng.randint(1, 9)) + "".join(
        str(rng.randint(0, 9))
        for _ in range(digits - 1))
    v = int(s)
    return -v if rng.random() < 0.3 else v


def test_random_int(dc, rng):
    # BH-02: 数百〜数千桁、固定シードの乱数。
    # 期待値は Python の多倍長整数そのもの。
    exprs = []
    wants = []
    for _ in range(60):
        a = rand_int(rng, rng.choice(
            [10, 100, 500, 1500, 3000]))
        b = rand_int(rng, rng.choice(
            [10, 100, 500, 1500]))
        op = rng.choice(["+", "-", "*", "/", "%"])
        if op in "/%" and b == 0:
            b = 7
        if op == "+":
            w = a + b
        elif op == "-":
            w = a - b
        elif op == "*":
            w = a * b
        elif op == "/":
            w = trunc_div(a, b)
        else:
            w = a - trunc_div(a, b) * b
        exprs.append("0k %s %s %s p" % (
            dc_num(a, 0), dc_num(b, 0), op))
        wants.append(str(w))
    for _ in range(20):
        a = rand_int(rng, rng.choice([5, 50, 300]))
        e = rng.randint(0, 60)
        exprs.append("0k %s %d ^ p" % (
            dc_num(a, 0), e))
        wants.append(str(a ** e))
        v = abs(rand_int(rng, rng.choice(
            [10, 200, 1000])))
        exprs.append("0k %s v p" % dc_num(v, 0))
        wants.append(str(math.isqrt(v)))
    rc, out, err = run_dc(dc, " ".join(exprs))
    got = out.splitlines()
    check(rc == 0 and got == wants, "BH-02",
          "rc=%d lines=%d/%d %s" % (
              rc, len(got), len(wants), err[:200]))


def test_random_dec(dc, rng):
    # BH-03: scale 規則モデルの期待値と比較。
    exprs = []
    wants = []
    for _ in range(80):
        sa = rng.randint(0, 30)
        sb = rng.randint(0, 30)
        a = rand_int(rng, rng.randint(1, 80))
        b = rand_int(rng, rng.randint(1, 80))
        scale = rng.randint(0, 40)
        op = rng.choice(["+", "-", "*", "/", "%"])
        if op in "/%" and b == 0:
            b = 7
        v, rs = dec_op(op, a, sa, b, sb, scale)
        exprs.append("%dk %s %s %s p" % (
            scale, dc_num(a, sa), dc_num(b, sb), op))
        wants.append(fmt_dec(v, rs))
    for _ in range(30):
        sa = rng.randint(0, 10)
        a = rand_int(rng, rng.randint(1, 30))
        e = rng.randint(-8, 12)
        scale = rng.randint(0, 30)
        if a == 0 and e < 0:
            a = 3
        v, rs = dec_pow(a, sa, e, scale)
        exprs.append("%dk %s %s ^ p" % (
            scale, dc_num(a, sa), dc_num(e, 0)))
        wants.append(fmt_dec(v, rs))
        a = abs(a)
        v, rs = dec_sqrt(a, sa, scale)
        exprs.append("%dk %s v p" % (
            scale, dc_num(a, sa)))
        wants.append(fmt_dec(v, rs))
    rc, out, err = run_dc(dc, " ".join(exprs))
    got = out.splitlines()
    check(rc == 0 and got == wants, "BH-03",
          "rc=%d lines=%d/%d %s" % (
              rc, len(got), len(wants), err[:200]))
    if got != wants:
        for i, (g, w) in enumerate(zip(got, wants)):
            if g != w:
                print(" first diff", i, g, w)
                break


def test_known(dc):
    # BH-04: 階乗マクロ、2^1000、円周率。
    # 円周率は Machin の式
    # pi = 16 atan(1/5) - 4 atan(1/239) の
    # 級数を dc の式として生成し、既知の桁と
    # 比べる。級数の項数は 5^-2k が scale 60
    # の先まで落ちる分だけ取る。
    rc, out, _ = run_dc(
        dc, "[la1+dsa*pla10>y]sy 0sa1 lyx")
    want = [str(math.factorial(i))
            for i in range(1, 11)]
    check(rc == 0 and out.splitlines() == want,
          "BH-04 factorial")
    rc, out, _ = run_dc(dc, "0k 2 1000 ^ p")
    check(out.strip() == str(2 ** 1000),
          "BH-04 2^1000")
    parts = []
    for coef, x, n, outer in [(16, 5, 45, 1),
                              (4, 239, 12, -1)]:
        for k in range(n):
            sign = outer if k % 2 == 0 else -outer
            term = "%d %d %d ^ / %d /" % (
                coef, x, 2 * k + 1, 2 * k + 1)
            if not parts:
                parts.append(term)
            else:
                parts.append(term + (" +" if sign > 0
                                     else " -"))
    expr = "60k " + " ".join(parts) + " p"
    rc, out, err = run_dc(dc, expr)
    pi = ("3.141592653589793238462643383279"
          "50288419716939937510")
    check(rc == 0 and out.strip().startswith(
        pi[:42]), "BH-04 pi", out[:60] + err[:100])


def test_dc_features(dc):
    # BH-05/BH-06: 期待値は man dc の定義から
    # 手で作る。1ケース1実行で切り分ける。
    cases = [
        # スタック操作と表示
        ("1 2 3 f", "3\n2\n1\n"),
        ("1 2 3 z p", "3\n"),
        ("1 2 c z p", "0\n"),
        ("5 d * p", "25\n"),
        ("1 2 r f", "1\n2\n"),
        ("1 2 R p", "1\n"),
        ("12345 Z p 1.2300 d Z p R X p", "5\n5\n4\n"),
        ("[hello] Z p X p", "5\n0\n"),
        ("10 3 ~ f", "1\n3\n"),
        # レジスタとレジスタスタック、配列
        ("42 sa la p", "42\n"),
        ("1 Sa 2 Sa La p La p", "2\n1\n"),
        ("7 3:a 9 4:a 3;a p 4;a p 5;a p",
         "7\n9\n0\n"),
        # 文字列実行と条件分岐
        ("[2 3+]x p", "5\n"),
        ("0 1>a [yes]p [no]p", "yes\nno\n"),
        ("1 0>a [yes]p", "yes\n"),
        ("[9]sa 1 2<a la p", "9\n"),
        ("3 3=a [eq]p", "eq\n"),
        ("3 4!=a [ne]p", "ne\n"),
        # else 形: 偽なら次の文字列を実行
        ("1 0>a [yes] [no] p", "no\n"),
        # 入力基数・出力基数・scale
        ("16i FF p Ai 255 16o p", "255\nFF\n"),
        ("8i 17 p Ai 15 8o p", "15\n17\n"),
        ("16i FF.8 p", "255.5000\n"),
        ("10k 1 3/p K p", ".3333333333\n10\n"),
        ("2o 10 p 99o 12345 p", "1010\n1 25 69\n"),
        ("I p O p K p", "10\n10\n0\n"),
        # P と a、コメント
        ("[hi]P 10P", "hi\n"),
        ("65aP [xyz]aP", "Ax"),
        ("2 3+ # comment\np", "5\n"),
        # 比較拡張 G N ( {
        ("3 3 G p 3 4 G p 0 N p 5 N p",
         "1\n0\n1\n0\n"),
        ("5 3 ( p 3 5 ( p 5 5 { p",
         "1\n0\n1\n"),
        # q はマクロを2レベル戻る
        ("[[[deep]p q]x [after]p]x [top]p",
         "deep\ntop\n"),
    ]
    for expr, want in cases:
        rc, out, err = run_dc(dc, expr)
        check(rc == 0 and out == want, "BH-05",
              "%r -> %r want %r %s" % (
                  expr, out, want, err[:100]))


def test_dc_errors(dc, tmp):
    # BH-07: エラー回復、終了状態、上限、! 拒否。
    rc, out, err = run_dc(dc, None,
                          stdin="1 0/p\n2 3+p\n")
    check(rc == 1 and out == "5\n" and err,
          "BH-07 recover", "%d %r" % (rc, out))
    rc, out, err = run_dc(dc, "!echo hi")
    check(rc == 1 and "hi" not in out,
          "BH-07 shell refused")
    for expr in ["1i", "17i", "1o", "100o",
                 "_1k", "100001k", "2 _4 v",
                 "1 1000001 ^ p", "0 0/p",
                 "p", "[unclosed", "1 2 ?"]:
        rc, out, err = run_dc(
            dc, expr, stdin="9p\n")
        # ? は標準入力の1行を実行するので正常。
        if expr.endswith("?"):
            check(rc == 0 and out == "9\n",
                  "BH-07 ?", "%d %r" % (rc, out))
        else:
            check(rc == 1 and err, "BH-07 error",
                  "%r rc=%d" % (expr, rc))
    # ファイルの後は標準入力へ続く (man dc)。
    path = os.path.join(tmp, "prog.dc")
    with open(path, "w") as f:
        f.write("2 3+p\n")
    rc, out, err = run_dc(dc, None, args=[path],
                          stdin="4 5+p\n")
    check(rc == 0 and out == "5\n9\n",
          "BH-07 file then stdin", "%r" % out)
    rc, out, err = run_dc(dc, None,
                          args=["--help"])
    check(rc == 0 and "usage" in out.lower(),
          "BH-07 help", "%r" % out[:60])


def main():
    sys.set_int_max_str_digits(1000000)
    rng = random.Random(20261220)
    with tempfile.TemporaryDirectory() as tmp:
        dc, bt = build(tmp)
        r = subprocess.run([bt], capture_output=True,
                           text=True, timeout=120)
        check(r.returncode == 0 and
              "ALL OK" in r.stdout, "BH-01",
              r.stdout[-200:] + r.stderr[-200:])
        print("kernel:", r.stdout.strip())
        test_random_int(dc, rng)
        test_random_dec(dc, rng)
        test_known(dc)
        test_dc_features(dc)
        test_dc_errors(dc, tmp)
    if fails:
        print("FAIL %d/%d checks" % (fails, checks))
        return 1
    print("ALL OK %d checks" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
