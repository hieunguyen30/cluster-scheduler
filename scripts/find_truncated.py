#!/usr/bin/env python3
"""Flag script lines that probably lost a trailing 'r' (see docs/BUGS.md, 2026-11-02 sed bug).

A line is suspicious if its last token T (letters/digits/_) is such that T + "r" occurs as a token
somewhere in the scripts, while T itself is not a token anywhere else. Also flags lines ending in
'=', '[' or '(' followed by nothing, which is where a lost one-letter name 'r' would show.
"""
import glob
import re

files = sorted(glob.glob("scripts/*.sh") + glob.glob("scripts/*.py"))
text = {f: open(f).read().splitlines() for f in files}
tokens = {}
for f, lines in text.items():
    for line in lines:
        for t in re.findall(r"[A-Za-z_][A-Za-z0-9_]*", line):
            tokens[t] = tokens.get(t, 0) + 1
hits = 0
for f, lines in text.items():
    for i, line in enumerate(lines, 1):
        m = re.search(r"([A-Za-z_][A-Za-z0-9_]*)$", line)
        if m:
            t = m.group(1)
            if tokens.get(t + "r", 0) > 0 and tokens.get(t, 0) <= 1:
                print(f"{f}:{i}: ends with '{t}' ('{t}r' exists elsewhere): {line.strip()[:100]}")
                hits += 1
        if re.search(r"(=|\[|\() ?$", line) and not line.rstrip().endswith(("(", "[")):
            print(f"{f}:{i}: ends with an operator: {line.strip()[:100]}")
            hits += 1
print(f"suspicious lines: {hits}")
