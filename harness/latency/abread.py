#!/usr/bin/env python3
"""Reads ab.sh rounds: per class, each NAME's S/X (median and range over rounds) and the A/A pairs.

  abread.py CORPUS NAME=DIR... [--aa A,B]...

DIR holds one NAME's rounds (ab.sh's OUT/NAME). Per class and percentile: each NAME's S/X per round (S over the X run
beside it); the median over rounds and its range; with --aa A,B, B's S over A's S and B's X over A's X per round (the
A/A when A and B are the same binary: how far the instrument moves between identical arms).
"""

from __future__ import annotations

import json
import statistics
import sys
from pathlib import Path


def rounds(d: Path, corpus: str, arm: str) -> dict[int, dict[str, float]]:
    out: dict[int, dict[str, float]] = {}
    for f in sorted((d / corpus / arm).glob("r*.json")):
        doc = json.loads(f.read_text())
        if "latency" not in doc:
            continue
        m: dict[str, float] = {}
        for cls, v in doc["latency"]["classes"].items():
            for p in ("p50", "p99"):
                if v.get(f"{p}_ms") is not None:
                    m[f"{p}:{cls}"] = float(v[f"{p}_ms"])
        out[int(f.stem[1:])] = m
    return out


def cell(v: list[float]) -> str:
    return f"{statistics.median(v):.3f} ({min(v):.3f}-{max(v):.3f})" if v else "-"


def main() -> int:
    corpus, *rest = sys.argv[1:]
    names: dict[str, Path] = {}
    pairs: list[tuple[str, str]] = []
    it = iter(rest)
    for a in it:
        if a == "--aa":
            x, y = next(it).split(",")
            pairs.append((x, y))
        else:
            n, _, d = a.partition("=")
            names[n] = Path(d)
    data = {n: {arm: rounds(d, corpus, arm) for arm in ("S", "X")} for n, d in names.items()}
    metrics = sorted(set.intersection(*(set(m) for n in data for arm in data[n] for m in data[n][arm].values())))
    head = [f"{n} S/X" for n in names] + [f"{b}/{a} {arm}" for a, b in pairs for arm in ("S", "X")]
    print(f"| {corpus} class | " + " | ".join(head) + " |")
    print("|---|" + "---|" * len(head))
    for m in metrics:
        cells = []
        for n in names:
            s, x = data[n]["S"], data[n]["X"]
            cells.append(cell([s[k][m] / x[k][m] for k in sorted(set(s) & set(x))]))
        for a, b in pairs:
            for arm in ("S", "X"):
                ra, rb = data[a][arm], data[b][arm]
                cells.append(cell([rb[k][m] / ra[k][m] for k in sorted(set(ra) & set(rb))]))
        print(f"| {m} | " + " | ".join(cells) + " |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
