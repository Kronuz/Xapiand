#!/usr/bin/env python3
"""query-fixed-cost A1 r2: the stage split at the median (docs/design/query-fixed-cost.md), from stamp passes.

  median.py OUT [OUT...]

For each OUT (stamp.sh's or stamp2.sh's passes, `<arm>-<pass>.json`; OUT1+OUT2 reads two runs as one):
1. Per class and arm, the client wall p50, Response-Time p50 and Operation-Time p50 (median over passes, range of the
   pass values): s against sp against sp0 places the probe's overhead (inside Operation-Time or outside it).
2. Per class, the stage split over the requests whose wall sits in the p40-p60 band of their class, arm and pass
   (the p50 the targets are stated at), beside the all-request mean, for sp (S) and xp (X). The shard lookup is shown
   by gap (names, gates and records, resolve), as the stamps allow.
3. Per class, S's server fixed cost at the band: the wall less the wire (in, write, out), the engine, the results and
   their serialization.
4. Per class, the engine stage per kept query (median of its draws), S over X: p50 of the ratios, and on how many S is
   slower.
"""

from __future__ import annotations

import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stampread as sr  # noqa: E402

ROWS: list[tuple[str, set[str]]] = [
    ("wire in", {"wire in: write, loopback, the reactor's wake"}),
    ("parse: request line, headers, extension, Request(), watchdog",
     {"parse: request line and headers", "parse: the extension (admission peaks, Request(), its watchdog)"}),
    ("parse: body, access log, handoff (X)",
     {"parse: body, take, writer, watch", "handle: the access log and the handler's frames"}),
    ("parse: header replay", {"parse: header replay (process_header)"}),
    ("routing: url_resolve, route table, view",
     {"routing: url_resolve, the route table", "routing: the view's frames, query_field_maker"}),
    ("shard lookup", {"shard lookup: names, gates and records, resolver"}),
    ("query setup: body decode", {"query setup: body decode (JSON -> MsgPack)"}),
    ("query setup: schema", {"query setup: schema"}),
    ("query setup: QueryDSL, prepare", {"query setup: QueryDSL, prepare, the id's term"}),
    ("open or pin", {"open or pin: pin, engine_for_read"}),
    ("engine", {"query: the engine (search, find_key)"}),
    ("results: hits, aggregations, the object", {"response: results back, hits, the object"}),
    ("the not-found throw", {"response: the not-found throw and its unwind"}),
    ("serialize: body", {"serialize: MsgPack -> JSON (on a 404, the error's mapping and object too)"}),
    ("serialize: latency summary", {"serialize: the latency summary (metrics)"}),
    ("serialize: headers, writer end", {"serialize: headers, writer end"}),
    ("handle returns", {"handle: returns (census, the access log's response)"}),
    ("write: head, send", {"write: head, send"}),
    ("wire out", {"wire out: loopback, the client's read"}),
]  # fmt: skip
ROW_OF = {s: name for name, ss in ROWS for s in ss}
LOOKUP_GAPS = {"X_QF>X_EXP": "names", "X_EXP>X_GATE": "gates, records", "X_GATE>X_RES": "resolve",
               "X_QF>X_RES": "names, resolve (X: one call)"}  # fmt: skip
WIRE = {"wire in", "write: head, send", "wire out"}
WORK = {"engine", "results: hits, aggregations, the object", "the not-found throw", "serialize: body"}


def row_of(gap: str) -> str:
    return ROW_OF.get(sr.stage_of(gap), "other")


def med_range(v: list[float]) -> str:
    return f"{statistics.median(v):.1f} [{min(v):.0f}-{max(v):.0f}]" if v else "-"


def load(out: str) -> dict[str, list[dict[str, Any]]]:
    """OUT's passes; OUT1+OUT2 reads both (one side's arms in each)."""
    docs: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for part in out.split("+"):
        for f in sorted(Path(part).glob("*-?.json")):
            docs[f.stem.rsplit("-", 1)[0]].append(json.loads(f.read_text()))
    return docs


def headline(docs: dict[str, list[dict[str, Any]]], classes: list[str]) -> None:
    arms = [a for a in ("s", "sp0", "sp", "x", "xp") if a in docs]
    print("### Client wall, Response-Time, Operation-Time: p50 us, median of passes [range]\n")
    print("| class | " + " | ".join(f"{a} wall / RT / OT" for a in arms) + " |")
    print("|---|" + "---|" * len(arms))
    for cls in classes:
        cells = []
        for a in arms:
            w, rt, ot = [], [], []
            for d in docs[a]:
                rs = [r for r in d["requests"] if r["cls"] == cls]
                w.append(sr.pct([r["ns"] / 1e3 for r in rs], 50))
                rts = [r["rt"] / 1e3 for r in rs if r.get("rt") is not None]
                ots = [r["ot"] / 1e3 for r in rs if r.get("ot") is not None]
                if rts:
                    rt.append(sr.pct(rts, 50))
                if ots:
                    ot.append(sr.pct(ots, 50))
            cells.append(f"{med_range(w)} / {med_range(rt)} / {med_range(ot)}")
        print(f"| {cls} | " + " | ".join(cells) + " |")
    if "s" in docs and "sp" in docs:
        print("\nProbe overhead, sp - s and sp0 - s (p50 us, medians of passes): wall; Response-Time; Operation-Time\n")
        for cls in classes:
            line = []
            for b in ("sp0", "sp"):
                if b not in docs:
                    continue
                vals = []
                for key, scale in (("ns", 1e3), ("rt", 1e3), ("ot", 1e3)):
                    def p50s(a: str) -> float:
                        return statistics.median(
                            sr.pct([r[key] / scale for r in d["requests"] if r["cls"] == cls and r.get(key) is not None], 50)
                            for d in docs[a])  # fmt: skip
                    try:
                        vals.append(f"{p50s(b) - p50s('s'):+.1f}")
                    except (ValueError, IndexError, statistics.StatisticsError):
                        vals.append("-")
                line.append(f"{b} - s: " + "; ".join(vals))
            print(f"- {cls}: " + " | ".join(line))


def split(docs: dict[str, list[dict[str, Any]]], cls: str, arm: str) -> tuple[dict[str, float], dict[str, float], dict[str, float], int, int, float]:
    """Mean per row over all requests, over the p40-p60 band; the lookup gaps at the band; counts; the band's wall."""
    allr: dict[str, float] = defaultdict(float)
    band: dict[str, float] = defaultdict(float)
    look: dict[str, float] = defaultdict(float)
    nall = nband = 0
    bw = 0.0
    for d in docs[arm]:
        reqs = [r for r in sr.requests_with_stamps(d) if r["cls"] == cls]
        walls = [r["ns"] / 1e3 for r in reqs]
        if not walls:
            continue
        lo, hi = sr.pct(walls, 40), sr.pct(walls, 60)
        for r in reqs:
            g = sr.gaps_of(r)
            if not g:
                continue
            nall += 1
            rows: dict[str, float] = defaultdict(float)
            for k, v in g.items():
                rows[row_of(k)] += v
            for k, v in rows.items():
                allr[k] += v
            w = r["ns"] / 1e3
            if lo <= w <= hi:
                nband += 1
                bw += w
                for k, v in rows.items():
                    band[k] += v
                for k, v in g.items():
                    if k in LOOKUP_GAPS:
                        look[LOOKUP_GAPS[k]] += v
    return ({k: v / max(nall, 1) for k, v in allr.items()}, {k: v / max(nband, 1) for k, v in band.items()},
            {k: v / max(nband, 1) for k, v in look.items()}, nall, nband, bw / max(nband, 1))  # fmt: skip


def stages(docs: dict[str, list[dict[str, Any]]], classes: list[str]) -> None:
    arms = [a for a in ("sp", "xp") if a in docs]
    fixed_rows = []
    for cls in classes:
        res = {a: split(docs, cls, a) for a in arms}
        print(f"\n### {cls}: us per request, p40-p60 band (all-request mean beside it)\n")
        print("n (all / band): " + ", ".join(f"{a} {res[a][3]} / {res[a][4]}" for a in arms) + "\n")
        hdr = " | ".join(f"{a} band | {a} mean" for a in arms)
        print(f"| stage | {hdr} |" + (" S - X band |" if len(arms) == 2 else ""))
        print("|---|" + "---|---|" * len(arms) + ("---|" if len(arms) == 2 else ""))
        tot = defaultdict(float)
        for name, _ in [*ROWS, ("other", set())]:
            vals = []
            for a in arms:
                vals += [res[a][1].get(name, 0.0), res[a][0].get(name, 0.0)]
            if max(abs(v) for v in vals) < 0.05:
                continue
            for i, v in enumerate(vals):
                tot[i] += v
            diff = f" {vals[0] - vals[2]:+.1f} |" if len(arms) == 2 else ""
            print(f"| {name} | " + " | ".join(f"{v:.1f}" for v in vals) + f" |{diff}")
            if name == "shard lookup":
                for a in arms:
                    parts = ", ".join(f"{k} {v:.1f}" for k, v in sorted(res[a][2].items()))
                    print(f"| ... {a} at the band: {parts} |" + " |" * (2 * len(arms) - 1) + (" |" if len(arms) == 2 else ""))
        diff = f" {tot[0] - tot[2]:+.1f} |" if len(arms) == 2 else ""
        print("| **sum** | " + " | ".join(f"**{tot[i]:.1f}**" for i in range(2 * len(arms))) + f" |{diff}")
        if "sp" in res:
            b = res["sp"][1]
            wire = sum(b.get(k, 0.0) for k in WIRE)
            work = sum(b.get(k, 0.0) for k in WORK)
            total = sum(b.values())
            fixed_rows.append((cls, total, wire, b.get("engine", 0.0), work - b.get("engine", 0.0), total - wire - work))
    if fixed_rows:
        print("\n### S's server fixed cost at the band (sp), us\n")
        print("| class | band wall | wire (in, write, out) | engine | results + serialize | server fixed |")
        print("|---|---|---|---|---|---|")
        for cls, total, wire, eng, res_ser, fixed in fixed_rows:
            print(f"| {cls} | {total:.1f} | {wire:.1f} | {eng:.1f} | {res_ser:.1f} | {fixed:.1f} |")


def per_query(docs: dict[str, list[dict[str, Any]]], classes: list[str]) -> None:
    if not ("sp" in docs and "xp" in docs):
        return
    print("\n### Engine stage per kept query (median of its draws), S over X\n")
    for cls in classes:
        if cls == "floor":
            continue
        per: dict[str, dict[int, list[tuple[float, float]]]] = {"sp": defaultdict(list), "xp": defaultdict(list)}
        for a in ("sp", "xp"):
            for d in docs[a]:
                runs = int(d["runs"])
                seen = 0
                for r in sr.requests_with_stamps(d):
                    if r["cls"] != cls:
                        continue
                    q = seen // runs
                    seen += 1
                    g = sr.gaps_of(r)
                    if g:
                        per[a][q].append((r["ns"] / 1e3, sum(v for k, v in g.items() if row_of(k) == "engine")))
        qs = sorted(set(per["sp"]) & set(per["xp"]))
        rows = [(statistics.median(e for _, e in per["sp"][q]), statistics.median(e for _, e in per["xp"][q]),
                 statistics.median(w for w, _ in per["sp"][q]), statistics.median(w for w, _ in per["xp"][q]))
                for q in qs]  # fmt: skip
        ratios = sorted(s / x for s, x, _, _ in rows if x > 0)
        slower = sum(1 for s, x, _, _ in rows if s > x)
        print(f"- {cls}: {len(qs)} queries; engine S/X p50 {sr.pct(ratios, 50):.2f} [p25 {sr.pct(ratios, 25):.2f}, "
              f"p75 {sr.pct(ratios, 75):.2f}], S slower on {slower} of {len(qs)}; median query engine S "
              f"{statistics.median(r[0] for r in rows):.1f} X {statistics.median(r[1] for r in rows):.1f} us, wall S "
              f"{statistics.median(r[2] for r in rows):.1f} X {statistics.median(r[3] for r in rows):.1f} us")  # fmt: skip


def main() -> None:
    for o in sys.argv[1:]:
        out = o
        docs = load(out)
        first = next(iter(docs.values()))
        classes = list(dict.fromkeys(r["cls"] for d in first for r in d["requests"]))
        print(f"## {out}\n\narms: {', '.join(f'{a} ({len(v)} passes)' for a, v in docs.items())}\n")
        headline(docs, classes)
        stages(docs, classes)
        per_query(docs, classes)
        print()


if __name__ == "__main__":
    main()
