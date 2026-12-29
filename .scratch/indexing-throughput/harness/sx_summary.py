"""sx_summary.py OUT CORPUS ROUNDS: per arm (S, X) and round, the vmmap footprint peak, the kernel's lifetime maximum
and docs/s; per arm the median; S/X of the medians. Exits 1 when a round's load did not index every document."""

from __future__ import annotations

import json
import re
import statistics
import sys
from pathlib import Path


def mib(text: str) -> float:
    m = re.match(r"([\d.]+)([KMG])", text)
    assert m, text
    return float(m.group(1)) * {"K": 1 / 1024, "M": 1.0, "G": 1024.0}[m.group(2)]


def row(out: Path, corpus: str, arm: str, k: int) -> dict[str, float]:
    base = out / f"r{k}" / corpus / "plain"
    vm = (base / "cap" / f"{arm}.vmmap.txt").read_text()
    m = re.search(r"Physical footprint \(peak\):\s+(\S+)", vm)
    assert m, vm[:200]
    summary = dict(line.split(None, 1) for line in (base / "cap" / f"{arm}.summary.txt").read_text().splitlines() if line.strip())
    run = json.loads((base / "run" / corpus / arm / "r1.json").read_text())
    ip = run["index_phase"]
    assert ip["ok"] and ip["searchable_count"] == ip["docs"], ip
    return {
        "peak_mib": mib(m.group(1)),
        "lifetime_mib": int(summary["lifetime_max_phys_footprint"]) / 2**20,
        "docs": float(ip["docs"]),
        "docs_per_sec": float(ip["docs_per_sec"]),
        "cpu_s_per_1k": int(summary["cpu_ns"]) / 1e9 / float(ip["docs"]) * 1000,
    }


def main() -> int:
    out, corpus, rounds = Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
    rows = {arm: [row(out, corpus, arm, k) for k in range(1, rounds + 1)] for arm in ("S", "X")}
    print(f"{'arm':<4} {'metric':<13} {'rounds':<32} median")
    med: dict[str, dict[str, float]] = {}
    for arm, rs in rows.items():
        med[arm] = {}
        for m in ("peak_mib", "lifetime_mib", "docs_per_sec", "cpu_s_per_1k"):
            vals = [r[m] for r in rs]
            med[arm][m] = statistics.median(vals)
            print(f"{arm:<4} {m:<13} {', '.join(f'{v:.4g}' for v in vals):<40} {med[arm][m]:.4g}")
    for m in ("peak_mib", "lifetime_mib", "docs_per_sec", "cpu_s_per_1k"):
        print(f"S/X {m}: {med['S'][m] / med['X'][m]:.3f}")
    (out / "summary.json").write_text(json.dumps({"rows": rows, "median": med}, indent=2) + "\n")
    docs = {r["docs"] for arm in rows for r in rows[arm]}
    if len(docs) != 1:
        print(f"documents differ between runs: {sorted(docs)}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
