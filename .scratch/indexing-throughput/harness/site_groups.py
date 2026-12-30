"""site_groups.py SITES [TOP]: counts.sh's sites.txt as short names, grouped by stage, per document."""

import re
import sys


def short(sym: str) -> str:
    sym = re.sub(r" \(in xapiand\)", "", sym)
    off = re.search(r" \+ (\d+)$", sym)
    sym = sym[: off.start()] if off else sym
    out, depth = [], 0
    for ch in sym:  # drop template arguments and parameter lists
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        elif depth == 0:
            out.append(ch)
    s = "".join(out).replace("std::__1::", "").strip()
    s = s.split(" ")[-1] if " " in s else s
    return f"{s}+{off.group(1)}" if off else s


STAGES = [
    (
        "StrataDocument build",
        r"StrataDocument::|engine::Document::field|Document::add_|positions_into",
    ),
    (
        "MsgPack tree",
        r"_init_map|MsgPack::Body|__hash_table.*MsgPack|pair<MsgPack|MsgPack::serialize",
    ),
    ("msgpack zone", r"msgpack::v1::zone|msgpack::v1::unpack"),
    ("write buffer append", r"append_write"),
    ("apply (group)", r"apply_entry|consensus::"),
    ("merges", r"::merge\b|merge\(|merge_"),
    ("Data record", r"Data::|Locator"),
    ("string copies", r"basic_string"),
]


def main() -> None:
    path, top = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 25
    with open(path) as fh:
        lines = fh.read().splitlines()
    head = lines[0]
    rows = []
    for ln in lines[1:]:
        if ln.startswith("# by site and caller"):
            break
        m = re.match(r"\s*([\d.]+)\s+(\d+)\s+(.*)$", ln)
        if m:
            rows.append((float(m.group(1)), int(m.group(2)), m.group(3)))
    print(head)
    total = float(head.split()[-1])
    groups: dict[str, float] = {}
    for calls, _, sym in rows:
        g = next((n for n, rx in STAGES if re.search(rx, sym)), "other listed")
        groups[g] = groups.get(g, 0.0) + calls
    listed = sum(groups.values())
    for n, v in sorted(groups.items(), key=lambda kv: -kv[1]):
        print(f"  {v:7.1f}  {n}")
    print(f"  {total - listed:7.1f}  unlisted (below the top 60)")
    for calls, size, sym in rows[:top]:
        print(f"{calls:7.2f} {size:7d}  {short(sym)}")


main()
