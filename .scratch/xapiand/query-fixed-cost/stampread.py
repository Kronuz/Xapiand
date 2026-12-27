#!/usr/bin/env python3
"""query-fixed-cost A1: reads stamp.sh's passes into the per-stage split (docs/design/query-fixed-cost.md).

  stampread.py OUT [--gaps]

Per probe request, the server's stamps (one clock with latstamp's) are ordered in time and every gap between two
consecutive stamps is named "A>B"; latstamp's start to the first stamp is "c0>A" (the request on the wire and the
reactor's wake), the reply's send to latstamp's last byte "H_SENT>c1". The gaps are summed into the stages of
STAGES by their first point (means per request, so the stages add up to the mean wall). With --gaps, every gap.
"""

from __future__ import annotations

import bisect
import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any

POINTS = {
    1: "H_WAIT", 2: "H_READ", 3: "H_HDRS", 4: "H_BODY", 5: "H_CALL", 6: "H_RET", 7: "H_SENT", 8: "H_LOOP",
    20: "X_EXT", 21: "X_CTOR", 22: "X_HDL", 23: "X_HDRS", 24: "X_DISP", 25: "X_VIEW", 26: "X_QF", 27: "X_EXP",
    28: "X_GATE", 29: "X_RES", 30: "X_DSHARD", 31: "X_ROUTE", 32: "X_OPEN", 33: "X_BODY", 34: "X_MSET", 35: "X_OBJ",
    36: "X_SER", 37: "X_METRIC", 38: "X_EMIT", 39: "X_HEND", 40: "X_ERR", 41: "X_ERRD", 42: "X_DTOR0", 43: "X_DTOR1",
    44: "L_IN", 45: "L_OUT", 46: "X_HITS",
    60: "M_SCHEMA", 61: "M_DSL", 62: "M_PREP", 63: "M_PIN", 64: "M_ENG", 65: "M_SRCH", 66: "M_STOP", 67: "M_QDSL", 68: "M_MKQ", 69: "M_MLT", 80: "M_CALL",
    70: "D_SCHEMA", 71: "D_TERM", 72: "D_PIN", 73: "D_FIND", 74: "D_THROW",
}  # fmt: skip

# A gap belongs to the stage of the point it starts at (the work after that point), except where named in GAPS.
STAGES: list[tuple[str, set[str]]] = [
    ("wire in: write, loopback, the reactor's wake", {"c0"}),
    ("parse: request line and headers", {"H_READ"}),
    (
        "parse: the extension (admission peaks, Request(), its watchdog)",
        {"X_EXT", "X_CTOR"},
    ),
    ("parse: body, take, writer, watch", {"H_HDRS", "H_BODY"}),
    ("handle: the access log and the handler's frames", {"H_CALL"}),
    ("parse: header replay (process_header)", {"X_HDL"}),
    ("routing: url_resolve, the route table", {"X_HDRS"}),
    ("routing: the view's frames, query_field_maker", {"X_DISP", "X_VIEW"}),
    (
        "shard lookup: names, gates and records, resolver",
        {"X_QF", "X_EXP", "X_GATE", "X_RES", "X_DSHARD", "X_ROUTE"},
    ),
    ("query setup: body decode (JSON -> MsgPack)", {"X_OPEN>X_BODY"}),
    ("query setup: schema", {"X_OPEN>D_SCHEMA", "X_BODY>M_SCHEMA"}),
    (
        "query setup: QueryDSL, prepare, the id's term",
        {"M_SCHEMA", "M_DSL", "D_SCHEMA", "M_STOP", "M_QDSL", "M_MKQ", "M_MLT", "M_CALL"},
    ),
    ("open or pin: pin, engine_for_read", {"M_PREP", "M_PIN", "D_TERM"}),
    ("query: the engine (search, find_key)", {"M_ENG", "D_PIN"}),
    (
        "response: results back, hits, the object",
        {"M_SRCH", "X_MSET", "X_HITS", "D_FIND"},
    ),
    ("response: the not-found throw and its unwind", {"D_THROW"}),
    (
        "serialize: MsgPack -> JSON (on a 404, the error's mapping and object too)",
        {"X_OBJ", "X_ERR"},
    ),
    ("serialize: the latency summary (metrics)", {"X_SER"}),
    ("serialize: headers, writer end", {"X_METRIC"}),
    (
        "handle: returns (census, the access log's response)",
        {"X_EMIT", "X_HEND", "X_ERRD"},
    ),
    ("write: head, send", {"H_RET"}),
    ("wire out: loopback, the client's read", {"H_SENT>c1"}),
]


def stage_of(gap: str) -> str:
    for name, keys in STAGES:
        if gap in keys:
            return name
    a = gap.split(">")[0]
    for name, keys in STAGES:
        if a in keys:
            return name
    return f"other ({gap})"


def pct(v: list[float], p: float) -> float:
    v = sorted(v)
    return v[min(len(v) - 1, round(p / 100 * (len(v) - 1)))]


def requests_with_stamps(doc: dict[str, Any]) -> list[dict[str, Any]]:
    reqs = doc["requests"]
    t0s = [r["t0"] for r in reqs]
    stamps = sorted(doc["stamps"], key=lambda s: s[0])
    by_id: dict[int, list[tuple[int, int, int]]] = defaultdict(list)
    loose: list[tuple[int, int, int]] = []
    for ns, rid, point, thread in stamps:
        (by_id[rid] if rid else loose).append((ns, point, thread))
    owner: dict[int, int] = {}  # request id -> index into reqs
    for rid, ss in by_id.items():
        reads = [ns for ns, p, _ in ss if p == 2]
        if not reads:
            continue
        i = bisect.bisect_right(t0s, reads[0]) - 1
        if 0 <= i < len(reqs) and reads[0] <= reqs[i]["t0"] + reqs[i]["ns"]:
            owner[rid] = i
    for r in reqs:
        r["stamps"] = []
    for rid, i in owner.items():
        reqs[i]["stamps"].extend(by_id[rid])
    for ns, point, thread in loose:
        i = bisect.bisect_right(t0s, ns) - 1
        if 0 <= i < len(reqs):
            reqs[i]["stamps"].append((ns, point, thread))
    for r in reqs:
        r["stamps"].sort()
    return reqs


def gaps_of(req: dict[str, Any]) -> dict[str, float]:
    """Gap name -> us, for the stamps from the request's read to its send (the reply's path)."""
    ss = req["stamps"]
    t0, t1 = req["t0"], req["t0"] + req["ns"]
    out: dict[str, float] = defaultdict(float)
    path = [(ns, POINTS.get(p, str(p))) for ns, p, _ in ss if ns <= t1 or p == 7]
    if not path or path[0][1] != "H_READ":
        return {}
    sent = next((ns for ns, name in path if name == "H_SENT"), None)
    if sent is None:
        return {}
    path = [x for x in path if x[0] <= sent]
    out["c0"] += (path[0][0] - t0) / 1e3
    for (a_ns, a), (b_ns, b) in zip(path, path[1:]):
        out[f"{a}>{b}"] += (b_ns - a_ns) / 1e3
    out["H_SENT>c1"] += (t1 - sent) / 1e3
    return out


def teardown_of(req: dict[str, Any], nxt: dict[str, Any] | None) -> dict[str, float]:
    """After the send: each gap to the idle read's arming, and how much of it the next request waited on."""
    ss = [(ns, POINTS.get(p, str(p))) for ns, p, _ in req["stamps"]]
    sent = next((i for i, (_, name) in enumerate(ss) if name == "H_SENT"), None)
    wait = next((i for i, (_, name) in enumerate(ss) if name == "H_WAIT"), None)
    if sent is None or wait is None or wait < sent:
        return {}
    out: dict[str, float] = {}
    for (a_ns, a), (b_ns, b) in zip(ss[sent : wait + 1], ss[sent + 1 : wait + 1]):
        out[f"{a}>{b}"] = out.get(f"{a}>{b}", 0.0) + (b_ns - a_ns) / 1e3
    out["total (send to idle read)"] = (ss[wait][0] - ss[sent][0]) / 1e3
    if nxt is not None:
        out["of it, after the next request's first byte"] = max(
            0.0, (ss[wait][0] - nxt["t0"]) / 1e3
        )
    return out


def main() -> None:
    out = Path(sys.argv[1])
    show_gaps = "--gaps" in sys.argv
    docs: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for f in sorted(out.glob("*-?.json")):
        arm = f.stem.rsplit("-", 1)[0]
        docs[arm].append(json.loads(f.read_text()))
    classes = list(
        dict.fromkeys(
            r["cls"] for d in next(iter(docs.values())) for r in d["requests"]
        )
    )
    arms = [a for a in ("s", "sp", "x", "xp") if a in docs]

    print(
        "## Client wall per request (latstamp), us: p50 / mean, median over passes [range of the p50s]\n"
    )
    print("| class | " + " | ".join(arms) + " |")
    print("|---|" + "---|" * len(arms))
    for cls in classes:
        cells = []
        for a in arms:
            p50s, means = [], []
            for d in docs[a]:
                v = [r["ns"] / 1e3 for r in d["requests"] if r["cls"] == cls]
                p50s.append(pct(v, 50))
                means.append(statistics.fmean(v))
            cells.append(
                f"{statistics.median(p50s):.1f} / {statistics.median(means):.1f} [{min(p50s):.1f}-{max(p50s):.1f}]"
            )
        print(f"| {cls} | " + " | ".join(cells) + " |")
    print(
        "\n## Server per request: Response-Time p50 us, CPU ms, wakeups (median over passes)\n"
    )
    print("| class | " + " | ".join(arms) + " |")
    print("|---|" + "---|" * len(arms))
    for cls in classes:
        cells = []
        for a in arms:
            rts = [pct([r["rt"] / 1e3 for r in d["requests"] if r["cls"] == cls and r["rt"] is not None], 50)
                   for d in docs[a]]  # fmt: skip
            cpu = statistics.median(d["blocks"][cls]["server_cpu_ms"] for d in docs[a])
            wk = statistics.median(d["blocks"][cls]["wakeups"] for d in docs[a])
            cells.append(f"{statistics.median(rts):.1f} / {cpu:.3f} / {wk:.2f}")
        print(f"| {cls} | " + " | ".join(cells) + " |")

    for cls in classes:
        stage_means: dict[str, dict[str, float]] = {}
        gap_rows: dict[str, dict[str, tuple[float, float, int]]] = {}
        tear: dict[str, dict[str, float]] = {}
        walls: dict[str, tuple[float, float, int]] = {}
        for a in ("sp", "xp"):
            if a not in docs:
                continue
            per_gap: dict[str, list[float]] = defaultdict(list)
            per_tear: dict[str, list[float]] = defaultdict(list)
            n = 0
            wall: list[float] = []
            for d in docs[a]:
                reqs = requests_with_stamps(d)
                for i, r in enumerate(reqs):
                    if r["cls"] != cls:
                        continue
                    g = gaps_of(r)
                    if not g:
                        continue
                    n += 1
                    wall.append(r["ns"] / 1e3)
                    for k, v in g.items():
                        per_gap[k].append(v)
                    nxt = (
                        reqs[i + 1]
                        if i + 1 < len(reqs) and reqs[i + 1]["cls"] == cls
                        else None
                    )
                    for k, v in teardown_of(r, nxt).items():
                        per_tear[k].append(v)
            if n == 0:
                continue
            walls[a] = (statistics.fmean(wall), pct(wall, 50), n)
            stage_means[a] = defaultdict(float)
            gap_rows[a] = {}
            for k, v in per_gap.items():
                stage_means[a][stage_of(k)] += sum(v) / n
                gap_rows[a][k] = (sum(v) / n, pct(v, 50), len(v))
            tear[a] = {k: statistics.fmean(v) for k, v in per_tear.items()}
        if not stage_means:
            continue
        print(
            f"\n## {cls}: the reply's path by stage, us per request (mean; stages add to the mean wall)\n"
        )
        sa = [a for a in ("sp", "xp") if a in stage_means]
        print(
            "| stage | "
            + " | ".join(f"{a} (S)" if a == "sp" else f"{a} (X)" for a in sa)
            + " | S - X |"
        )
        print("|---|" + "---|" * (len(sa) + 1))
        names = [n for n, _ in STAGES] + sorted(
            {k for a in sa for k in stage_means[a] if k.startswith("other")}
        )
        for name in names:
            vals = [stage_means[a].get(name, 0.0) for a in sa]
            if max(vals) < 0.05:
                continue
            diff = f"{vals[0] - vals[1]:+.1f}" if len(vals) == 2 else "-"
            print(
                f"| {name} | " + " | ".join(f"{v:.1f}" for v in vals) + f" | {diff} |"
            )
        tot = [sum(stage_means[a].values()) for a in sa]
        print("| **sum (= mean wall)** | " + " | ".join(f"**{v:.1f}**" for v in tot) + " | " +
              (f"{tot[0] - tot[1]:+.1f}" if len(tot) == 2 else "-") + " |")  # fmt: skip
        print(
            "| wall mean / p50 (n) | "
            + " | ".join(
                f"{walls[a][0]:.1f} / {walls[a][1]:.1f} ({walls[a][2]})" for a in sa
            )
            + " | |"
        )
        print(f"\n{cls}, after the send (teardown), us per request (mean):\n")
        print("| gap | " + " | ".join(sa) + " |")
        print("|---|" + "---|" * len(sa))
        for k in sorted({k for a in sa for k in tear[a]}):
            print(
                f"| {k} | "
                + " | ".join(f"{tear[a].get(k, 0.0):.1f}" for a in sa)
                + " |"
            )
        if show_gaps:
            print(
                f"\n{cls}, every gap on the reply's path, us: mean / p50 (requests with it)\n"
            )
            print("| gap | " + " | ".join(sa) + " |")
            print("|---|" + "---|" * len(sa))
            keys = sorted(
                {k for a in sa for k in gap_rows[a]},
                key=lambda k: -max(gap_rows[a].get(k, (0, 0, 0))[0] for a in sa),
            )
            for k in keys:
                cells = []
                for a in sa:
                    m = gap_rows[a].get(k)
                    cells.append(f"{m[0]:.2f} / {m[1]:.2f} ({m[2]})" if m else "-")
                print(f"| {k} | " + " | ".join(cells) + " |")


if __name__ == "__main__":
    main()
