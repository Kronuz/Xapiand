#!/usr/bin/env python3
"""query-fixed-cost r4/r5: delta.py's tables (the wall; each change's stage, change 5's added; the N11 sub-steps), then
every stage of stampread.STAGES for pa - pb beside pb2 - pb, so change 6 (the floor's not-found path) shows too.
r5 adds the pre-stated readings (architecture review Xapiand:6b77e9b8d, section 3 item 6):
  stage: a cut is proved when pb - pa for the stage exceeds |pb2 - pb| (medians of the passes, same job).
  wall: per class and percentile, over the four passes paired by pass: a regression is flagged when sa - sb is
  positive in all four and its median exceeds the A/A's largest |sb2 - sb|; a flagged cell repeats once in a new
  job before it counts. The mirror (negative in all four, beyond the A/A) reads "faster".

  delta4.py OUT
"""

from __future__ import annotations

import sys
from collections import defaultdict
from typing import Any

sys.path.insert(
    0,
    "/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost",
)
import delta as dl
import median as md
import stampread as sr

dl.CHANGES.append(
    (
        "5: schema (the Schema shared per schema version)",
        ("X_OPEN>D_SCHEMA", "X_BODY>M_SCHEMA"),
    )
)


def stage_means(doc: dict[str, Any], cls: str) -> tuple[dict[str, float], int]:
    gaps, n = dl.band_means(doc, cls)
    out: dict[str, float] = defaultdict(float)
    for k, v in gaps.items():
        out[sr.stage_of(k)] += v
    out["total (stamped gaps)"] = sum(gaps.values())
    return out, n


def stage_verdict(pa: float | None, pb: float | None, pb2: float | None) -> str:
    if pa is None or pb is None or pb2 is None:
        return "-"
    return "cut proved" if pb - pa > abs(pb2 - pb) else "no cut"


def wall_rule(docs: dict[str, list[dict[str, Any]]], classes: list[str]) -> None:
    if not all(a in docs for a in ("sb", "sb2", "sa")):
        return
    n = min(len(docs[a]) for a in ("sb", "sb2", "sa"))
    print(
        f"### Wall reading (pre-stated rule): per pass, paired a-d ({n} passes), us\n"
    )
    print(
        "| class | pct | sa - sb per pass | sb2 - sb per pass | median sa - sb | A/A largest | reading |"
    )
    print("|---|---|---|---|---|---|---|")
    for cls in classes:
        for p in (50, 99):
            w = {
                a: [dl.walls(docs[a][i], cls, p) for i in range(n)]
                for a in ("sb", "sb2", "sa")
            }
            if any(v is None for vs in w.values() for v in vs):
                continue
            d = [w["sa"][i] - w["sb"][i] for i in range(n)]
            aa = [w["sb2"][i] - w["sb"][i] for i in range(n)]
            m, big = dl.med(d), max(abs(x) for x in aa)
            if all(x > 0 for x in d) and m > big:
                r = "REGRESSION FLAGGED: repeat once in a new job"
            elif all(x < 0 for x in d) and -m > big:
                r = "faster"
            else:
                r = "no regression"
            print(
                f"| {cls} | p{p} | "
                + " ".join(f"{x:+.1f}" for x in d)
                + " | "
                + " ".join(f"{x:+.1f}" for x in aa)
                + f" | {m:+.1f} | {big:.1f} | {r} |"
            )
    print()


def main() -> int:
    out = sys.argv[1]
    rc = dl.main()
    docs = md.load(out)
    classes0 = list(
        dict.fromkeys(
            r["cls"] for d in next(iter(docs.values())) for r in d["requests"]
        )
    )
    wall_rule(docs, classes0)
    arms = [a for a in ("pb", "pb2", "pa") if a in docs]
    if not arms:
        return rc
    classes = list(
        dict.fromkeys(
            r["cls"] for d in next(iter(docs.values())) for r in d["requests"]
        )
    )
    names = [n for n, _ in sr.STAGES] + ["total (stamped gaps)"]
    print(
        "### Every stage: us per request at the p40-p60 band (median of passes [range])\n"
    )
    for cls in classes:
        per = {a: [stage_means(d, cls) for d in docs[a]] for a in arms}
        if not any(n for a in arms for _, n in per[a]):
            continue
        seen = sorted({k for a in arms for g, _ in per[a] for k in g} - set(names))
        print(f"#### {cls}\n")
        print(
            "| stage | "
            + " | ".join(arms)
            + " | pa - pb (the cut) | pb2 - pb (A/A) | reading |"
        )
        print("|---|" + "---|" * len(arms) + "---|---|---|")
        for name in names + seen:
            vals = {a: [g.get(name, 0.0) for g, n in per[a] if n] for a in arms}
            if not any(any(v) for v in vals.values()):
                continue
            m = {a: dl.med(vals[a]) for a in arms}
            print(
                f"| {name} | "
                + " | ".join(dl.mr(vals[a]) for a in arms)
                + f" | {dl.diff(m.get('pa'), m.get('pb'))} | {dl.diff(m.get('pb2'), m.get('pb'))}"
                + f" | {stage_verdict(m.get('pa'), m.get('pb'), m.get('pb2'))} |"
            )
        print()
    return rc


if __name__ == "__main__":
    sys.exit(main())
