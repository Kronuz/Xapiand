"""under.py SAMPLE FRAME [DEPTH]: sums macOS `sample` call-tree children (DEPTH levels) under every FRAME node."""

import re
import sys

path, frame = sys.argv[1], sys.argv[2]
depth = int(sys.argv[3]) if len(sys.argv) > 3 else 1
rx = re.compile(r"^([\s+!:|]*)(\d+)\s+(.*?)\s+\(in ([^)]*)\)")
sums: dict[tuple[int, str], int] = {}
total = 0
stack: list[int] = []  # indent of the active FRAME node
with open(path, errors="replace") as fh:
    lines = fh.read().splitlines()
for ln in lines:
    m = rx.match(ln)
    if not m:
        continue
    ind, n, name = len(m.group(1)), int(m.group(2)), m.group(3)
    while stack and ind <= stack[-1]:
        stack.pop()
    if stack:
        base = stack[0]
        # child levels counted by indent steps of 2
        lvl = (ind - base) // 2
        if 1 <= lvl <= depth:
            key = (lvl, re.sub(r"\(.*", "", name)[:110])
            sums[key] = sums.get(key, 0) + n
    if frame in name and not stack:
        stack.append(ind)
        total += n
print(f"{frame}: {total}")
for (lvl, name), n in sorted(sums.items(), key=lambda kv: -kv[1]):
    if n * 100 >= total:
        print(f"  {'  ' * (lvl - 1)}{n:6d}  {name}")
