#!/usr/bin/env python3
# test-select.py -- test.sh の部分実行 (節の選択)。
# 設計は doc/test-selection.md。
#
#   ./test.sh --list            節の見出し一覧
#   ./test.sh --only v69        見出しに一致する節だけ (+ 依存する節)
#   ./test.sh --only v69 段6    複数指定は和集合
#
# test.sh の先頭から委譲される。直接
# `python3 test-select.py --only v69` でもよい。
# 仕組み: test.sh を見出しで節に割り、関数は前文へ
# 巻き上げ、$TMP ファイルと RISCV_CC の依存を
# 自動検出して作り手の節を一緒に実行する。

import os
import re
import subprocess
import sys

HDR = re.compile(r"^# --- (.+) ---$")
FUNC = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*)\(\) \{$")
TMPREF = re.compile(r"\$TMP/([A-Za-z0-9_.-]+)")
TRACKED_VARS = ["RISCV_CC"]


def split_sections(lines):
    """前文と節の並び [(見出し, 開始行, [行])] に割る"""
    prelude = []
    sections = []
    cur = None
    for i, ln in enumerate(lines, 1):
        m = HDR.match(ln)
        if m:
            cur = (m.group(1), i, [ln])
            sections.append(cur)
        elif cur is None:
            prelude.append(ln)
        else:
            cur[2].append(ln)
    return prelude, sections


def extract_functions(body):
    """本文から関数定義を取り出す [(名前, [行])]。
    定義は行頭の `名前() {` から、行頭の `}` まで"""
    funcs = []
    i = 0
    while i < len(body):
        m = FUNC.match(body[i])
        if m:
            j = i + 1
            while j < len(body) and body[j] != "}":
                j += 1
            if j < len(body):
                funcs.append((m.group(1), body[i:j + 1]))
                i = j + 1
                continue
        i += 1
    return funcs


def creates_file(line, fname):
    """その行が $TMP/<fname> を作る (書き込む) か。
    pat は部分文字列として探すので re.escape しない
    (エスケープすると '.' が '\\.' になり一致しない)"""
    pat = '"$TMP/' + fname + '"'
    if ("> " + pat) in line or (">> " + pat) in line:
        return True
    if ("-o " + pat) in line:
        return True
    if line.lstrip().startswith("cp ") and \
            line.rstrip().endswith(pat):
        return True
    if ("mkdir" in line and pat in line):
        return True
    return False


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    src_path = os.path.join(here, "test.sh")
    with open(src_path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    prelude, sections = split_sections(lines)
    total = len(sections)

    args = sys.argv[1:]
    if args and args[0] == "--list":
        for k, (title, start, _body) in enumerate(sections, 1):
            print(f"{k:3d} (line {start:4d}): {title}")
        print(f"全 {total} 節")
        return 0
    if not args or args[0] != "--only" or len(args) < 2:
        print("usage: test-select.py --list | --only <語>...",
              file=sys.stderr)
        return 2
    patterns = args[1:]

    selected = set()
    for pat in patterns:
        hits = [k for k, (t, _s, _b) in enumerate(sections)
                if pat in t]
        if not hits:
            print(f"test-select: 見出しに '{pat}' を含む節が無い "
                  f"(--list で一覧が見られる)", file=sys.stderr)
            return 2
        selected.update(hits)

    # 関数の巻き上げ: 全節の定義を集める
    funcs = {}          # 名前 -> [行]
    func_files = {}     # 名前 -> その本体が読む $TMP ファイル
    for _title, _start, body in sections:
        for name, flines in extract_functions(body):
            funcs.setdefault(name, flines)
            refs = set()
            for ln in flines:
                refs.update(TMPREF.findall(ln))
            func_files[name] = refs
    prelude_refs = set()
    for ln in prelude:
        prelude_refs.update(TMPREF.findall(ln))

    # $TMP ファイルの作り手 (1節だけが作るものだけを依存対象に)
    creators = {}
    multi = set()
    for k, (_title, _start, body) in enumerate(sections):
        made = set()
        for ln in body:
            for fname in TMPREF.findall(ln):
                if creates_file(ln, fname):
                    made.add(fname)
        for fname in made:
            if fname in creators and creators[fname] != k:
                multi.add(fname)
            creators.setdefault(fname, k)
    for fname in multi:
        del creators[fname]
    for fname in prelude_refs:
        creators.pop(fname, None)

    # 変数の作り手 (代入する節)
    var_creator = {}
    for var in TRACKED_VARS:
        for k, (_title, _start, body) in enumerate(sections):
            if any(re.search(r"(^|\s)" + var + r"=", ln)
                   for ln in body):
                var_creator[var] = k
                break

    # 節 -> 依存する節
    deps = {}
    for k, (_title, _start, body) in enumerate(sections):
        d = set()
        text = "\n".join(body)
        refs = set()
        for ln in body:
            refs.update(TMPREF.findall(ln))
        # 関数経由の参照も足す
        for name, frefs in func_files.items():
            if re.search(r"(^|\s)" + re.escape(name) + r"(\s|$)",
                         text):
                refs.update(frefs)
        for fname in refs:
            c = creators.get(fname)
            if c is not None and c != k:
                d.add(c)
        for var in TRACKED_VARS:
            if re.search(r"\$\{?" + var + r"\b", text) or \
               re.search(r"\[\s+-n\s+\"\$" + var, text) or \
               (var + ':-') in text or (var + '-') in text:
                c = var_creator.get(var)
                if c is not None and c != k:
                    d.add(c)
        deps[k] = d

    # 推移的に閉じる
    chosen = set(selected)
    stack = list(selected)
    while stack:
        k = stack.pop()
        for d in deps.get(k, ()):
            if d not in chosen:
                chosen.add(d)
                stack.append(d)
    order = sorted(chosen)
    added = [k for k in order if k not in selected]

    print("test-select: 実行する節:")
    for k in order:
        mark = "" if k in selected else " (依存で追加)"
        print(f"  - {sections[k][0]}{mark}")

    # 組み立て: 前文 + 巻き上げた関数 + 選ばれた節
    out = list(prelude)
    out.append("")
    out.append("# --- test-select が巻き上げた関数定義 ---")
    seen = set()
    for _title, _start, body in sections:
        for name, flines in extract_functions(body):
            if name not in seen:
                seen.add(name)
                out.extend(flines)
                out.append("")
    for k in order:
        for ln in sections[k][2]:
            if ln.strip() == 'echo "PASS"':
                continue  # 全体実行の締めは部分実行では出さない
            out.append(ln)
    out.append(f'echo "PARTIAL PASS ({len(order)}/{total} 節)"')
    out.append("")

    run_path = os.path.join(here, ".test-select-run.sh")
    with open(run_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    rc = subprocess.call(["bash", run_path])
    if rc == 0:
        os.unlink(run_path)
    else:
        print(f"test-select: 失敗。組み立てたスクリプトは "
              f"{run_path} に残した", file=sys.stderr)
    return rc


if __name__ == "__main__":
    sys.exit(main())
