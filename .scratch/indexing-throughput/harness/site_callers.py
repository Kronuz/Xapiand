"""site_callers.py SITES PATTERN: the caller rows of sites matching PATTERN, short names."""

import re
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])


def short(sym: str) -> str:
    sym = re.sub(r" \(in xapiand\)", "", sym)
    off = re.search(r" \+ (\d+)$", sym)
    sym = sym[: off.start()] if off else sym
    out, depth = [], 0
    for ch in sym:
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        elif depth == 0:
            out.append(ch)
    s = "".join(out).replace("std::__1::", "").strip()
    s = s.split(" ")[-1] if " " in s else s
    return f"{s}+{off.group(1)}" if off else s


with open(sys.argv[1]) as fh:
    lines = fh.read().splitlines()
start = next(i for i, ln in enumerate(lines) if ln.startswith("# by site and caller"))
for ln in lines[start + 1 :]:
    m = re.match(r"\s*([\d.]+)\s+(.*?)  <-  (.*)$", ln)
    if m and re.search(sys.argv[2], m.group(2)):
        print(f"{float(m.group(1)):7.2f}  {short(m.group(2))}  <-  {short(m.group(3))}")
