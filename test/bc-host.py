#!/usr/bin/env python3
"""bc-host.py -- bc コマンドの相互運用テスト

自作 bc (userland/own/bc/bc.c + 核
libc/bignum.c + libc/decnum.c) をホストの C
コンパイラで組み、Python の多倍長整数と
Decimal (級数展開の独立モデル) を
ブラックボックスの相手にする。ホストに bc が
あれば POSIX 範囲のスクリプトで出力も比べる
(BC-11)。無ければその旨を出して省く。

ケース ID と根拠:
BC-01 四則と scale 規則 (POSIX Operations。
      入力は固定シードの乱数と境界値)
BC-02 文と制御 (POSIX Grammar。else、
      continue、論理演算、print は拡張)
BC-03 関数定義・再帰・auto・配列引数
      (POSIX Grammar、階乗とフィボナッチ)
BC-04 配列、length/scale/sqrt、last
      (POSIX Operations)
BC-05 ibase/obase 変換とレジスタ検証
      (POSIX Lexical Conventions / Operations)
BC-06 -l の s/c/a/l/e の既知の値
      (POSIX -l 関数仕様。期待値は Decimal の
      級数モデルで作る)
BC-07 大きい数の計算 (Python 整数と比較。
      円周率は a(1)*4 で既知の桁列と比較)
BC-08 エラー回復と上限 (自前判断。man bc)
BC-09 ライブラリファイルと埋め込みの一致、
      j が無いこと (段1の割り切り)
BC-10 ファイル・-e・標準入力の順序と
      終了状態 (POSIX のファイル後の標準入力、
      -e は拡張)
BC-11 ホスト bc との出力比較 (あれば)

使い方: python3 test/bc-host.py
"""
import ast
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from decimal import Decimal, getcontext, ROUND_DOWN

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
    files = {
        "bignum.h": "libc/bignum.h",
        "bignum.c": "libc/bignum.c",
        "decnum.h": "libc/decnum.h",
        "decnum.c": "libc/decnum.c",
        "bc.c": "userland/own/bc/bc.c",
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
    r = subprocess.run(
        [cc, "-O2", "-Wall", "-o",
         os.path.join(tmp, "bc"),
         os.path.join(tmp, "bc.c"),
         os.path.join(tmp, "bignum.c"),
         os.path.join(tmp, "decnum.c")],
        capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        raise SystemExit("host build failed")
    return os.path.join(tmp, "bc")


def run_bc(bc, args=None, stdin=None):
    cmd = [bc] + (args or [])
    r = subprocess.run(cmd, input=stdin,
                       capture_output=True, text=True,
                       timeout=60)
    return r.returncode, r.stdout, r.stderr


def expect(bc, cid, script, want, args=None):
    rc, out, err = run_bc(
        bc, (args or []) + ["-e", script])
    check(rc == 0 and out == want, cid,
          "script=%r rc=%d out=%r want=%r err=%s"
          % (script, rc, out, want, err[:200]))


def fmt_dec(v, scale):
    """dec_format (基数10) と同じ表示。"""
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
    """POSIX bc Operations の scale 規則モデル。"""
    if op in "+-":
        rs = max(sa, sb)
        av = a * 10 ** (rs - sa)
        bv = b * 10 ** (rs - sb)
        return (av + bv if op == "+" else av - bv), rs
    if op == "*":
        rs = min(sa + sb, max(scale, sa, sb))
        return trunc_div(a * b,
                         10 ** (sa + sb - rs)), rs
    if op == "/":
        rs = scale
        return trunc_div(a * 10 ** (sb + rs),
                         b * 10 ** sa), rs
    if op == "%":
        q, qs = dec_op("/", a, sa, b, sb, scale)
        prod, ps = dec_op("*", q, qs, b, sb,
                          max(scale + sb, sa))
        return dec_op("-", a, sa, prod, ps, scale)
    raise ValueError(op)


def bc_num(v, scale):
    sign = "-" if v < 0 else ""
    s = str(abs(v)).rjust(scale + 1, "0")
    if scale:
        s = s[:-scale] + "." + s[-scale:]
    return sign + s


def test_arith(bc, rng):
    # BC-01: 乱数の10進小数で四則・剰余。
    scripts = []
    wants = []
    for _ in range(80):
        sa = rng.randint(0, 8)
        sb = rng.randint(0, 8)
        a = rng.randint(-10 ** 12, 10 ** 12)
        b = rng.randint(-10 ** 9, 10 ** 9)
        if b == 0:
            b = 7
        op = rng.choice(["+", "-", "*", "/", "%"])
        scale = rng.randint(0, 10)
        v, vs = dec_op(op, a, sa, b, sb, scale)
        scripts.append("scale=%d; (%s) %s (%s)"
                       % (scale, bc_num(a, sa), op,
                          bc_num(b, sb)))
        wants.append(fmt_dec(v, vs))
    rc, out, err = run_bc(
        bc, ["-e", "\n".join(scripts)])
    check(rc == 0 and out.splitlines() == wants,
          "BC-01", "rc=%d err=%s" % (rc, err[:200]))
    # 固定の境界: 乗算・べき乗・平方根の scale
    expect(bc, "BC-01",
           "scale=0; 1.50*2.00; scale=5; 1.5*1.5;"
           "2.5^2; scale=2; 2^-3; 0^0; (-2)^3;"
           "scale=0; sqrt(2); scale=10; sqrt(2);"
           "sqrt(1.44); scale=3; 5%3; 5.5%2",
           "3.00\n2.25\n6.25\n.12\n1\n-8\n1\n"
           "1.4142135623\n1.2000000000\n.002\n.000\n")
    expect(bc, "BC-01",
           "-2^2; 2^3^2; 1+2*3^2; (1+2)*3;"
           "10-4-3; 2*-3; !5; !0; 1<2; 2<=2;"
           "3>4; 3>=4; 3==3; 3!=3",
           "4\n512\n19\n9\n3\n-6\n0\n1\n1\n1\n"
           "0\n0\n1\n0\n")


def test_control(bc):
    # BC-02: 代入文は表示しない、式文は表示する
    expect(bc, "BC-02",
           "x=5; x; x+=3; x; x*=2; x; x-=1; x;"
           "x/=4; x; y=x=7; y; x",
           "5\n8\n16\n15\n3\n7\n7\n")
    expect(bc, "BC-02",
           "x=5; x++; x; ++x; x; x--; x; --x; x",
           "5\n6\n7\n7\n7\n6\n5\n5\n")
    expect(bc, "BC-02",
           "if (1) 10 else 20\n"
           "if (0) 10 else 20\n"
           "i=0; while (i<5) { i+=1; "
           "if (i==3) continue; i }\n"
           "for (i=0; i<10; i++) { "
           "if (i==3) break; i }\n"
           "for (;;) { break }\n"
           "1 && 0; 1 || 0; 0 || 5; 2 && 3",
           "10\n20\n1\n2\n4\n5\n0\n1\n2\n"
           "0\n1\n1\n1\n")
    # 短絡評価: 右辺の代入が起きないこと
    expect(bc, "BC-02",
           "x=0; 0 && (x=1); x; 1 || (x=2); x;"
           "1 && (x=3); x",
           "0\n0\n1\n0\n1\n3\n")
    expect(bc, "BC-02",
           '"hi\\n"\n'
           'print "x=", 1+2, "\\n"\n'
           "/* comment\n"
           "   spanning */ 40+2 # tail\n"
           "1 + \\\n"
           "2\n",
           "hi\nx=3\n42\n3\n")
    expect(bc, "BC-02",
           "{ 1; 2 }\n"
           "if (1) { 3; 4 } else { 5 }\n"
           "while (0) 9\n"
           "7",
           "1\n2\n3\n4\n7\n")


def test_functions(bc):
    # BC-03: 再帰 (階乗・フィボナッチ)
    expect(bc, "BC-03",
           "define fact(n) {\n"
           "  if (n <= 1) return (1)\n"
           "  return (n * fact(n - 1))\n"
           "}\n"
           "fact(20); fact(0); fact(1)",
           "2432902008176640000\n1\n1\n")
    expect(bc, "BC-03",
           "define fib(n) {\n"
           "  if (n < 2) return (n)\n"
           "  return (fib(n-1) + fib(n-2))\n"
           "}\n"
           "fib(20)",
           "6765\n")
    # auto とパラメータは大域を隠す
    expect(bc, "BC-03",
           "x=10; y=20\n"
           "define f(x) { auto y; y=x+1; "
           "return (y) }\n"
           "f(5); x; y",
           "6\n10\n20\n")
    # 配列引数は複写 (呼び手は変わらない)
    expect(bc, "BC-03",
           "a[0]=1; a[1]=2; a[2]=3\n"
           "define sum(v[], n) { auto i, s; s=0; "
           "for (i=0; i<n; i++) s+=v[i]; "
           "v[0]=99; return (s) }\n"
           "sum(a[], 3); a[0]",
           "6\n1\n")
    # 変数・配列・関数は別名前空間
    expect(bc, "BC-03",
           "define f(x) { return (x+1) }\n"
           "f=10; f[0]=20; f; f[0]; f(1)",
           "10\n20\n2\n")
    # return の値なし、再定義
    expect(bc, "BC-03",
           "define g() { return }\n"
           "g()\n"
           "define g() { return (42) }\n"
           "g()",
           "0\n42\n")
    # return (f()) の形と動的束縛
    expect(bc, "BC-03",
           "define g() { return (x) }\n"
           "define f() { auto x; x=42; "
           "return (g()) }\n"
           "x=1; f(); x",
           "42\n1\n")
    # 式文は関数の中でも表示する
    expect(bc, "BC-03",
           "define h(x) { x*2; return (x) }\n"
           "h(21)",
           "42\n21\n")


def test_arrays_builtins(bc):
    # BC-04
    expect(bc, "BC-04",
           "a[3]=7; a[3]; a[0]; a[100]; "
           "length(a[]); a[3]++; a[3]; "
           "i=1; a[i+2]",
           "7\n0\n0\n4\n7\n8\n8\n")
    expect(bc, "BC-04",
           "length(0); length(123.4500); "
           "length(.001); length(-99); "
           "scale(1.2300); scale(5); "
           "scale=4; scale(1/3); sqrt(16); "
           "scale=0; sqrt(10)",
           "1\n7\n1\n2\n4\n0\n4\n4.0000\n3\n")
    expect(bc, "BC-04",
           "40+2; last; .; .+1; last",
           "42\n42\n42\n43\n43\n")
    expect(bc, "BC-04",
           "scale; ibase; obase",
           "0\n10\n10\n")


def test_bases(bc):
    # BC-05: ibase は解析時点で変換する。
    # 文を分ければ ibase=16 の後の FF は255。
    expect(bc, "BC-05",
           "ibase=16; FF; ibase=A; 10",
           "255\n10\n")
    expect(bc, "BC-05",
           "ibase=2; 1010; ibase=A; obase=2; 10;"
           "obase=16; 255; obase=10; 255",
           "10\n1010\nFF\n255\n")
    expect(bc, "BC-05",
           "obase=8; 64; obase=99; 12345; "
           "obase=10; 1.5",
           "100\n1 25 69\n1.5\n")
    expect(bc, "BC-05",
           "scale=2.9; scale; scale=0; "
           "ibase=10.9; ibase",
           "2\n10\n")
    for script in ["ibase=1", "ibase=17",
                   "obase=1", "obase=100",
                   "scale=-1", "scale=100001"]:
        rc, out, err = run_bc(bc, ["-e", script])
        check(rc == 1 and err != "", "BC-05",
              "script=%r rc=%d" % (script, rc))


def datan(x):
    """Decimal の arctan (半角公式+級数)。"""
    n = 0
    while abs(x) > Decimal("0.2"):
        x = x / (1 + (1 + x * x).sqrt())
        n += 1
    term = x
    total = x
    k = 1
    sign = -1
    while True:
        term = term * x * x
        add = term / (2 * k + 1)
        total += sign * add
        if abs(add) < Decimal(10) ** -70:
            break
        sign = -sign
        k += 1
    return total * (2 ** n)


def dsin_cos(x, want_sin):
    pi = 4 * datan(Decimal(1))
    x = x % (2 * pi)
    if x > pi:
        x -= 2 * pi
    if want_sin:
        term = x
        total = x
        n = 1
    else:
        term = Decimal(1)
        total = Decimal(1)
        n = 0
    sign = -1
    while True:
        term = term * x * x / ((n + 1) * (n + 2))
        total += sign * term
        if abs(term) < Decimal(10) ** -70:
            break
        sign = -sign
        n += 2
    return total


def trunc_str(v, scale):
    """Decimal を scale 桁で切り捨て、
    bc の表示形 (先頭ゼロ無し) にする。"""
    q = Decimal(1).scaleb(-scale)
    v = v.quantize(q, rounding=ROUND_DOWN)
    s = format(v, "f")
    if s.startswith("0."):
        s = s[1:]
    elif s.startswith("-0."):
        s = "-" + s[2:]
    return s


def test_library(bc):
    # BC-06: -l の既定 scale は20
    getcontext().prec = 80
    cases = [
        ("s(1)", dsin_cos(Decimal(1), True)),
        ("c(1)", dsin_cos(Decimal(1), False)),
        ("a(1)", datan(Decimal(1))),
        ("l(2)", Decimal(2).ln()),
        ("e(1)", Decimal(1).exp()),
        ("s(-3)", dsin_cos(Decimal(-3), True)),
        ("c(100)", dsin_cos(Decimal(100), False)),
        ("a(-100)", datan(Decimal(-100))),
        ("l(.001)", Decimal("0.001").ln()),
        ("e(-5)", Decimal(-5).exp()),
        ("e(10)", Decimal(10).exp()),
        ("l(12345)", Decimal(12345).ln()),
    ]
    script = "; ".join(c[0] for c in cases)
    want = "".join(trunc_str(c[1], 20) + "\n"
                   for c in cases)
    expect(bc, "BC-06", "scale; " + script +
           "; scale", "20\n" + want + "20\n",
           args=["-l"])
    # scale=50 でも桁が合うこと
    cases50 = [
        ("s(1)", dsin_cos(Decimal(1), True)),
        ("a(10)", datan(Decimal(10))),
        ("l(10)", Decimal(10).ln()),
        ("e(2)", Decimal(2).exp()),
    ]
    script = "scale=50; " + "; ".join(
        c[0] for c in cases50)
    want = "".join(trunc_str(c[1], 50) + "\n"
                   for c in cases50)
    expect(bc, "BC-06", script, want, args=["-l"])
    expect(bc, "BC-06",
           "s(0); c(0); a(0); l(1); e(0)",
           ".00000000000000000000\n"
           "1.00000000000000000000\n"
           ".00000000000000000000\n"
           ".00000000000000000000\n"
           "1.00000000000000000000\n",
           args=["-l"])
    # 定義域の外はエラー
    rc, out, err = run_bc(bc, ["-l", "-e", "l(0)"])
    check(rc == 1 and "positive" in out,
          "BC-06", "rc=%d out=%r" % (rc, out))


def test_big(bc, rng):
    # BC-07: 大きい整数の四則 (Python と比較)
    scripts = []
    wants = []
    for _ in range(30):
        a = rng.randint(10 ** 200, 10 ** 500)
        b = rng.randint(10 ** 100, 10 ** 300)
        if rng.random() < 0.3:
            a = -a
        op = rng.choice(["+", "-", "*", "/", "%"])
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
        scripts.append("(%d) %s (%d)" % (a, op, b))
        wants.append(str(w))
    rc, out, err = run_bc(
        bc, ["-e", "\n".join(scripts)])
    check(rc == 0 and out.splitlines() == wants,
          "BC-07", "rc=%d err=%s" % (rc, err[:200]))
    import math
    expect(bc, "BC-07",
           "define fact(n) { auto r, i; r=1; "
           "for (i=2; i<=n; i++) r*=i; "
           "return (r) }\n"
           "fact(100); 2^1000",
           str(math.factorial(100)) + "\n" +
           str(2 ** 1000) + "\n")
    # 円周率の桁 (a(1)*4、scale=50)
    getcontext().prec = 80
    pi = 4 * datan(Decimal(1))
    expect(bc, "BC-07",
           "scale=55; x=4*a(1); scale=50; x/1",
           trunc_str(pi, 50) + "\n", args=["-l"])


def test_errors(bc):
    # BC-08: 標準入力では行を捨てて続ける
    rc, out, err = run_bc(
        bc, stdin="1/0\n2+3\n@\n4+5\n")
    check(rc == 1 and out == "5\n9\n" and
          err.count("bc") >= 0 and
          "divide by zero" in err, "BC-08",
          "rc=%d out=%r err=%r" % (rc, out, err))
    # 同じ行の残りも捨てる
    rc, out, err = run_bc(
        bc, stdin="1/0; 99\n7\n")
    check(rc == 1 and out == "7\n", "BC-08",
          "rc=%d out=%r" % (rc, out))
    # 構文エラーから回復する
    rc, out, err = run_bc(
        bc, stdin="1 +\n2\n3+4\n")
    # 1 + の次行の2は継続として読むため 3、次に7
    check(rc == 0 and out == "3\n7\n", "BC-08",
          "rc=%d out=%r err=%r" % (rc, out, err))
    rc, out, err = run_bc(
        bc, stdin="define f( {\n9\n")
    check(rc == 1 and out == "9\n", "BC-08",
          "rc=%d out=%r err=%r" % (rc, out, err))
    # -e ではその入力を中止する
    rc, out, err = run_bc(
        bc, ["-e", "1; 1/0; 2"])
    check(rc == 1 and out == "1\n", "BC-08",
          "rc=%d out=%r" % (rc, out))
    # 未定義関数・引数数・平方根・添字・指数
    for script in ["nosuch(1)", "sqrt(-1)",
                   "a[-1]", "a[10001]",
                   "2^1000001", "break",
                   "return (1)", "1 2",
                   "define f(x) { return (x) }; "
                   "f(1,2)"]:
        rc, out, err = run_bc(bc, ["-e", script])
        check(rc == 1 and err != "", "BC-08",
              "script=%r rc=%d out=%r"
              % (script, rc, out))
    # 再帰の深さ上限で止まる (落ちない)
    rc, out, err = run_bc(
        bc, ["-e",
             "define f() { return (f()) }; f()"])
    check(rc == 1 and "too deep" in err,
          "BC-08", "rc=%d err=%r" % (rc, err))
    # quit は全体を止める
    rc, out, err = run_bc(
        bc, stdin="1\nquit\n2\n")
    check(rc == 0 and out == "1\n", "BC-08",
          "rc=%d out=%r" % (rc, out))


def test_library_file(bc, tmp):
    # BC-09: bc.library と埋め込みが同じ本文
    with open(os.path.join(
            ROOT, "userland/own/bc/bc.library")) as f:
        lib = f.read()
    with open(os.path.join(
            ROOT, "userland/own/bc/bc.c")) as f:
        src = f.read()
    m = re.search(
        r"BC_LIBRARY_BEGIN(.*?)BC_LIBRARY_END",
        src, re.S)
    check(m is not None, "BC-09", "markers")
    embedded = "".join(
        ast.literal_eval(s)
        for s in re.findall(r'"(?:[^"\\]|\\.)*"',
                            m.group(1)))
    check(embedded == lib, "BC-09",
          "embedded library differs")
    # ファイルを手で読んでも同じ結果
    path = os.path.join(
        ROOT, "userland/own/bc/bc.library")
    rc, out, err = run_bc(
        bc, [path], stdin="scale=20; s(1); e(1)\n")
    rc2, out2, err2 = run_bc(
        bc, ["-l", "-e", "s(1); e(1)"])
    check(rc == 0 and out == out2, "BC-09",
          "rc=%d out=%r out2=%r err=%s"
          % (rc, out, out2, err[:200]))
    # j は段1では無い
    rc, out, err = run_bc(bc, ["-l", "-e", "j(0,1)"])
    check(rc == 1 and "undefined" in err,
          "BC-09", "rc=%d err=%r" % (rc, err))


def test_io(bc, tmp):
    # BC-10: ファイルの後は標準入力へ続く
    p1 = os.path.join(tmp, "one.bc")
    with open(p1, "w") as f:
        f.write("x=40\n")
    rc, out, err = run_bc(bc, [p1], stdin="x+2\n")
    check(rc == 0 and out == "42\n", "BC-10",
          "rc=%d out=%r err=%s" % (rc, out, err))
    # ファイル中の quit で標準入力へ進まない
    with open(p1, "w") as f:
        f.write("1\nquit\n2\n")
    rc, out, err = run_bc(bc, [p1], stdin="3\n")
    check(rc == 0 and out == "1\n", "BC-10",
          "rc=%d out=%r" % (rc, out))
    # ファイルのエラーはそのファイルを中止し、
    # 次の入力へ進む
    with open(p1, "w") as f:
        f.write("1\n1/0\n2\n")
    rc, out, err = run_bc(bc, [p1], stdin="3\n")
    check(rc == 1 and out == "1\n3\n", "BC-10",
          "rc=%d out=%r" % (rc, out))
    # -e だけでは標準入力へ続かない
    rc, out, err = run_bc(
        bc, ["-e", "1"], stdin="2\n")
    check(rc == 0 and out == "1\n", "BC-10",
          "rc=%d out=%r" % (rc, out))
    # - は標準入力
    rc, out, err = run_bc(bc, ["-"], stdin="5\n")
    check(rc == 0 and out == "5\n", "BC-10",
          "rc=%d out=%r" % (rc, out))
    # 無いファイル・知らないオプション・-h
    rc, out, err = run_bc(
        bc, [os.path.join(tmp, "nope.bc")],
        stdin="")
    check(rc == 1 and "cannot open" in err,
          "BC-10", "rc=%d err=%r" % (rc, err))
    rc, out, err = run_bc(bc, ["-z"])
    check(rc == 1, "BC-10", "rc=%d" % rc)
    rc, out, err = run_bc(bc, ["-h"])
    check(rc == 0 and "usage" in out,
          "BC-10", "rc=%d out=%r" % (rc, out))


def test_host_bc(bc):
    # BC-11: ホスト bc があれば POSIX 範囲で比較
    host = shutil.which("bc")
    if host is None:
        print("note: BC-11 skipped "
              "(no host bc; Python is the oracle)")
        return
    scripts = [
        "scale=2; 1/3; 2^10; sqrt(2)\n",
        "define f(n) { if (n<=1) return (1); "
        "return (n*f(n-1)) }\nf(10)\n",
        "for (i=0; i<5; i++) i*i\n",
    ]
    for script in scripts:
        r = subprocess.run([host], input=script,
                           capture_output=True,
                           text=True, timeout=60)
        rc, out, err = run_bc(bc, stdin=script)
        check(out == r.stdout, "BC-11",
              "script=%r ours=%r host=%r"
              % (script, out, r.stdout))
    r = subprocess.run([host, "-l"],
                       input="s(1); e(1)\n",
                       capture_output=True, text=True,
                       timeout=60)
    rc, out, err = run_bc(bc, ["-l"],
                          stdin="s(1); e(1)\n")
    check(out == r.stdout, "BC-11",
          "ours=%r host=%r" % (out, r.stdout))


def main():
    rng = random.Random(20261220)
    with tempfile.TemporaryDirectory() as tmp:
        bc = build(tmp)
        test_arith(bc, rng)
        test_control(bc)
        test_functions(bc)
        test_arrays_builtins(bc)
        test_bases(bc)
        test_library(bc)
        test_big(bc, rng)
        test_errors(bc)
        test_library_file(bc, tmp)
        test_io(bc, tmp)
        test_host_bc(bc)
    print("bc-host: %d checks, %d fails"
          % (checks, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
