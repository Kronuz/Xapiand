#!/usr/bin/env python3
"""Per class, a request's wall time through latclient split by what the server reports (D224; README.md).

  stage.py HARNESS SF CLIENT BIN WORKDIR PORT CORPUS QUERIES RUNS OUT

Starts BIN on WORKDIR's data (a driver load left it), warms every query once, then runs each class as one block on one
keep-alive connection: the client floor (a missing-id GET) first, then each class's queries RUNS times each. Per
request: latclient's wall, its own thread CPU, the server's Response-Time (the Request's construction to the status
line) and Operation-Time (open, parse, search, hits), the body's bytes. Per block, the server process's CPU per request
(macOS proc_pid_rusage). OUT gets the means and p50s.
"""

from __future__ import annotations

import ctypes
import json
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
import floor_c  # pyrefly: ignore[missing-import]  # beside this script


class RusageV0(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_uint8 * 16), ("user", ctypes.c_uint64), ("system", ctypes.c_uint64),
                ("pkg_idle_wkups", ctypes.c_uint64), ("interrupt_wkups", ctypes.c_uint64),
                ("pageins", ctypes.c_uint64), ("wired", ctypes.c_uint64), ("resident", ctypes.c_uint64),
                ("footprint", ctypes.c_uint64), ("start", ctypes.c_uint64), ("exit", ctypes.c_uint64)]  # fmt: skip


class Timebase(ctypes.Structure):
    _fields_ = [("numer", ctypes.c_uint32), ("denom", ctypes.c_uint32)]


def server_cpu_ms(pid: int) -> float:
    libproc, libc = ctypes.CDLL("/usr/lib/libproc.dylib"), ctypes.CDLL("/usr/lib/libSystem.dylib")
    tb, ri = Timebase(), RusageV0()
    libc.mach_timebase_info(ctypes.byref(tb))
    if libproc.proc_pid_rusage(pid, 0, ctypes.byref(ri)) != 0:
        raise OSError(f"proc_pid_rusage({pid})")
    return (ri.user + ri.system) * tb.numer / tb.denom / 1e6


def pct(v: list[float], p: float) -> float | None:
    if not v:
        return None
    v = sorted(v)
    return v[min(len(v) - 1, round(p / 100 * (len(v) - 1)))]


def secs_ms(h: str) -> float | None:
    try:
        return float(h) * 1000.0
    except ValueError:
        return None


def main() -> None:
    harness, sf, client, binary, workdir, port, corpus, qpath, runs, out = sys.argv[1:11]
    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{port}")
    schema = sy.Schema.load(corpus)
    queries = sy.load_queries(qpath)
    blocks: dict[str, list[Any]] = {"floor": [system.floor_request(corpus)] * max(10 * int(runs), 100)}
    for q in queries:
        for cmd in ("search",) if q.agg else ("search", "count"):
            blocks.setdefault(f"{q.cls}/{cmd}", []).extend(
                system.search_request(corpus, schema, q.vary(r, 7).as_command(cmd)) for r in range(int(runs))
            )
    plan: list[tuple[str, Any]] = []
    for q in queries:
        for cmd in ("search",) if q.agg else ("search", "count"):
            plan.append(("W", system.search_request(corpus, schema, q.as_command(cmd))))
    for cls, reqs in blocks.items():
        plan.append(("P", cls))
        plan += [("T", r) for r in reqs]
    plan.append(("P", "end"))
    system.start(sy.Launch(binary, workdir, int(port), cpus=4, shards=1, keep=True))
    try:
        pid = int(subprocess.run(["lsof", "-ti", f"tcp:{port}", "-sTCP:LISTEN"], capture_output=True, text=True,
                                 check=True).stdout.split()[0])  # fmt: skip
        cpu: list[float] = []

        def read_cpu(_label: str) -> None:
            cpu.append(server_cpu_ms(pid))

        rows = floor_c.replay(client, int(port), plan, thread_cpu=True,
                              headers=("Response-Time", "Operation-Time"),
                              on_pause=read_cpu)  # fmt: skip
    finally:
        system.stop()
    summary: dict[str, dict[str, float | int | None]] = {}
    at = 0
    for i, (cls, reqs) in enumerate(blocks.items()):
        n = len(reqs)
        part = rows[at : at + n]
        at += n
        bad = sum(1 for r in part if int(r[0]) >= 300) if cls != "floor" else 0
        if bad:
            raise RuntimeError(f"{cls}: {bad} of {n} responses failed")
        rec = [
            {"total": int(r[1]) / 1e6, "cpu": int(r[3]) / 1e6, "bytes": float(r[2]), "response": secs_ms(r[4]),
             "operation": secs_ms(r[5])}
            for r in part
        ]  # fmt: skip
        s: dict[str, float | int | None] = {"n": n, "server_cpu_mean": (cpu[i + 1] - cpu[i]) / n}
        for f in ("total", "cpu", "response", "operation", "bytes"):
            v = [y for x in rec if (y := x[f]) is not None]
            s[f"{f}_p50"] = pct(v, 50)
            s[f"{f}_mean"] = statistics.fmean(v) if v else None
        gap = [x["total"] - x["cpu"] - x["response"] for x in rec if x["response"] is not None]
        s["outside_p50"] = pct(gap, 50)
        s["outside_mean"] = statistics.fmean(gap) if gap else None
        summary[cls] = s
    Path(out).write_text(json.dumps({"binary": binary, "client": "latclient", "runs": int(runs), "classes": summary},
                                    indent=1) + "\n")  # fmt: skip
    cols = ("total_p50", "total_mean", "cpu_mean", "response_mean", "operation_mean", "outside_mean",
            "server_cpu_mean", "bytes_mean")  # fmt: skip
    print(f"{binary}\n{'class':18} {'n':>5} " + " ".join(f"{c[:11]:>11}" for c in cols))
    for cls, s in summary.items():
        print(
            f"{cls:18} {s['n']:5} "
            + " ".join(f"{s[c]:11.4f}" if isinstance(s[c], float) else f"{'-':>11}" for c in cols)
        )


if __name__ == "__main__":
    main()
