#!/usr/bin/env python3
"""engine-stage-split: a sampled profile per class on one arm.

  esp_prof.py HARNESS SF LATDIR CLIENT RUN DATA PORT CORPUS QUERIES OUT SECS

Starts RUN on DATA (no stamps), warms every query once, then runs each class's kept queries (their range draws, in
a loop long enough to outlast the sampler) on latstamp's keep-alive connection while macOS `sample` takes the server
for SECS seconds at 1 ms: OUT.<class>.txt per class. Each block's server CPU per request by thread name goes to
OUT.json.
"""

from __future__ import annotations

import json
import math
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import threadcpu  # noqa: E402

CLASSES = ("and/count", "and/search", "phrase/count", "phrase/search")
LOW_MS = {"and/count": 0.15, "and/search": 0.33, "phrase/count": 0.14, "phrase/search": 0.19}  # fastest p50 seen


def main() -> None:
    harness, sf, latdir, client, run, data, port, corpus, qpath, out, secs = sys.argv[1:12]
    sys.path.insert(0, latdir)
    import floor_c  # pyrefly: ignore[missing-import]

    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{port}")
    schema = sy.Schema.load(corpus)
    queries = sy.load_queries(qpath)
    blocks: dict[str, list[Any]] = {}
    warm: list[Any] = []
    for q in queries:
        for cmd in ("search", "count"):
            cls = f"{q.cls}/{cmd}"
            if cls in CLASSES and not q.agg:
                blocks.setdefault(cls, []).extend(system.search_request(corpus, schema, q.vary(r, 7).as_command(cmd)) for r in range(10))
                warm.append(system.search_request(corpus, schema, q.as_command(cmd)))
    plan: list[tuple[str, Any]] = [("W", r) for r in warm]
    counts: dict[str, int] = {}
    for cls in CLASSES:
        reps = math.ceil((float(secs) + 2.0) * 1000 / LOW_MS[cls] / len(blocks[cls]))
        counts[cls] = reps * len(blocks[cls])
        plan.append(("P", cls))
        plan += [("T", r) for _ in range(reps) for r in blocks[cls]]
    plan.append(("P", "end"))
    os.environ.pop("XAPIAND_QFC_STAMPS", None)
    system.start(sy.Launch(run, data, int(port), cpus=4, shards=1, keep=True))
    state: dict[str, Any] = {"at": 0, "sampler": None, "snap": None}
    per: dict[str, Any] = {}
    try:
        pid = int(subprocess.run(["lsof", "-ti", f"tcp:{port}", "-sTCP:LISTEN"], capture_output=True, text=True,
                                 check=True).stdout.split()[0])  # fmt: skip

        def pause(label: str) -> None:
            i = state["at"]
            if state["sampler"] is not None:
                state["sampler"].wait()
                cls = CLASSES[i - 1]
                t1, after = time.monotonic(), threadcpu.threads(pid)
                t0, before = state["snap"]
                per[cls]["sampled_secs"] = t1 - t0
                per[cls]["threads_ms_per_s"] = {}
                for h, (name, ms) in after.items():
                    key = name or "?"
                    d = ms - before.get(h, (name, 0.0))[1]
                    if d > 0:
                        per[cls]["threads_ms_per_s"][key] = per[cls]["threads_ms_per_s"].get(key, 0.0) + d / (t1 - t0)
            state["sampler"] = None
            if label in CLASSES:
                per[label] = {"requests": counts[label]}
                state["snap"] = (time.monotonic(), threadcpu.threads(pid))
                state["sampler"] = subprocess.Popen(["sample", str(pid), secs, "1", "-mayDie", "-file", f"{out}.{label.replace('/', '-')}.txt"],
                                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)  # fmt: skip
                time.sleep(0.3)
            state["at"] = i + 1

        rows = floor_c.replay(client, int(port), plan, headers=("Response-Time",), on_pause=pause)
    finally:
        if state["sampler"] is not None:
            state["sampler"].wait()
        system.stop()
    at = 0
    for cls in CLASSES:
        n = counts[cls]
        walls = sorted(int(r[1]) for r in rows[at : at + n])
        bad = sum(1 for r in rows[at : at + n] if int(r[0]) >= 300)
        at += n
        per[cls]["wall_p50_us"] = walls[len(walls) // 2] / 1e3
        per[cls]["failed"] = bad
    Path(f"{out}.json").write_text(json.dumps({"run": run, "secs": float(secs), "classes": per}, indent=1) + "\n")
    print(json.dumps(per, indent=1))


if __name__ == "__main__":
    main()
