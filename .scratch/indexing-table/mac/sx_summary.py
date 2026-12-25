"""sx_summary.py OUT CORPUS ROUNDS: per arm (S, X) and round, the vmmap footprint peak, the kernel's lifetime maximum,
the sampled footprint's peak per phase (start, load: create and send, after: commit, settle and stop), docs/s, CPU per
1,000 documents and the index's bytes after settle; per arm the median; S/X of the medians. Exits 1 when a round's load
did not index every document."""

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
    # The footprint's clock starts at the server's spawn, the harness's at its own spawn of the arm: phases from its seconds.
    start = run["phase_seconds"]["start"]
    load_end = start + ip["phase_seconds"]["create"] + ip["phase_seconds"]["send"]
    peaks = {"start": 0, "load": 0, "after": 0}
    for line in (base / "cap" / f"{arm}.footprint.tsv").read_text().splitlines()[1:]:
        t, cur, _ = line.split("\t")
        ph = "start" if float(t) < start else "load" if float(t) < load_end else "after"
        peaks[ph] = max(peaks[ph], int(cur))
    return {
        "start_peak_mib": peaks["start"] / 2**20,
        "load_peak_mib": peaks["load"] / 2**20,
        "after_peak_mib": peaks["after"] / 2**20,
        "disk_mib": ip["disk_bytes"] / 2**20,
        "bytes_per_doc": float(ip["bytes_per_doc"]),
        "send_s": float(ip["phase_seconds"]["send"]),
        "settle_s": float(ip["phase_seconds"]["settle_disk"]),
        "peak_mib": mib(m.group(1)),
        "lifetime_mib": int(summary["lifetime_max_phys_footprint"]) / 2**20,
        "docs": float(ip["docs"]),
        "docs_per_sec": float(ip["docs_per_sec"]),
        "cpu_s_per_1k": int(summary["cpu_ns"]) / 1e9 / float(ip["docs"]) * 1000,
    }


METRICS = ("peak_mib", "lifetime_mib", "start_peak_mib", "load_peak_mib", "after_peak_mib", "docs_per_sec",
           "cpu_s_per_1k", "disk_mib", "bytes_per_doc", "send_s", "settle_s")


def main() -> int:
    out, corpus, rounds = Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
    rows = {arm: [row(out, corpus, arm, k) for k in range(1, rounds + 1)] for arm in ("S", "X")}
    print(f"{'arm':<4} {'metric':<13} {'rounds':<32} median")
    med: dict[str, dict[str, float]] = {}
    for arm, rs in rows.items():
        med[arm] = {}
        for m in METRICS:
            vals = [r[m] for r in rs]
            med[arm][m] = statistics.median(vals)
            print(f"{arm:<4} {m:<13} {', '.join(f'{v:.4g}' for v in vals):<40} {med[arm][m]:.4g}")
    for m in METRICS:
        print(f"S/X {m}: {med['S'][m] / med['X'][m]:.3f}")
    (out / "summary.json").write_text(json.dumps({"rows": rows, "median": med}, indent=2) + "\n")
    docs = {r["docs"] for arm in rows for r in rows[arm]}
    if len(docs) != 1:
        print(f"documents differ between runs: {sorted(docs)}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
