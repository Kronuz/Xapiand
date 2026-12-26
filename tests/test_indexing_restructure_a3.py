#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
"""A3's proof (docs/design/indexing-allocations.md, "Proof of A3"), pass or fail. macOS.

  test_indexing_restructure_a3.py --bin BIN --master-bin MASTER --out OUT [--corpora logs,wiki] [--port N]

Per corpus, three loads of BIN (closing_profile.py's `load`: 4 senders of 1,000-document RESTOREs, a fresh server
for a plain load and one for a load under count_interpose), and three plain loads of MASTER. Rows: allocations per
document of each counted load (the request path, the merges' sites, all), their median, and the plain servers'
peak RSS (sampled every 0.2 s), BIN's median beside MASTER's.

Fails (exit 1, a FAIL line each) when a load of BIN or MASTER is not `ok` or indexed other than the corpus's documents
(its summary.json), when a corpus's median is above its bar (59.0 per C-logs document, 91.06 per C-wiki article: 5x
under 295.2 / 455.3) or when BIN's median peak RSS is above MASTER's plus 2 x (P + R + width x B) per open indexer:
P the pending bound (PENDING_BYTES, one shard), B the region's block, width the server's cores, R a round's copy,
bounded here by R_FACTOR x the largest request's bytes, and one open indexer per sender.

Environment: A3_PROFILE (closing_profile.py), A3_HARNESS (the closing harness it loads), A3_INTERPOSE
(count_interpose.c), A3_SITES (sites_all.py: the sites by layer), XAPIAND_IR_CORPORA (the corpora's directory).
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import statistics
import subprocess
import sys
import threading
from dataclasses import dataclass
from pathlib import Path
from typing import override

CORPORA: dict[str, tuple[str, int, float]] = {
    "logs": ("sample-200000/logs.ndjson", 200_000, 59.0),
    "wiki": ("sample-50000/wiki.ndjson", 50_000, 91.06),
}
LOADS = 3
SENDERS, BATCH, CPUS = 4, 1000, 4
MIB = 1 << 20
P = 8 * MIB  # PENDING_BYTES: 8 x COMMAND_ENTRY_BYTES (src/database/handler.cc, command.h), one shard
B = 64 * 1024  # Region::BLOCK
R_FACTOR = 4  # a prepared document's region bytes per source byte, at most (its record, terms, positions, values)
MERGES = "merge (background)"


def need(name: str) -> str:
    value = os.environ.get(name, "")
    if not value:
        sys.exit(f"{name} is not set")
    return value


class Rss(threading.Thread):
    """The peak resident size (KiB) of each process running `binary`, in launch order."""

    def __init__(self, binary: str) -> None:
        super().__init__(daemon=True)
        self.binary = binary
        self.peak: dict[int, int] = {}
        self.order: list[int] = []
        self.done = threading.Event()

    @override
    def run(self) -> None:
        while not self.done.is_set():
            ps = subprocess.run(["ps", "-axo", "pid=,rss=,command="], capture_output=True, text=True, check=False)
            for line in ps.stdout.splitlines():
                cols = line.split(None, 2)
                if len(cols) == 3 and cols[2].split(" ", 1)[0] == self.binary:
                    pid, rss = int(cols[0]), int(cols[1])
                    if pid not in self.peak:
                        self.order.append(pid)
                    self.peak[pid] = max(self.peak.get(pid, 0), rss)
            self.done.wait(0.2)

    def peaks(self) -> list[int]:
        self.done.set()
        self.join()
        return [self.peak[pid] for pid in self.order]


@dataclass
class Count:
    total: float
    merges: float

    @property
    def request(self) -> float:
        return self.total - self.merges


def load(binary: str, corpus: str, out: Path, runs: str, port: int, dylib: str = "") -> list[int]:
    """One closing_profile load (a server per run); each server's peak RSS in KiB, in launch order."""
    f, n, _ = CORPORA[corpus]
    argv = [sys.executable, need("A3_PROFILE"), "load", "--harness", need("A3_HARNESS"), "--bin", binary]
    argv += ["--corpus", corpus, "--docs", str(Path(need("XAPIAND_IR_CORPORA")) / f), "--limit", str(n)]
    argv += ["--out", str(out), "--runs", runs, "--cpus", str(CPUS), "--port", str(port)]
    if dylib:
        argv += ["--count", dylib]
    rss = Rss(binary)
    rss.start()
    try:
        subprocess.run(argv, check=True)
    finally:
        peaks = rss.peaks()
        shutil.rmtree(out / "work", ignore_errors=True)
    return peaks


def complete(out: Path, docs: int) -> list[str]:
    """Why the load in `out` does not count: a run not `ok` or with other than the corpus's documents; none when it does."""
    summary = json.loads((out / "summary.json").read_text())
    runs = [run for mode in summary.values() for run in (mode if isinstance(mode, list) else [mode])]
    wrong = [
        f"run {r['run']} ({r['mode']}): ok {r['ok']}, {r['docs']} documents"
        for r in runs
        if not r["ok"] or r["docs"] != docs
    ]
    return wrong if runs else ["no runs in summary.json"]


def counted(binary: str, out: Path, docs: int) -> Count:
    layers = out / "layers.txt"
    subprocess.run(
        [sys.executable, need("A3_SITES"), str(out / "ctl" / "counts.txt"), binary, str(docs), str(layers)], check=True
    )
    lines = layers.read_text().splitlines()
    total = float(lines[0].split()[-1])  # "docs N allocations M per_doc X"
    merges = 0.0
    for line in lines[1:]:
        if line.startswith("## "):
            break
        cols = line.split(None, 1)
        if len(cols) == 2 and cols[1] == MERGES:
            merges = float(cols[0])
    return Count(total, merges)


def largest_request(corpus: str) -> int:
    f, n, _ = CORPORA[corpus]
    largest = size = 0
    with open(Path(need("XAPIAND_IR_CORPORA")) / f, "rb") as fh:
        for i, line in enumerate(fh):
            if i == n:
                break
            if i % BATCH == 0:
                largest, size = max(largest, size), 0
            size += len(line)
    return max(largest, size)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--master-bin", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--corpora", default="logs,wiki")
    ap.add_argument("--port", type=int, default=19054)
    args = ap.parse_args()
    binary, master = os.path.abspath(args.bin), os.path.abspath(args.master_bin)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    dylib = str(out / "count_interpose.dylib")
    subprocess.run(["clang", "-O2", "-dynamiclib", "-o", dylib, need("A3_INTERPOSE")], check=True)
    failures: list[str] = []
    report: list[str] = []
    for corpus in args.corpora.split(","):
        _, docs, bar = CORPORA[corpus]
        counts: list[Count] = []
        rss: list[int] = []
        for k in range(1, LOADS + 1):
            o = out / corpus / f"load-{k}"
            shutil.rmtree(o, ignore_errors=True)
            peaks = load(binary, corpus, o, f"{SENDERS}x{BATCH}", args.port, dylib)
            if len(peaks) != 2:
                sys.exit(f"{corpus} load {k}: {len(peaks)} servers sampled, not a plain and a counted one")
            rss.append(peaks[0])  # the plain server's; the counted one runs under the interposer
            failures += [f"FAIL: {corpus} load {k}: {why}" for why in complete(o, docs)]
            counts.append(counted(binary, o, docs))
        master_rss = load(master, corpus, out / corpus / "master", ",".join([f"{SENDERS}x{BATCH}"] * LOADS), args.port)
        if len(master_rss) != LOADS:
            sys.exit(f"{corpus} master: {len(master_rss)} servers sampled, not {LOADS}")
        failures += [f"FAIL: {corpus} master: {why}" for why in complete(out / corpus / "master", docs)]
        median = statistics.median(c.total for c in counts)
        r = largest_request(corpus)
        bound_kib = SENDERS * 2 * (P + R_FACTOR * r + CPUS * B) // 1024
        head_kib, master_kib = statistics.median(rss), statistics.median(master_rss)
        report.append(f"## {corpus}, {docs} documents, {LOADS} loads")
        report.append("| Load | Request path | Merges | All |")
        report.append("|---|---|---|---|")
        for k, c in enumerate(counts, 1):
            report.append(f"| {k} | {c.request:.2f} | {c.merges:.2f} | {c.total:.2f} |")
        report.append(
            f"| median | {statistics.median(c.request for c in counts):.2f} | {statistics.median(c.merges for c in counts):.2f} | {median:.2f} (bar {bar}) |"
        )
        report.append(
            f"peak RSS KiB: head {rss} median {head_kib:.0f}; master {master_rss} median {master_kib:.0f}; bound master + {bound_kib} (R {r} bytes)"
        )
        if median > bar:
            failures.append(f"FAIL: {corpus}: median {median:.2f} allocations per document above {bar}")
        if head_kib > master_kib + bound_kib:
            failures.append(
                f"FAIL: {corpus}: median peak RSS {head_kib:.0f} KiB above master's {master_kib:.0f} + {bound_kib}"
            )
    text = "\n".join(report + failures + ["A3: " + ("FAIL" if failures else "PASS")]) + "\n"
    (out / "a3.txt").write_text(text)
    print(text, end="")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
