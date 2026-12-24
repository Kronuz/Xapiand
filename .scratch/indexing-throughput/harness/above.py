"""above.py SAMPLE FRAME [UP]: sums macOS `sample` samples of the outermost FRAME nodes by their ancestor UP levels up."""

import re
import sys

path, frame = sys.argv[1], sys.argv[2]
up = int(sys.argv[3]) if len(sys.argv) > 3 else 1
rx = re.compile(r"^([\s+!:|]*)(\d+)\s+(.*?)\s+\(in ([^)]*)\)")
sums: dict[str, int] = {}
path_stack: list[tuple[int, str, bool]] = []  # (indent, name, inside FRAME)
with open(path, errors="replace") as fh:
    lines = fh.read().splitlines()
for ln in lines:
    m = rx.match(ln)
    if not m:
        continue
    ind, n, name = (
        len(m.group(1)),
        int(m.group(2)),
        re.sub(r"\(.*", "", m.group(3))[:100],
    )
    while path_stack and ind <= path_stack[-1][0]:
        path_stack.pop()
    inside = bool(path_stack) and path_stack[-1][2]
    if frame in name and not inside:
        anc = path_stack[-up][1] if len(path_stack) >= up else "?"
        sums[anc] = sums.get(anc, 0) + n
        inside = True
    path_stack.append((ind, name, inside))
for k, v in sorted(sums.items(), key=lambda kv: -kv[1])[:12]:
    print(f"{v:6d}  {k}")
