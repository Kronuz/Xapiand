#!/usr/bin/env python3
"""engine-stage-split: reads esp_stamp.sh's passes into the engine stage's split (docs/perf/engine-stage-split.md).

  espread.py RUNS DIR... [--gaps]

Stamps go to the request whose client window (latstamp's start to its last byte) holds them: one keep-alive
connection at concurrency 1, so windows never overlap. The engine stage is every M_ENG>M_SRCH span of a request;
its consecutive gaps "A>B" go to the parts of PARTS by name, so the parts add up to the stage request by request.
Per class it reports, for the stamped arms: the engine stage's median, the mean of each part over the requests
whose engine stage sits in the class's p40-p60 band, the median query (the query whose median engine stage is the
median of the queries'), and the p99 tail (requests at or above the stage's p99). For every arm: client wall,
Response-Time, server CPU per request and its split by thread name. Requests are query-major in each block
(RUNS draws of one query in a row), which names each request's query.
"""

from __future__ import annotations

import bisect
import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any

NAMES = {
    64: "M_ENG", 65: "M_SRCH",
    80: "E_SEARCH", 81: "E_RUN", 82: "E_VIEW0", 83: "E_VIEW1", 84: "E_VIEWS", 85: "E_SNAP", 86: "E_HOLD",
    87: "E_TASK0", 88: "E_TASK1", 89: "E_OUT", 90: "E_BLD0", 91: "E_BLD1",
    96: "P_SHARD0", 97: "P_SHARD1", 98: "P_SEG0", 99: "P_SEG1", 100: "P_ONE0", 101: "P_ONE1", 102: "P_CNT0",
    103: "P_CNT1", 104: "P_ITER0", 105: "P_ITER1", 106: "P_FIN", 107: "P_TERM0", 108: "P_TERM1", 109: "P_EXH0",
    110: "P_EXH1",
    120: "XE_RUN", 121: "XE_ENQ", 122: "XE_PREP", 123: "XE_MSET", 124: "XE_OUT",
}  # fmt: skip
ENGINE = set(NAMES)
CLASSES = ("and/count", "and/search", "phrase/count", "phrase/search")
ARMS = ("s", "sa", "qfw", "q", "qq", "qs", "spo", "spe", "sq", "sp", "x", "xp")

# (part, repository: site). A gap goes to the first part whose keys hold "A>B", else its start point A.
PARTS: list[tuple[str, str, set[str]]] = [
    ("adapter: search_batch -> engine::search -> strata::search (frames, census)",
     "Xapiand: src/database/handler.cc:1654, src/engine/search.cc:66, src/engine/strata/search.cc:955",
     {"M_ENG", "E_SEARCH"}),
    ("adapter: run, hold, Shard::view's check_read and refresh_for_read",
     "Xapiand: src/engine/strata/search.cc:848-856, 676-701; src/engine/strata/shard.cc:1699-1712", {"E_RUN"}),
    ("strata: the reader handle's acquire", "strata: include/strata/core/index.hh:1386 (view_guard acquire), called at src/engine/strata/shard.cc:1710",
     {"E_VIEW0"}),
    ("adapter: Viewed, the next shard", "Xapiand: src/engine/strata/shard.cc:1710, search.cc:698-702", {"E_VIEW1"}),
    ("adapter+prospect: shard inputs, multi_snapshot", "Xapiand: src/engine/strata/search.cc:716-723; prospect: shards.hh",
     {"E_VIEWS"}),
    ("adapter: scopes (term tables, plans)", "Xapiand: src/engine/strata/search.cc:724-754", {"E_SNAP"}),
    ("adapter: search options", "Xapiand: src/engine/strata/search.cc:857-896", {"E_HOLD"}),
    ("prospect: term lookups (term_table::column, find_term per segment)", "prospect: searcher.hh:293-297",
     {"P_TERM0"}),
    ("adapter+prospect: build (Xapiand's build, prospect's scorer constructors)",
     "Xapiand: src/engine/strata/search.cc:506-656; prospect: search.hh scorers", {"E_BLD0", "P_TERM1"}),
    ("prospect: build's call and the segment's seed or live wrap", "prospect: searcher.hh:348-356",
     {"P_SEG0", "E_BLD1"}),
    ("prospect: one segment's top_k_task", "prospect: searcher.hh:359-365", {"P_ONE0"}),
    ("prospect: exact_count", "prospect: searcher.hh:378-385", {"P_CNT0"}),
    ("prospect: iteration (count_task, collect_top_k, the windows)", "prospect: searcher.hh:386-414",
     {"P_ITER0"}),
    ("prospect: exhaustive search", "prospect: shards.hh:294", {"P_EXH0"}),
    ("prospect: search_task's frames, segment loop, collector, merge", "prospect: shards.hh:294-312, searcher.hh:345-419",
     {"E_TASK0", "P_SHARD0", "P_SHARD1", "P_SEG1", "P_ONE1", "P_CNT1", "P_ITER1", "P_FIN", "P_EXH1"}),
    ("adapter: the result (hits, estimate)", "Xapiand: src/engine/strata/search.cc:903-948", {"E_TASK1"}),
    ("adapter: returns to search_batch", "Xapiand: src/engine/strata/search.cc:948-959, src/engine/search.cc:69",
     {"E_OUT"}),
    # X (v1.0.0-alpha.11's src/engine/xapian/search.cc)
    ("X adapter: search_batch -> engine::search -> run", "Xapiand alpha.11: handler.cc, engine/xapian/search.cc:224-232",
     {"M_ENG", "E_SEARCH"}),
    ("X adapter: Database, Enquire setup", "Xapiand alpha.11: engine/xapian/search.cc:136-180", {"XE_RUN"}),
    ("Xapian: prepare_mset", "Xapian: Enquire::prepare_mset", {"XE_ENQ"}),
    ("Xapian: get_mset (the match)", "Xapian: Enquire::get_mset", {"XE_PREP"}),
    ("X adapter: the result", "Xapiand alpha.11: engine/xapian/search.cc:187-195", {"XE_MSET"}),
    ("X adapter: returns to search_batch", "Xapiand alpha.11: engine/xapian/search.cc:232", {"XE_OUT"}),
]  # fmt: skip


def part_of(gap: str, x: bool) -> str:
    """X's requests (an XE_ stamp in them) take X's parts; S's take the others."""
    table = [t for t in PARTS if t[0].startswith(("X ", "Xapian")) == x]
    for name, _, keys in table:
        if gap in keys:
            return name
    a = gap.split(">")[0]
    for name, _, keys in table:
        if a in keys:
            return name
    return f"other ({gap})"


def pct(v: list[float], p: float) -> float:
    v = sorted(v)
    return v[min(len(v) - 1, round(p / 100 * (len(v) - 1)))]


def attach(doc: dict[str, Any]) -> list[dict[str, Any]]:
    reqs = doc["requests"]
    t0s = [r["t0"] for r in reqs]
    for r in reqs:
        r["st"] = []
    for ns, _rid, point, _thread in doc.get("stamps", []):
        if point not in ENGINE:
            continue
        i = bisect.bisect_right(t0s, ns) - 1
        if 0 <= i < len(reqs) and ns <= reqs[i]["t0"] + reqs[i]["ns"]:
            reqs[i]["st"].append((ns, NAMES[point]))
    for r in reqs:
        r["st"].sort()
    return reqs


def engine_of(req: dict[str, Any]) -> tuple[float, dict[str, float], int, dict[str, int]] | None:
    """us in M_ENG>M_SRCH, its gaps, the segments built (P_SEG0) in it, and how many times each gap ran."""
    total, gaps, segs, at = 0.0, defaultdict(float), 0, None
    count: dict[str, int] = defaultdict(int)
    prev = None
    for ns, name in req["st"]:
        if name == "M_ENG":
            at, prev = ns, (ns, name)
            continue
        if at is None or prev is None:
            continue
        gaps[f"{prev[1]}>{name}"] += (ns - prev[0]) / 1e3
        count[f"{prev[1]}>{name}"] += 1
        segs += name == "P_SEG0"
        prev = (ns, name)
        if name == "M_SRCH":
            total += (ns - at) / 1e3
            at = prev = None
    return (total, dict(gaps), segs, dict(count)) if total > 0 else None


def load(dirs: list[Path], runs: int) -> dict[str, list[dict[str, Any]]]:
    """arm -> passes, each {'reqs': [...], 'blocks': ...}; every request gets 'q' (its query in its class)."""
    out: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for d in dirs:
        for f in sorted(d.glob("*-?.json")):
            arm, p = f.stem.rsplit("-", 1)
            doc = json.loads(f.read_text())
            if "requests" not in doc:
                continue  # esp_prof.py's summaries
            reqs = attach(doc)
            seen: dict[str, int] = defaultdict(int)
            for r in reqs:
                r["q"] = seen[r["cls"]] // runs
                seen[r["cls"]] += 1
                r["pass"] = p
                e = engine_of(r)
                if e:
                    r["eng"], r["gaps"], r["segs"], r["gcount"] = e
                    r["x"] = any("XE_" in g for g in r["gaps"])
            out[arm].append({"pass": p, "reqs": reqs, "blocks": doc["blocks"]})
    return out


def split(reqs: list[dict[str, Any]]) -> dict[str, Any]:
    """The engine stage of one class's requests: median, band parts, median query, p99 tail."""
    rs = [r for r in reqs if "eng" in r]
    if not rs:
        return {}
    eng = sorted(r["eng"] for r in rs)
    lo, hi = pct(eng, 40), pct(eng, 60)
    band = [r for r in rs if lo <= r["eng"] <= hi]
    tail_at = pct(eng, 99)
    tail = [r for r in rs if r["eng"] >= tail_at]

    def parts(group: list[dict[str, Any]]) -> dict[str, float]:
        acc: dict[str, float] = defaultdict(float)
        for r in group:
            for g, v in r["gaps"].items():
                acc[part_of(g, r["x"])] += v
        return {k: v / len(group) for k, v in acc.items()}

    def counts(group: list[dict[str, Any]]) -> dict[str, float]:
        acc: dict[str, float] = defaultdict(float)
        for r in group:
            for g, v in r["gcount"].items():
                acc[part_of(g, r["x"])] += v
        return {k: v / len(group) for k, v in acc.items()}

    def gapmeans(group: list[dict[str, Any]]) -> dict[str, float]:
        acc: dict[str, float] = defaultdict(float)
        for r in group:
            for g, v in r["gaps"].items():
                acc[g] += v
        return {k: v / len(group) for k, v in acc.items()}

    byq: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for r in rs:
        byq[r["q"]].append(r)
    qmed = sorted((statistics.median(r["eng"] for r in g), q) for q, g in byq.items())
    mq = qmed[(len(qmed) - 1) // 2][1]
    mgroup = byq[mq]
    # the median query's parts: means over its own p40-p60 draws, so they add up to those draws' mean stage
    meng = sorted(r["eng"] for r in mgroup)
    mmid = [r for r in mgroup if pct(meng, 40) <= r["eng"] <= pct(meng, 60)]
    return {
        "n": len(rs),
        "p50": statistics.median(eng),
        "p99": tail_at,
        "band_n": len(band),
        "band_mean": statistics.fmean(r["eng"] for r in band),
        "band": parts(band),
        "band_gaps": gapmeans(band),
        "segs": statistics.median(r["segs"] for r in rs),
        "tail_n": len(tail),
        "tail_mean": statistics.fmean(r["eng"] for r in tail),
        "tail": parts(tail),
        "mq": mq,
        "mq_eng": statistics.median(r["eng"] for r in mgroup),
        "mq_parts": parts(mmid),
        "mq_mid_mean": statistics.fmean(r["eng"] for r in mmid),
        "mq_mid_n": len(mmid),
        "band_counts": counts(band),
        "pass_p50": sorted(statistics.median(r["eng"] for r in rs if r["pass"] == p) for p in {r["pass"] for r in rs}),
        "qmed": {q: e for e, q in qmed},
    }


def main() -> None:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    runs, dirs = int(args[0]), [Path(a) for a in args[1:]]
    show_gaps = "--gaps" in sys.argv
    arms = load(dirs, runs)
    present = [a for a in ARMS if a in arms]
    print(f"Passes: {', '.join(f'{a} {len(arms[a])}' for a in present)} (dirs: {', '.join(map(str, dirs))})\n")

    print("## Client wall p50 us, median over passes [range]; Response-Time p50 us; server CPU ms per request\n")
    print("| class | " + " | ".join(present) + " |")
    print("|---|" + "---|" * len(present))
    for cls in ("floor",) + CLASSES:
        cells = []
        for a in present:
            p50s = [statistics.median(r["ns"] / 1e3 for r in p["reqs"] if r["cls"] == cls) for p in arms[a]]
            rts = [statistics.median(r["rt"] / 1e3 for r in p["reqs"] if r["cls"] == cls and r["rt"]) for p in arms[a]]
            cpu = statistics.median(p["blocks"][cls]["server_cpu_ms"] for p in arms[a])
            cells.append(
                f"{statistics.median(p50s):.1f} [{min(p50s):.0f}-{max(p50s):.0f}] / {statistics.median(rts):.1f} / {cpu:.3f}"
            )
        print(f"| {cls} | " + " | ".join(cells) + " |")

    print("\n## Server CPU per request by thread name, ms (median over passes); threads under 0.005 ms left out\n")
    for cls in ("floor",) + CLASSES:
        print(f"### {cls}\n")
        names = sorted({n for a in present for p in arms[a] for n in p["blocks"][cls].get("threads_ms", {})})
        rows = []
        for n in names:
            vals = [
                statistics.median(p["blocks"][cls].get("threads_ms", {}).get(n, 0.0) for p in arms[a]) for a in present
            ]
            if max(vals) >= 0.005:
                rows.append((n, vals))
        print("| thread | " + " | ".join(present) + " |")
        print("|---|" + "---|" * len(present))
        for n, vals in rows:
            print(f"| {n} | " + " | ".join(f"{v:.3f}" for v in vals) + " |")
        nth = [statistics.median(p["blocks"][cls].get("nthreads", 0) for p in arms[a]) for a in present]
        print("| (threads) | " + " | ".join(f"{v:.0f}" for v in nth) + " |\n")

    stamped = [a for a in ("spe", "sq", "sp", "xp") if a in arms]
    print("## The engine stage (M_ENG>M_SRCH), us: p50 / band mean (n) / p99; segments built per request\n")
    print("| class | " + " | ".join(stamped) + " |")
    print("|---|" + "---|" * len(stamped))
    res: dict[str, dict[str, Any]] = {}
    for cls in CLASSES:
        cells = []
        for a in stamped:
            sp = split([r for p in arms[a] for r in p["reqs"] if r["cls"] == cls])
            res[f"{a}/{cls}"] = sp
            cells.append(
                f"{sp['p50']:.1f} / {sp['band_mean']:.1f} ({sp['band_n']}) / {sp['p99']:.1f}; {sp['segs']:.0f} seg; "
                f"passes {'-'.join(f'{v:.1f}' for v in (sp['pass_p50'][0], sp['pass_p50'][-1]))}"
                if sp
                else "-"
            )
        print(f"| {cls} | " + " | ".join(cells) + " |")

    if "--note" in sys.argv:  # the note's tables: S's parts and X's, per class, band / median query / p99 tail
        for cls in CLASSES:
            print(f"\n#### {cls}\n")
            print("| part | site | S band | S median query | S p99 tail |")
            print("|---|---|---|---|---|")
            sp = res[f"sp/{cls}"]
            sites = {n: s for n, s, _ in PARTS}
            for k in sorted(sp["band"], key=lambda k: -sp["band"][k]):
                print(
                    f"| {k} | {sites.get(k, '')} | {sp['band'][k]:.1f} | {sp['mq_parts'].get(k, 0.0):.1f} | {sp['tail'].get(k, 0.0):.1f} |"
                )
            bs, ms, ts = sum(sp["band"].values()), sum(sp["mq_parts"].values()), sum(sp["tail"].values())
            print(f"| **sum of S's parts** | | **{bs:.1f}** | **{ms:.1f}** | **{ts:.1f}** |")
            print(
                f"| S's engine stage | | p50 {sp['p50']:.1f} ({bs / sp['p50'] - 1:+.1%}) | {sp['mq_mid_mean']:.1f}; median {sp['mq_eng']:.1f} ({ms / sp['mq_eng'] - 1:+.1%}) | mean {sp['tail_mean']:.1f} (n {sp['tail_n']}); p99 {sp['p99']:.1f} |"
            )
            xp = res[f"xp/{cls}"]
            for k in sorted(xp["band"], key=lambda k: -xp["band"][k]):
                print(
                    f"| {k} | {sites.get(k, '')} | X {xp['band'][k]:.1f} | X {xp['mq_parts'].get(k, 0.0):.1f} | X {xp['tail'].get(k, 0.0):.1f} |"
                )
            bs, ms, ts = sum(xp["band"].values()), sum(xp["mq_parts"].values()), sum(xp["tail"].values())
            print(f"| **sum of X's parts** | | **X {bs:.1f}** | **X {ms:.1f}** | **X {ts:.1f}** |")
            print(
                f"| X's engine stage | | p50 {xp['p50']:.1f} ({bs / xp['p50'] - 1:+.1%}) | {xp['mq_mid_mean']:.1f}; median {xp['mq_eng']:.1f} ({ms / xp['mq_eng'] - 1:+.1%}) | mean {xp['tail_mean']:.1f} (n {xp['tail_n']}); p99 {xp['p99']:.1f} |"
            )
        return

    for a in [x for x in ("sp", "xp") if x in arms]:
        for cls in CLASSES:
            sp = res[f"{a}/{cls}"]
            if not sp:
                continue
            print(
                f"\n## {a} {cls}: the engine stage's parts, us (band p40-p60 mean; median query {sp['mq']}; p99 tail mean)\n"
            )
            print("| part | site | band | median query | p99 tail | gaps per request (band) |")
            print("|---|---|---|---|---|---|")
            sites = {n: s for n, s, _ in PARTS}
            keys = sorted(set(sp["band"]) | set(sp["tail"]), key=lambda k: -sp["band"].get(k, 0.0))
            for k in keys:
                print(
                    f"| {k} | {sites.get(k, '')} | {sp['band'].get(k, 0.0):.2f} | {sp['mq_parts'].get(k, 0.0):.2f} | {sp['tail'].get(k, 0.0):.2f} | {sp['band_counts'].get(k, 0.0):.1f} |"
                )
            bs, ms, ts = sum(sp["band"].values()), sum(sp["mq_parts"].values()), sum(sp["tail"].values())
            cs = sum(sp["band_counts"].values())
            print(f"| **sum of parts** | | **{bs:.2f}** | **{ms:.2f}** | **{ts:.2f}** | **{cs:.1f}** |")
            print(
                f"| engine stage | | band mean {sp['band_mean']:.2f}, p50 {sp['p50']:.2f} (sum/p50 {bs / sp['p50']:.3f}) "
                f"| p40-p60 draws' mean {sp['mq_mid_mean']:.2f} (n {sp['mq_mid_n']}), median {sp['mq_eng']:.2f} (sum/median {ms / sp['mq_eng']:.3f}) "
                f"| {sp['tail_mean']:.2f} (n {sp['tail_n']}), p99 {sp['p99']:.2f} | |"
            )
            if show_gaps:
                print(
                    "\nGaps at the band, us: "
                    + ", ".join(f"{g} {v:.2f}" for g, v in sorted(sp["band_gaps"].items(), key=lambda kv: -kv[1]))
                )

    if "sp" in arms and "xp" in arms:
        print("\n## Per query: median engine stage, S (sp) / X (xp)\n")
        for cls in CLASSES:
            s, x = res[f"sp/{cls}"], res[f"xp/{cls}"]
            qs = sorted(set(s["qmed"]) & set(x["qmed"]))
            ratios = sorted(s["qmed"][q] / x["qmed"][q] for q in qs if x["qmed"][q] > 0)
            slower = sum(1 for q in qs if s["qmed"][q] > x["qmed"][q])
            print(
                f"- {cls}: {len(qs)} queries; S/X per query p25 {pct(ratios, 25):.2f} p50 {pct(ratios, 50):.2f} p75 {pct(ratios, 75):.2f}; S slower on {slower}; "
                f"median query S {statistics.median(s['qmed'].values()):.1f} X {statistics.median(x['qmed'].values()):.1f}"
            )


if __name__ == "__main__":
    main()
