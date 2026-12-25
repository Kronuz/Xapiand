"""query-floor-table reader: strict rounds per class, ms medians and ratios (after/before, after/X, A/A)."""
from __future__ import annotations
import json, statistics as st, sys
from pathlib import Path

T = Path(__file__).resolve().parent

def rounds(d: Path, corpus: str, arm: str) -> dict[int, dict]:
    out = {}
    for f in sorted((d / corpus / arm).glob("r*.json")):
        doc = json.loads(f.read_text())
        if "latency" in doc:
            out[int(f.stem[1:])] = doc["latency"]["classes"]
    return out

def rng(v): return f"{min(v):.2f}-{max(v):.2f}"
def r(v): return f"{st.median(v):.2f} ({rng(v)})"

def a3(corpus: str) -> None:
    names = ("before", "after", "aa")
    data = {n: {a: rounds(T / corpus / n, corpus, a) for a in "SX"} for n in names}
    ks = sorted(set.intersection(*(set(data[n][a]) for n in names for a in "SX")))
    classes = sorted(data["after"]["S"][ks[0]])
    print(f"\n{corpus} rounds {ks}")
    for metric, key in (("p50", "p50_ms"), ("p99", "p99_ms"), ("geomean", "geomean_fastest_ms")):
        print(f"\n| {metric} | before S | after S | X (pooled) | after/before | after/X | before/X | A/A S | A/A X |")
        print("|---|---|---|---|---|---|---|---|---|")
        for c in classes:
            g = lambda n, a: [data[n][a][k][c][key] for k in ks]
            try:
                bs, as_, aas = g("before", "S"), g("after", "S"), g("aa", "S")
            except (KeyError, TypeError):
                continue
            if None in bs + as_: continue
            xs = g("before", "X") + g("after", "X") + g("aa", "X")
            ax = [a / x for a, x in zip(as_, g("after", "X"))]
            bx = [b / x for b, x in zip(bs, g("before", "X"))]
            ab = [a / b for a, b in zip(as_, bs)]
            aa = [q / a for q, a in zip(aas, as_)]
            aax = [q / a for q, a in zip(g("aa", "X"), g("after", "X"))]
            print(f"| {c} | {st.median(bs):.3f} | {st.median(as_):.3f} | {st.median(xs):.3f} | {r(ab)} | {r(ax)} | {r(bx)} | {r(aa)} | {r(aax)} |")

a3(sys.argv[1])
