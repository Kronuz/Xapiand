#!/usr/bin/env python3
"""closing_profile.py -- where S's bulk indexing time goes (docs/perf/indexing-profile.md), macOS.

  closing_profile.py load --harness H --bin S --corpus C --docs F --limit N --out O [--runs 4x1000,...]
          [--sample 4x1000] [--count DYLIB]
      One fresh server per run, loaded through the closing harness's `load_index` (the speed floor's T1/T2) with
      CLIENTSxBATCH. Each run records the wall time to searchable, the server's CPU seconds over it (task info), every
      thread's CPU and its run state every 10 ms (libproc), and each bulk request's client-side latency.
      --sample runs one more load of that shape under macOS `sample` (1 ms) for the median plain load's length.
      --count runs one more load with DYLIB (harness/bench/count_interpose.c) inserted: allocations by site and
      every data sync, from the load's first request to searchable, symbolized with atos.
  closing_profile.py split SAMPLE [--thread-map]
      The stage split of a `sample` call graph: each thread's busy and waiting samples, and the busy samples by stage.

O gets run-K.json per run, sample.txt, counts.txt, counts.json and summary.json.
"""

from __future__ import annotations

import argparse
import contextlib
import ctypes
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any

# -- libproc: per-thread CPU and run state of another process (same user)

PROC_PIDTASKINFO, PROC_PIDTHREADINFO, PROC_PIDLISTTHREADS = 4, 5, 6
RUN_STATES = {1: "running", 2: "stopped", 3: "waiting", 4: "uninterruptible", 5: "halted"}


class ThreadInfo(ctypes.Structure):
    _fields_ = [
        ("user", ctypes.c_uint64),
        ("system", ctypes.c_uint64),
        ("cpu_usage", ctypes.c_int32),
        ("policy", ctypes.c_int32),
        ("run_state", ctypes.c_int32),
        ("flags", ctypes.c_int32),
        ("sleep_time", ctypes.c_int32),
        ("curpri", ctypes.c_int32),
        ("priority", ctypes.c_int32),
        ("maxpriority", ctypes.c_int32),
        ("name", ctypes.c_char * 64),
    ]


class TaskInfo(ctypes.Structure):
    _fields_ = [
        ("virtual_size", ctypes.c_uint64),
        ("resident_size", ctypes.c_uint64),
        ("total_user", ctypes.c_uint64),
        ("total_system", ctypes.c_uint64),
        ("threads_user", ctypes.c_uint64),
        ("threads_system", ctypes.c_uint64),
        *((n, ctypes.c_int32) for n in ("policy", "faults", "pageins", "cow_faults", "msgs_sent", "msgs_received",
                                         "syscalls_mach", "syscalls_unix", "csw", "threadnum", "numrunning",
                                         "priority")),
    ]  # fmt: skip


class Timebase(ctypes.Structure):
    _fields_ = [("numer", ctypes.c_uint32), ("denom", ctypes.c_uint32)]


libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib", use_errno=True)
libc.proc_pidinfo.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_int]
_tb = Timebase()
libc.mach_timebase_info(ctypes.byref(_tb))
TICK_NS = _tb.numer / _tb.denom  # task totals are in Mach ticks; thread times are in ns


def task_cpu_s(pid: int) -> float:
    ti = TaskInfo()
    if libc.proc_pidinfo(pid, PROC_PIDTASKINFO, 0, ctypes.byref(ti), ctypes.sizeof(ti)) <= 0:
        return float("nan")
    return (ti.total_user + ti.total_system) * TICK_NS / 1e9


def threads(pid: int) -> dict[int, tuple[str, float, str]]:
    """tid -> (name, CPU seconds, run state)."""
    buf = (ctypes.c_uint64 * 1024)()
    n = libc.proc_pidinfo(pid, PROC_PIDLISTTHREADS, 0, buf, ctypes.sizeof(buf))
    out: dict[int, tuple[str, float, str]] = {}
    for i in range(max(n, 0) // 8):
        th = ThreadInfo()
        if libc.proc_pidinfo(pid, PROC_PIDTHREADINFO, buf[i], ctypes.byref(th), ctypes.sizeof(th)) <= 0:
            continue
        name = th.name.decode(errors="replace") or "-"
        out[int(buf[i])] = (name, (th.user + th.system) / 1e9, RUN_STATES.get(th.run_state, str(th.run_state)))
    return out


class ThreadSampler(threading.Thread):
    """Every `every` seconds: each thread's CPU time and run state, binned by the driver's current phase."""

    def __init__(self, pid: int, every: float = 0.01) -> None:
        super().__init__(daemon=True)
        self.pid, self.every = pid, every
        self.phase = "setup"
        self.halt = threading.Event()
        self.states: dict[str, dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
        self.cpu: dict[str, dict[int, list[float]]] = defaultdict(dict)  # phase -> tid -> [first, last]
        self.names: dict[int, str] = {}
        self.ticks: Counter[str] = Counter()

    def run(self) -> None:
        while not self.halt.is_set():
            phase = self.phase
            self.ticks[phase] += 1
            for tid, (name, cpu, state) in threads(self.pid).items():
                self.names[tid] = name
                self.states[phase][tid][state] += 1
                span = self.cpu[phase].setdefault(tid, [cpu, cpu])
                span[1] = cpu
            self.halt.wait(self.every)

    def finish(self) -> None:
        self.halt.set()
        self.join()

    def report(self, phase: str) -> list[dict[str, Any]]:
        rows = []
        for tid, (first, last) in self.cpu.get(phase, {}).items():
            st = self.states[phase][tid]
            total = sum(st.values())
            rows.append(
                {
                    "tid": tid,
                    "name": self.names.get(tid, "-"),
                    "cpu_s": round(last - first, 4),
                    "running": round(st["running"] / total, 3) if total else 0.0,
                    "samples": total,
                }
            )
        rows.sort(key=lambda r: -r["cpu_s"])
        return rows


# -- the load


def harness_modules(harness: Path) -> tuple[Any, Any]:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import closing_floor  # the speed floor's adapter of the closing harness (X's sort form)

    sy = closing_floor.adapt(harness)
    import loadtest as lt  # pyrefly: ignore[missing-import]  # the closing harness's, from --harness

    return sy, lt


def shape(text: str) -> tuple[int, int]:
    c, b = text.split("x")
    return int(c), int(b)


def one_load(args: argparse.Namespace, sy: Any, lt: Any, k: int, clients: int, batch: int, mode: str,
             sample_s: float = 0.0) -> dict[str, Any]:  # fmt: skip
    out = Path(args.out)
    port = args.port
    target = f"127.0.0.1:{port}"
    system = sy.make("xapiand", target)
    schema = sy.Schema.load(args.corpus)
    workdir = out / "work" / f"run-{k}"
    ctl = out / "ctl"
    prefix: tuple[str, ...] = ()
    if mode == "count":
        ctl.mkdir(parents=True, exist_ok=True)
        for f in ctl.iterdir():
            f.unlink()
        prefix = ("/usr/bin/env", f"DYLD_INSERT_LIBRARIES={os.path.abspath(args.count)}", f"COUNT_CTL={ctl}")
    system.start(sy.Launch(os.path.abspath(args.bin), str(workdir), port, cpus=args.cpus, shards=1, prefix=prefix))
    pid = system.pid
    assert pid is not None
    requests: list[tuple[float, float, int]] = []
    plain_call = sy.Client.call

    def timed_call(self: Any, req: Any) -> tuple[int, bytes]:
        t0 = time.perf_counter()
        res = plain_call(self, req)
        if req.method == "RESTORE":
            requests.append((t0, time.perf_counter(), len(req.body)))
        return res

    marks: dict[str, float] = {}
    plain_wait = system.wait_count

    def wait_count(client: Any, index: str, schema_: Any, want: int, wait: float = 120.0) -> int:
        got = plain_wait(client, index, schema_, want, wait)
        marks["searchable"] = time.perf_counter()
        marks["cpu_searchable"] = task_cpu_s(pid)
        sampler.phase = "after"
        if mode == "count":
            (ctl / "dump").touch()
        return got

    system.wait_count = wait_count
    sampler = ThreadSampler(pid)
    sampler.start()
    prof = None
    try:
        time.sleep(0.5)
        if mode == "count":
            (ctl / "reset").touch()
            time.sleep(0.2)
        if mode == "sample":
            argv = ["sample", str(pid), str(max(1, round(sample_s))), "1", "-mayDie", "-file", str(out / "sample.txt")]
            prof = subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        sy.Client.call = timed_call
        marks["start"] = time.perf_counter()
        marks["cpu_start"] = task_cpu_s(pid)
        sampler.phase = "load"
        res = lt.load_index(system, target, args.corpus, schema, args.docs, args.limit, clients, batch)
        marks["end"] = time.perf_counter()
        marks["cpu_end"] = task_cpu_s(pid)
    finally:
        sy.Client.call = plain_call
        sampler.finish()
        if prof is not None:
            prof.wait(timeout=120)
        if mode == "count":
            for _ in range(200):
                if (ctl / "counts.txt").exists():
                    break
                time.sleep(0.05)
        system.stop()
    wall = marks["searchable"] - marks["start"]
    cpu = marks["cpu_searchable"] - marks["cpu_start"]
    lat = sorted(b - a for a, b, _ in requests)
    # Requests in flight over time: the server's concurrency as the clients saw it.
    busy = sum(b - a for a, b, _ in requests)
    seg_files = sum(1 for p in (workdir / "data").rglob("*") if p.is_file())
    row = {
        "run": k,
        "mode": mode,
        "clients": clients,
        "batch_docs": batch,
        "docs": res["docs"],
        "ok": res["ok"],
        "requests": len(requests),
        "wall_s": round(wall, 3),
        "docs_per_sec": round(res["docs"] / wall),
        "cpu_s": round(cpu, 3),
        "cpu_s_per_1000_docs": round(cpu / res["docs"] * 1000, 4),
        "cores_used": round(cpu / wall, 2),
        "cpu_after_searchable_s": round(marks["cpu_end"] - marks["cpu_searchable"], 3),
        "after_searchable_s": round(marks["end"] - marks["searchable"], 3),
        "request_ms": {
            "p50": round(statistics.median(lat) * 1000, 2) if lat else None,
            "p90": round(lat[int(len(lat) * 0.9)] * 1000, 2) if lat else None,
            "max": round(lat[-1] * 1000, 2) if lat else None,
        },
        "requests_in_flight": round(busy / wall, 2),
        "files_after": seg_files,
        "phase_seconds": res.get("phase_seconds"),
        "threads_load": sampler.report("load"),
        "sampler_ticks": sampler.ticks["load"],
    }
    (out / f"run-{k}.json").write_text(json.dumps(row, indent=2) + "\n")
    shutil.rmtree(workdir, ignore_errors=True)  # an index per run: 100-200 MB each
    print(
        f"[profile] run {k} {mode} {clients}x{batch}: {row['docs_per_sec']} docs/s, {row['wall_s']} s, "
        f"{row['cpu_s_per_1000_docs']} CPU-s/1000 docs, {row['cores_used']} cores, request p50 "
        f"{row['request_ms']['p50']} ms, {row['requests_in_flight']} in flight",
        file=sys.stderr,
        flush=True,
    )
    return row


def symbolize(binary: str, base: str, addrs: list[str]) -> dict[str, str]:
    out: dict[str, str] = {}
    for i in range(0, len(addrs), 400):
        chunk = addrs[i : i + 400]
        res = subprocess.run(["atos", "-o", binary, "-l", base, *chunk], capture_output=True, text=True, check=False)
        for a, line in zip(chunk, res.stdout.splitlines(), strict=False):
            out[a] = re.sub(r" \(in [^)]*\)", "", line.strip())
    return out


def counts(args: argparse.Namespace, docs: int, requests: int) -> dict[str, Any]:
    text = (Path(args.out) / "ctl" / "counts.txt").read_text()
    (Path(args.out) / "counts.txt").write_text(text)
    base, lost, writes = "0x0", 0, (0, 0)
    allocs: list[tuple[int, int, str, str]] = []
    syncs: list[tuple[int, int, int, int, str]] = []
    for line in text.splitlines():
        f = line.split()
        if f[0] == "image":
            base = f[1]
        elif f[0] == "lost":
            lost = int(f[1])
        elif f[0] == "writes":
            writes = (int(f[1]), int(f[2]))
        elif f[0] == "alloc":
            allocs.append((int(f[1]), int(f[2]), f[3], f[4]))
        elif f[0] == "sync":
            syncs.append((int(f[1]), int(f[2]), int(f[3]), int(f[4]), f[5]))
    addrs = sorted({a for _, _, a, _ in allocs} | {b for *_, b in allocs} | {s for *_, s in syncs} - {"0x0", "0"})
    names = symbolize(os.path.abspath(args.bin), base, addrs)
    total_calls = sum(c for c, *_ in allocs)
    total_bytes = sum(b for _, b, *_ in allocs)
    by_site: dict[str, list[int]] = defaultdict(lambda: [0, 0])
    by_pair: dict[tuple[str, str], list[int]] = defaultdict(lambda: [0, 0])
    for c, b, a, p in allocs:
        site = names.get(a, a)
        by_site[site][0] += c
        by_site[site][1] += b
        by_pair[(site, names.get(p, p))][0] += c
        by_pair[(site, names.get(p, p))][1] += b
    top = sorted(by_site.items(), key=lambda kv: -kv[1][1])[:40]
    top_pairs = sorted(by_pair.items(), key=lambda kv: -kv[1][1])[:40]
    kinds = ["fsync", "fdatasync", "F_FULLFSYNC", "F_BARRIERFSYNC"]
    sync_by: dict[str, Counter[str]] = defaultdict(Counter)
    for kind, _fd, _t, _d, s in syncs:
        sync_by[kinds[kind]][names.get(s, s)] += 1
    return {
        "docs": docs,
        "requests": requests,
        "lost_sites": lost,
        "alloc_calls": total_calls,
        "alloc_bytes": total_bytes,
        "alloc_calls_per_doc": round(total_calls / docs, 1),
        "alloc_bytes_per_doc": round(total_bytes / docs, 1),
        "top_sites": [{"site": s, "calls": c, "bytes": b, "bytes_per_doc": round(b / docs, 1)} for s, (c, b) in top],
        "top_pairs": [
            {"site": s, "caller": p, "calls": c, "bytes": b, "bytes_per_doc": round(b / docs, 1)}
            for (s, p), (c, b) in top_pairs
        ],
        "writes": {"calls": writes[0], "bytes": writes[1], "bytes_per_doc": round(writes[1] / docs, 1)},
        "syncs": {
            "total": len(syncs),
            "per_1000_docs": round(len(syncs) / docs * 1000, 2),
            "per_request": round(len(syncs) / max(requests, 1), 2),
            "seconds": round(sum(d for *_, d, _ in syncs) / 1e9, 3),
            "by_kind_and_site": {k: dict(v.most_common(12)) for k, v in sync_by.items()},
            "starts_s": [round(t / 1e9, 4) for _, _, t, _, _ in sorted(syncs, key=lambda s: s[2])],
        },
    }


def load(args: argparse.Namespace) -> int:
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    sy, lt = harness_modules(Path(args.harness).resolve())
    rows: list[dict[str, Any]] = []
    k = 0
    for spec in args.runs.split(","):
        k += 1
        rows.append(one_load(args, sy, lt, k, *shape(spec), "plain"))
    summary: dict[str, Any] = {"plain": rows}
    if args.sample:
        c, b = shape(args.sample)
        same = [r["wall_s"] for r in rows if (r["clients"], r["batch_docs"]) == (c, b)]
        k += 1
        summary["sample"] = one_load(args, sy, lt, k, c, b, "sample", (statistics.median(same) if same else 10.0) + 1)
    if args.count:
        c, b = shape(args.sample or args.runs.split(",")[0])
        k += 1
        row = one_load(args, sy, lt, k, c, b, "count")
        summary["count"] = row
        result = counts(args, row["docs"], row["requests"])
        (out / "counts.json").write_text(json.dumps(result, indent=2) + "\n")
        print(
            f"[profile] counts: {result['alloc_bytes_per_doc']} bytes and {result['alloc_calls_per_doc']} "
            f"allocations a document; {result['syncs']['total']} syncs ({result['syncs']['per_1000_docs']} per "
            f"1000 docs, {result['syncs']['per_request']} per request, {result['syncs']['seconds']} s)",
            file=sys.stderr,
        )
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    return 0


# -- the stage split of a `sample` call graph

NODE = re.compile(r"^([ +!:|]*)(\d+) (.*)$")
WAITS = (
    "__psynch_cvwait", "__psynch_mutexwait", "kevent", "__semwait_signal", "__workq_kernreturn", "mach_msg",
    "__select", "nanosleep", "__ulock_wait", "semaphore_wait", "__read_nocancel", "__accept", "poll", "__wait4",
    "__sigsuspend", "_pthread_cond_wait", "__recvfrom", "read ", "__pselect", "kevent64", "__sleep",
)  # fmt: skip
SYNC_LEAVES = ("fcntl", "fsync", "fdatasync")


def parse_sample(path: str) -> list[dict[str, Any]]:
    """Threads of a `sample` call graph: name, total samples, and every root-to-leaf path with its self count."""
    lines = Path(path).read_text(errors="replace").splitlines()
    try:
        start = next(i for i, ln in enumerate(lines) if ln.startswith("Call graph:")) + 1
    except StopIteration:
        raise SystemExit(f"{path}: no call graph") from None
    threads_: list[dict[str, Any]] = []
    stack: list[tuple[int, int, str, list[int]]] = []  # depth, count, frame, children counts

    def close(to_depth: int) -> None:
        while stack and stack[-1][0] >= to_depth:
            _depth, count, _frame, kids = stack.pop()
            own = count - sum(kids)
            if own > 0 and threads_:
                threads_[-1]["paths"].append(([f for _, _, f, _ in stack] + [_frame], own))

    for ln in lines[start:]:
        if not ln.strip():
            break
        m = NODE.match(ln)
        if not m:
            continue
        depth = len(m.group(1))
        count = int(m.group(2))
        frame = re.sub(r"\s+\(in .*$", "", m.group(3)).strip()
        frame = re.sub(r"\s+\[0x[0-9a-f,]+\]$", "", frame)
        if depth <= 4:
            close(0)
            threads_.append({"name": frame, "samples": count, "paths": []})
            stack.append((depth, count, frame, []))
            continue
        close(depth)
        if stack:
            stack[-1][3].append(count)
        stack.append((depth, count, frame, []))
    close(0)
    return threads_


# First match wins, in this order; a busy sample's stage is the first rule whose frames its stack holds.
STAGES: list[tuple[str, tuple[str, ...]]] = [
    ("strata: background merge", ("merge_layout",)),
    ("strata: commit, segment build at each request's commit (JC)", ("call_work::run", "commit_files", "Shard::commit")),
    ("strata: apply of logged writes to the write buffer (JC)", ("apply_entry",)),
    ("journal group: other (JC)", ("group<ShardApplication>::drain",)),
    ("Xapiand: term generation (Schema::index)", ("GenerateTerms", "add_term", "index_term", "StrataDocument::add")),
    ("Xapiand: per-field specification copies (Schema::index)", ("specification_t::operator=", "specification_t::specification_t")),
    ("Xapiand: stored data, zstd per document", ("compress_zstd", "ZSTD_")),
    ("Xapiand: field mapping and data object build (Schema::index rest)", ("Schema::index",)),
    ("Xapiand: write encoding for the log (finalise_write)", ("finalise_write", "Shard::prepare", "StrataDocument::serialize", "write_document")),
    ("Xapiand: freeing request objects (MsgPack trees, batches)", ("~Admitted", "__base_destruct", "MsgPack::Body>::__on_zero_shared", "msgpack::v1::zone>::__on_zero_shared")),
    ("Xapiand: NDJSON decode to MsgPack", ("Request::append", "rapidjson", "parse_ahead", "feed_whole_body")),
    ("HTTP and reactor", ("reactor::Reactor", "TcpServer")),
    ("Xapiand: other DocIndexer", ("DocIndexer",)),
]  # fmt: skip


def stage_of(path: list[str]) -> str:
    leaf = path[-1]
    if leaf.startswith(SYNC_LEAVES):
        return "sync (fsync / F_FULLFSYNC)"
    if any(leaf.startswith(w.strip()) or w.strip() in leaf for w in WAITS):
        return "waiting"
    joined = " > ".join(path)
    for name, keys in STAGES:
        if any(k in joined for k in keys):
            return name
    return "other"


def split(args: argparse.Namespace) -> int:
    ths = parse_sample(args.sample)
    total = Counter()
    per_thread = []
    for th in ths:
        c = Counter()
        for path, own in th["paths"]:
            c[stage_of(path)] += own
        busy = sum(v for k, v in c.items() if k != "waiting")
        per_thread.append((th["name"], th["samples"], busy, c))
        for k, v in c.items():
            total[k] += v
    busy_all = sum(v for k, v in total.items() if k != "waiting")
    print(f"busy samples {busy_all}, waiting {total['waiting']}")
    for k, v in total.most_common():
        if k != "waiting":
            print(f"  {k:45s} {v:8d} {v / busy_all:6.1%}")
    print("threads (name, samples, busy):")
    for name, n, busy, c in sorted(per_thread, key=lambda t: -t[2])[: args.top]:
        top = ", ".join(f"{k} {v}" for k, v in c.most_common(4) if k != "waiting")
        print(f"  {name[:60]:60s} {n:6d} {busy:6d} {busy / max(n, 1):5.0%}  {top}")
    if args.other:
        leaves: Counter[str] = Counter()
        for th in ths:
            for path, own in th["paths"]:
                if stage_of(path) == args.other:
                    leaves[" > ".join(path[-args.depth :])] += own
        for k, v in leaves.most_common(args.top):
            print(f"{v:7d}  {k}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    ld = sub.add_parser("load")
    ld.add_argument("--harness", required=True)
    ld.add_argument("--bin", required=True)
    ld.add_argument("--corpus", choices=("wiki", "logs"), required=True)
    ld.add_argument("--docs", required=True, help="the corpus sample (ndjson)")
    ld.add_argument("--limit", type=int, required=True)
    ld.add_argument("--out", required=True)
    ld.add_argument("--runs", default="4x1000,4x1000,4x1000")
    ld.add_argument("--sample", default="")
    ld.add_argument("--count", default="", help="the count_interpose dylib")
    ld.add_argument("--cpus", type=int, default=4)
    ld.add_argument("--port", type=int, default=18994)
    sp = sub.add_parser("split")
    sp.add_argument("sample")
    sp.add_argument("--top", type=int, default=25)
    sp.add_argument("--other", default="", help="list the deepest frames of this stage")
    sp.add_argument("--depth", type=int, default=3)
    args = ap.parse_args()
    with contextlib.suppress(BrokenPipeError):
        return {"load": load, "split": split}[args.cmd](args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
