#!/usr/bin/env python3
"""retired-segments-linger: w14.sh's table. Per class and arm: client wall p50 (us), server CPU per request (ms), and
the CPU per request of the threads that take at least 0.005 ms, means over the passes (each pass's value listed).

  w14read.py OUT [ARM...]   (the arms' order; default every arm found)
"""

from __future__ import annotations

import json
import statistics
import sys
from pathlib import Path
from typing import Any


def main() -> None:
    out = Path(sys.argv[1])
    runs: dict[str, list[dict[str, Any]]] = {}
    for f in sorted(out.glob("*-[0-9].json")):
        arm = f.stem.rsplit("-", 1)[0]
        runs.setdefault(arm, []).append(json.loads(f.read_text()))
    if not runs:
        raise SystemExit(f"no runs in {out}")
    classes = list(next(iter(runs.values()))[0]["blocks"])
    arms = [a for a in sys.argv[2:] if a in runs] or sorted(runs)
    print(
        "| class | "
        + " | ".join(f"{a}: wall p50 us / CPU ms per request" for a in arms)
        + " |"
    )
    print("|---|" + "---|" * len(arms))
    threads_rows: list[str] = []
    for cls in classes:
        cells = []
        for arm in arms:
            walls, cpus = [], []
            per_thread: dict[str, list[float]] = {}
            for r in runs[arm]:
                ns = [q["ns"] for q in r["requests"] if q["cls"] == cls]
                walls.append(statistics.median(ns) / 1e3)
                b = r["blocks"][cls]
                cpus.append(b["server_cpu_ms"])
                for name, ms in b["threads_ms"].items():
                    per_thread.setdefault(name, []).append(ms)
            cells.append(
                f"{statistics.mean(walls):.1f} / {statistics.mean(cpus):.3f} ({', '.join(f'{c:.3f}' for c in cpus)})"
            )
            top = sorted(
                (
                    (statistics.fsum(v) / len(runs[arm]), k)
                    for k, v in per_thread.items()
                ),
                reverse=True,
            )
            threads_rows.append(
                f"| {cls} | {arm} | "
                + ", ".join(f"{k} {v:.3f}" for v, k in top if v >= 0.005)
                + " |"
            )
        print(f"| {cls} | " + " | ".join(cells) + " |")
    print()
    print("| class | arm | threads, CPU ms per request |")
    print("|---|---|---|")
    for row in threads_rows:
        print(row)


if __name__ == "__main__":
    main()
