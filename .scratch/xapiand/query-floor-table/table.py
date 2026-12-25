"""query-floor-table: the final table's markdown (strict medians and spread, finals, A/A), ratios in words."""
from __future__ import annotations
import json, statistics as st, sys
from pathlib import Path

T = Path(__file__).resolve().parent

def load(d: Path, corpus: str, arm: str) -> dict[int, dict]:
    return {int(f.stem[1:]): json.loads(f.read_text())["latency"]["classes"] for f in sorted((d / corpus / arm).glob("r*.json"))}

def w(r: float) -> str:
    if abs(r - 1) < 0.005: return "equal"
    return f"{1 / r:.2f}× faster" if r < 1 else f"{(r - 1) * 100:.0f}% slower"

def wr(v: list[float]) -> str:
    return f"{w(st.median(v))} [{w(min(v))} to {w(max(v))}]"

def ms(v: list[float]) -> str:
    f = (lambda x: f"{x:.3f}") if max(v) < 10 else (lambda x: f"{x:.1f}")
    return f"{f(st.median(v))} ({f(min(v))}-{f(max(v))})"

def run(corpus: str, cells: list[str]) -> None:
    S = {n: {a: load(T / corpus / n, corpus, a) for a in "SX"} for n in ("before", "after", "aa")}
    F = {n: {a: load(T / f"final-{corpus}" / n, corpus, a)[1] for a in "SX"} for n in ("before", "after")}
    ks = [1, 2, 3, 4, 5]
    print(f"| Cell | before S ms | after S ms | X ms (15 runs) | after vs before | after vs X | at 0.8 X (strict) | final after / X ms | final after vs X; before vs X | A/A S; A/A X |")
    print("|---|" + "---|" * 9)
    miss = []
    for cell in cells:
        p, c = cell.split(":")
        key = f"{p}_ms"
        g = lambda n, a: [S[n][a][k][c][key] for k in ks]
        bs, as_, qs = g("before", "S"), g("after", "S"), g("aa", "S")
        bx, ax, qx = g("before", "X"), g("after", "X"), g("aa", "X")
        fa, fx = F["after"]["S"][c][key], F["after"]["X"][c][key]
        fb, fbx = F["before"]["S"][c][key], F["before"]["X"][c][key]
        rat = lambda a, b: [x / y for x, y in zip(a, b)]
        fmt = (lambda x: f"{x:.3f}") if fa < 10 else (lambda x: f"{x:.1f}")
        r = st.median(rat(as_, ax))
        verdict = ("meets" if r <= 0.8 else "**misses**") + f" ({r:.3f} of X's time)"
        if r > 0.8:
            xm = st.median(bx + ax + qx)
            miss.append(f"{c} {p}: {w(r)} at the median, {(1 - 0.8 / r) * 100:.0f}% of S's time to cut ({st.median(as_):.3f} ms against 0.8 X = {0.8 * xm:.3f}); final {fa / fx:.3f} of X's time")
        print(f"| {c} {p} | {ms(bs)} | {ms(as_)} | {ms(bx + ax + qx)} | {wr(rat(as_, bs))} | {wr(rat(as_, ax))} | {verdict} | {fmt(fa)} / {fmt(fx)} | {w(fa / fx)} ({fa / fx:.3f}); {w(fb / fbx)} ({fb / fbx:.3f}) | {wr(rat(qs, as_))}; {wr(rat(qx, ax))} |")
    print()
    for m in miss: print("-", m)
    # cross-check: the after binary in its aa slot against before
    print()
    for cell in cells:
        p, c = cell.split(":"); key = f"{p}_ms"
        g = lambda n: [S[n]["S"][k][c][key] for k in ks]
        v = [q / b for q, b in zip(g("aa"), g("before"))]
        print(f"  aa/before {c} {p}: {wr(v)}")

wiki = [f"{p}:{c}/{k}" for p in ("p50", "p99") for c in ("term", "and", "phrase", "or") for k in ("count", "search")]
logs = [f"{p}:agg_{c}/search" for p in ("p50", "p99") for c in ("histogram", "stats", "terms")]
run(sys.argv[1], wiki if sys.argv[1] == "wiki" else logs)
