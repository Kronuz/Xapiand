#!/usr/bin/env python3
"""query-fixed-cost A2 (N8): each change's cut as per-stage stamp deltas, with an A/A beside them, and the wall's.

  delta.py OUT

OUT holds stamp3.sh's passes, `<arm>-<pass>.json`. Probe arms (stamps): pb (the probe at the base), pb2 (the same
binary again: the A/A), pa (the probe over the changes). Wall arms (no stamps): sb, sb2 (A/A), sa. Per class:

1. The wall, p50 and p99 (us, median of the passes [range]): sa - sb against sb2 - sb, the no-regression check.
2. The stages each change acts on, as the mean over each pass's p40-p60 wall band (us, median of the passes): pa - pb
   is the change's cut, pb2 - pb the run's own noise.
3. The QueryDSL and prepare sub-steps (N11), the same way.
"""

from __future__ import annotations

import statistics
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
import median as md  # noqa: E402
import stampread as sr  # noqa: E402

CHANGES = [
    ("1: header replay (process_header)", ("X_HDL>X_HDRS",)),
    ("1: routing (url_resolve, the default Accept set, the route table)", ("X_HDRS>X_DISP",)),
    ("2: gates and records", ("X_EXP>X_GATE",)),
    ("3: latency summary", ("X_SER>X_METRIC",)),
    ("4: resolve", ("X_GATE>X_RES",)),
]
N11 = [
    ("schema -> other indexes' stop words", ("M_SCHEMA>M_STOP",)),
    ("QueryDSL made, the body's sorter", ("M_STOP>M_QDSL",)),
    ("query object taken or made", ("M_QDSL>M_MKQ",)),
    ("mlt::resolve", ("M_MKQ>M_MLT",)),
    ("get_query (and similar)", ("M_MLT>M_DSL",)),
    ("offset, limit, sorter, collapse", ("M_DSL>M_CALL",)),
    ("engine::prepare", ("M_CALL>M_PREP",)),
]


def band_means(doc: dict[str, Any], cls: str) -> tuple[dict[str, float], int]:
    """Per gap, the mean over the requests whose wall sits in the pass's p40-p60 band."""
    reqs = [r for r in sr.requests_with_stamps(doc) if r["cls"] == cls]
    walls = [r["ns"] / 1e3 for r in reqs]
    if not walls:
        return {}, 0
    lo, hi = sr.pct(walls, 40), sr.pct(walls, 60)
    tot: dict[str, float] = defaultdict(float)
    n = 0
    for r in reqs:
        if not lo <= r["ns"] / 1e3 <= hi:
            continue
        g = sr.gaps_of(r)
        if not g:
            continue
        n += 1
        for k, v in g.items():
            tot[k] += v
    return {k: v / max(n, 1) for k, v in tot.items()}, n


def walls(doc: dict[str, Any], cls: str, p: float) -> float | None:
    v = [r["ns"] / 1e3 for r in doc["requests"] if r["cls"] == cls]
    return sr.pct(v, p) if v else None


def mr(v: list[float]) -> str:
    return f"{statistics.median(v):.1f} [{min(v):.1f}-{max(v):.1f}]" if v else "-"


def med(v: list[float]) -> float | None:
    return statistics.median(v) if v else None


def diff(a: float | None, b: float | None) -> str:
    return "-" if a is None or b is None else f"{a - b:+.1f}"


def main() -> int:
    out = sys.argv[1]
    docs = md.load(out)
    classes = list(dict.fromkeys(r["cls"] for d in next(iter(docs.values())) for r in d["requests"]))
    print(f"## {out}\n\narms: {', '.join(f'{a} ({len(v)} passes)' for a, v in docs.items())}\n")
    wall_arms = [a for a in ("sb", "sb2", "sa") if a in docs]
    if wall_arms:
        print("### Wall (us, median of passes [range]): p50, p99\n")
        print("| class | " + " | ".join(f"{a} p50 | {a} p99" for a in wall_arms) + " | sa - sb p50 | sb2 - sb p50 | sa - sb p99 | sb2 - sb p99 |")
        print("|---|" + "---|---|" * len(wall_arms) + "---|---|---|---|")
        for cls in classes:
            cells, m = [], {}
            for a in wall_arms:
                for p in (50, 99):
                    v = [x for x in (walls(d, cls, p) for d in docs[a]) if x is not None]
                    cells.append(mr(v))
                    m[(a, p)] = med(v)
            d = [diff(m.get(("sa", p)), m.get(("sb", p))) + " | " + diff(m.get(("sb2", p)), m.get(("sb", p))) for p in (50, 99)]
            print(f"| {cls} | " + " | ".join(cells) + " | " + " | ".join(d) + " |")
        print()
    probe_arms = [a for a in ("pb", "pb2", "pa") if a in docs]
    if not probe_arms:
        return 0
    for title, rows in (("Each change's stage", CHANGES), ("QueryDSL and prepare, sub-steps (N11)", N11)):
        print(f"### {title}: us per request at the p40-p60 band (median of passes [range])\n")
        for cls in classes:
            per = {a: [band_means(d, cls) for d in docs[a]] for a in probe_arms}
            if not any(n for a in probe_arms for _, n in per[a]):
                continue
            print(f"#### {cls} (band requests per pass: " + ", ".join(f"{a} {[n for _, n in per[a]]}" for a in probe_arms) + ")\n")
            print("| stage | " + " | ".join(probe_arms) + " | pa - pb (the cut) | pb2 - pb (A/A) |")
            print("|---|" + "---|" * len(probe_arms) + "---|---|")
            for name, keys in rows:
                vals = {a: [sum(g.get(k, 0.0) for k in keys) for g, n in per[a] if n] for a in probe_arms}
                if not any(any(v) for v in vals.values()):
                    continue
                m = {a: med(vals[a]) for a in probe_arms}
                print(f"| {name} | " + " | ".join(mr(vals[a]) for a in probe_arms) + f" | {diff(m.get('pa'), m.get('pb'))} | {diff(m.get('pb2'), m.get('pb'))} |")
            print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
