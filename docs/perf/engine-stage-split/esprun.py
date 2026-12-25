#!/usr/bin/env python3
"""engine-stage-split: one pass of the stage probe on one arm (query-fixed-cost's stamprun.py, extended).

  esprun.py HARNESS SF LATDIR CLIENT RUN DATA PORT CORPUS QUERIES RUNS OUT [STAMPS [POINTS]]

POINTS (XAPIAND_QFC_POINTS) limits the probe to the points it names. At every block boundary it also reads
each server thread's CPU (proc_pidinfo), so a block's CPU per request is split by thread name.

Starts RUN (a binary or wrapper) on DATA (a driver load left it), with XAPIAND_QFC_STAMPS=STAMPS when given (a probe
build), warms every query once, then runs each class as one block on latstamp's keep-alive connection: the floor (a
missing-id GET) and the `and` and phrase queries as count and search, each RUNS times at its range draws; QFC_CLASSES
(comma-separated) names other classes, the C-logs agg classes (search only) among them. Writes OUT
(JSON): per timed request its class, status, latstamp's start and wall (ns, CLOCK_MONOTONIC), Response-Time,
Operation-Time; per block the server's CPU per request; and, for a probe, every stamp (point, ns, thread, id).
"""

from __future__ import annotations

import ctypes
import json
import os
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import threadcpu  # noqa: E402
from typing import Any

CLASSES = tuple(os.environ.get("QFC_CLASSES", "floor,and/count,and/search,phrase/count,phrase/search").split(","))
FLOOR_N = 300


class RusageV0(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_uint8 * 16), ("user", ctypes.c_uint64), ("system", ctypes.c_uint64),
                ("pkg_idle_wkups", ctypes.c_uint64), ("interrupt_wkups", ctypes.c_uint64),
                ("pageins", ctypes.c_uint64), ("wired", ctypes.c_uint64), ("resident", ctypes.c_uint64),
                ("footprint", ctypes.c_uint64), ("start", ctypes.c_uint64), ("exit", ctypes.c_uint64)]  # fmt: skip


class Timebase(ctypes.Structure):
    _fields_ = [("numer", ctypes.c_uint32), ("denom", ctypes.c_uint32)]


def server_cpu_ms(pid: int) -> tuple[float, int]:
    libproc, libc = (
        ctypes.CDLL("/usr/lib/libproc.dylib"),
        ctypes.CDLL("/usr/lib/libSystem.dylib"),
    )
    tb, ri = Timebase(), RusageV0()
    libc.mach_timebase_info(ctypes.byref(tb))
    if libproc.proc_pid_rusage(pid, 0, ctypes.byref(ri)) != 0:
        raise OSError(f"proc_pid_rusage({pid})")
    return (ri.user + ri.system) * tb.numer / tb.denom / 1e6, int(
        ri.pkg_idle_wkups + ri.interrupt_wkups
    )


def read_stamps(path: str) -> list[tuple[int, int, int, int]]:
    with open(path, "rb") as fh:
        n, cap = struct.unpack("<QQ", fh.read(16))
        n = min(n, cap)
        raw = fh.read(16 * n)
    return [struct.unpack_from("<QIHH", raw, 16 * i) for i in range(n)]


def secs_ns(h: str) -> int | None:
    try:
        return round(float(h) * 1e9)
    except ValueError:
        return None


def main() -> None:
    harness, sf, latdir, client, run, data, port, corpus, qpath, runs, out = sys.argv[
        1:12
    ]
    stamps = sys.argv[12] if len(sys.argv) > 12 else ""
    points = sys.argv[13] if len(sys.argv) > 13 else ""
    sys.path.insert(0, latdir)
    import floor_c  # pyrefly: ignore[missing-import]

    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{port}")
    schema = sy.Schema.load(corpus)
    queries = sy.load_queries(qpath)
    blocks: dict[str, list[Any]] = {"floor": [system.floor_request(corpus)] * FLOOR_N}
    warm: list[Any] = []
    for q in queries:
        for cmd in ("search", "count"):
            cls = f"{q.cls}/{cmd}"
            if cls in CLASSES and (not q.agg or cmd == "search"):
                blocks.setdefault(cls, []).extend(
                    system.search_request(corpus, schema, q.vary(r, 7).as_command(cmd))
                    for r in range(int(runs))
                )
                warm.append(system.search_request(corpus, schema, q.as_command(cmd)))
    plan: list[tuple[str, Any]] = [("W", r) for r in warm]
    for cls in CLASSES:
        plan.append(("P", cls))
        plan += [("T", r) for r in blocks[cls]]
    plan.append(("P", "end"))
    if stamps:
        os.environ["XAPIAND_QFC_STAMPS"] = stamps
    else:
        os.environ.pop("XAPIAND_QFC_STAMPS", None)
    if points:
        os.environ["XAPIAND_QFC_POINTS"] = points
    else:
        os.environ.pop("XAPIAND_QFC_POINTS", None)
    system.start(sy.Launch(run, data, int(port), cpus=4, shards=1, keep=True))
    try:
        pid = int(subprocess.run(["lsof", "-ti", f"tcp:{port}", "-sTCP:LISTEN"], capture_output=True, text=True,
                                 check=True).stdout.split()[0])  # fmt: skip
        cpu: list[tuple[float, int]] = []
        per_thread: list[dict[int, tuple[str, float]]] = []

        def pause(_label: str) -> None:
            cpu.append(server_cpu_ms(pid))
            per_thread.append(threadcpu.threads(pid))

        rows = floor_c.replay(client, int(port), plan, headers=("Response-Time", "Operation-Time"),
                              on_pause=pause)  # fmt: skip
    finally:
        system.stop()
        os.environ.pop("XAPIAND_QFC_STAMPS", None)
        os.environ.pop("XAPIAND_QFC_POINTS", None)
    reqs: list[dict[str, Any]] = []
    per_block: dict[str, dict[str, float]] = {}
    at = 0
    for i, cls in enumerate(CLASSES):
        n = len(blocks[cls])
        for r in rows[at : at + n]:
            reqs.append({"cls": cls, "status": int(r[0]), "ns": int(r[1]), "t0": int(r[3]),
                         "rt": secs_ns(r[4]), "ot": secs_ns(r[5])})  # fmt: skip
        at += n
        threads: dict[str, float] = {}
        for h, (name, ms) in per_thread[i + 1].items():
            before = per_thread[i].get(h, (name, 0.0))[1]
            key = name or "?"
            threads[key] = threads.get(key, 0.0) + (ms - before) / n
        per_block[cls] = {
            "server_cpu_ms": (cpu[i + 1][0] - cpu[i][0]) / n,
            "wakeups": (cpu[i + 1][1] - cpu[i][1]) / n,
            "threads_ms": {k: v for k, v in sorted(threads.items()) if v > 0},
            "nthreads": len(per_thread[i + 1]),
        }
    bad = [r for r in reqs if r["cls"] != "floor" and r["status"] >= 300]
    if bad:
        raise SystemExit(f"{len(bad)} query responses failed, the first {bad[0]}")
    result: dict[str, Any] = {"run": run, "probe": bool(stamps), "points": points, "runs": int(runs), "requests": reqs,
                              "blocks": per_block}  # fmt: skip
    if stamps:
        result["stamps"] = read_stamps(stamps)
        os.unlink(stamps)
    Path(out).write_text(json.dumps(result) + "\n")
    print(
        f"{run}: {len(reqs)} requests, {len(result.get('stamps', []))} stamps -> {out}"
    )


if __name__ == "__main__":
    main()
