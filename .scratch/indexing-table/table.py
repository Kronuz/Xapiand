"""table.py mac OUT | linux OUT ROUNDS: the A6 table's medians and ratios.
mac: OUT/{ab,aa}/CORPUS/summary.json (S = after, X = before or after again) and OUT/sx/CORPUS/summary.json (X = X).
linux: OUT/CORPUS-LIMIT-rK/rows.tsv, LIMIT 1000 skipped (arms S = after, B = before, X, A = after again)."""

from __future__ import annotations

import csv
import json
import statistics
import sys
from pathlib import Path

M = ("docs_per_sec", "cpu", "peak", "start_peak", "load_peak", "after_peak", "disk", "bytes_per_doc", "send_s", "settle_s")


def fmt(v: float) -> str:
    return f"{v:,.0f}" if v >= 1000 else f"{v:.4g}"


def show(corpus: str, arms: dict[str, list[dict[str, float]]], pairs: list[tuple[str, str]]) -> None:
    med = {a: {m: statistics.median(r[m] for r in rs) for m in M} for a, rs in arms.items()}
    for a, rs in arms.items():
        vals = [r["docs_per_sec"] for r in rs]
        print(f"{corpus} {a}: docs/s {fmt(med[a]['docs_per_sec'])} ({fmt(min(vals))}-{fmt(max(vals))}), "
              + ", ".join(f"{m} {fmt(med[a][m])}" for m in M[1:]))
    for x, y in pairs:
        print(f"{corpus} {x}/{y}: " + ", ".join(f"{m} {med[x][m] / med[y][m]:.3f}" for m in M if med[y][m]))


def mac(out: Path) -> None:
    key = {"docs_per_sec": "docs_per_sec", "cpu": "cpu_s_per_1k", "peak": "lifetime_mib", "start_peak": "start_peak_mib",
           "load_peak": "load_peak_mib", "after_peak": "after_peak_mib", "disk": "disk_mib", "bytes_per_doc": "bytes_per_doc",
           "send_s": "send_s", "settle_s": "settle_s"}
    for corpus in ("logs", "wiki"):
        for mode, other in (("ab", "before"), ("aa", "after'"), ("sx", "X")):
            f = out / mode / corpus / "summary.json"
            if not f.exists():
                continue
            rows = json.loads(f.read_text())["rows"]
            arms = {a: [{m: r[k] for m, k in key.items()} for r in rows[s]] for a, s in (("after", "S"), (other, "X"))}
            show(f"{corpus} [{mode}]", arms, [("after", other)])


def linux(out: Path, rounds: int) -> None:
    for corpus in ("logs", "wiki"):
        arms: dict[str, list[dict[str, float]]] = {}
        for k in range(1, rounds + 1):
            fs = [f for f in out.glob(f"{corpus}-*-r{k}/rows.tsv") if "-1000-" not in str(f)]
            if not fs:
                continue
            for r in csv.DictReader(fs[0].open(), delimiter="\t"):
                arms.setdefault(r["arm"], []).append({
                    "docs_per_sec": float(r["docs_per_sec"]), "cpu": float(r["cg_cpu_us_per_doc"]) / 1000,
                    "peak": int(r["peak"]) / 2**20, "start_peak": int(r["start_peak"]) / 2**20,
                    "load_peak": int(r["load_peak"]) / 2**20, "after_peak": int(r["after_peak"]) / 2**20,
                    "disk": int(r["disk_bytes"]) / 2**20, "bytes_per_doc": float(r["bytes_per_doc"]),
                    "send_s": float(r["send_s"]), "settle_s": float(r["settle_s"])})
        if arms:
            print(f"{corpus}: rounds {[len(v) for v in arms.values()]}")
            show(corpus, arms, [("S", "B"), ("A", "S"), ("S", "X"), ("B", "X")])


if __name__ == "__main__":
    if sys.argv[1] == "mac":
        mac(Path(sys.argv[2]))
    else:
        linux(Path(sys.argv[2]), int(sys.argv[3]))
