#!/usr/bin/env python3
"""closing_floor.py -- the speed floor (D198): the closing harness's S and X arms on one host, rounds interleaved.

  closing_floor.py prepare --harness H --data D --wiki-limit N --logs-limit M
      C-wiki and C-logs samples and their neutral query sets, through the closing harness's own fetch and query tools.
  closing_floor.py run --harness H --data D --out O --s BIN --x BIN --corpus wiki|logs --rounds 1,2 [--check]
      Per round, `loadtest.py` closing mode once per arm (T1/T2 load to searchable, T3 bytes, T4 latency at
      concurrency 1); odd rounds start with S, even with X. --check then starts both arms on the data the round left
      and runs the harness's D8 check (counts, S-against-X order, aggregation buckets).
  closing_floor.py report --out O [--rounds 1,2,3]
      The table of D198's margins: per metric the median and range over rounds of each arm and of the per-round S/X.

H is the closing harness's `harness/` directory (Xapiand:ec4e6d937 or later); X runs with `--solo` (single node, no
discovery or replication ports), as S is single-node. Layout: O/<corpus>/<arm>/r<k>.json, its log beside it.

Peak memory (D243), the same reading for both arms over the server's life to searchable: macOS
`ri_lifetime_max_phys_footprint` (proc_pid_rusage RUSAGE_INFO_V4), Linux the server's cgroup `memory.peak` (a
`--launch-prefix` scope of its own, `systemd-run --user --scope` by default). Peak RSS is reported beside it.
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.util
import hashlib
import importlib
import json
import math
import os
import platform
import statistics
import subprocess
import sys
import threading
import time
from dataclasses import replace
from pathlib import Path
from typing import Any

ARMS = ("S", "X")
# S/X at least 1.25 on documents a second (D198); at most 1.0 on p50 and p99 (D235); at most 1.0 on peak memory and
# index bytes; peak RSS is reported, not judged (D243).
MARGINS: dict[str, tuple[str, float]] = {
    "docs_per_sec": ("min", 1.25),
    "p50": ("max", 1.0),
    "p99": ("max", 1.0),
    "peak_memory": ("max", 1.0),
    "disk_bytes": ("max", 1.0),
    "peak_rss": ("info", 0.0),
}
# The `memory_source` each platform's peak memory must come from; a run that read anything else is not a row.
MEMORY_SOURCE = {"darwin": "phys_footprint", "linux": "cgroup"}


def log(msg: str) -> None:
    print(f"[floor {time.strftime('%H:%M:%S')}] {msg}", file=sys.stderr, flush=True)


def sample(data: Path, corpus: str, limit: int) -> Path:
    return data / "corpora" / f"sample-{limit}" / f"{corpus}.ndjson"


def queries(data: Path, corpus: str) -> Path:
    return data / "queries" / f"{corpus}.jsonl"


def prepare(args: argparse.Namespace) -> int:
    harness, data = Path(args.harness).resolve(), Path(args.data).resolve()
    env = dict(os.environ, CLOSING_DATA=str(data))
    fetch = ["bash", str(harness / "closing" / "fetch_corpus.sh")]
    steps = [
        [*fetch, "wiki", "--limit", str(args.wiki_limit)],
        [*fetch, "wiki-queries"],
        [*fetch, "logs", "--limit", str(args.logs_limit)],
    ]
    for argv in steps:
        log(" ".join(argv[1:]))
        subprocess.run(argv, env=env, check=True)
    (data / "queries").mkdir(parents=True, exist_ok=True)
    gen = [sys.executable, str(harness / "closing_queries.py")]
    source = data / "corpora" / "queries.txt"
    subprocess.run([*gen, "wiki", "--source", str(source), "--out", str(queries(data, "wiki"))], check=True)
    logs = sample(data, "logs", args.logs_limit)
    subprocess.run([*gen, "logs", "--corpus", str(logs), "--out", str(queries(data, "logs"))], check=True)
    for corpus, limit in (("wiki", args.wiki_limit), ("logs", args.logs_limit)):
        with open(sample(data, corpus, limit), "rb") as fh:
            docs = sum(1 for _ in fh)
        with open(queries(data, corpus)) as fh:
            nq = sum(1 for _ in fh)
        log(f"{corpus}: {docs} documents, {nq} queries")
    return 0


def binary(path: str) -> dict[str, Any]:
    real = os.path.realpath(path)
    h = hashlib.sha256()
    with open(real, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    kind = subprocess.run(["file", "-b", real], capture_output=True, text=True, check=False).stdout.strip()
    version = subprocess.run([real, "--version"], capture_output=True, text=True, check=False).stdout.strip()
    return {"path": real, "sha256": h.hexdigest(), "file": kind, "version": version.splitlines()[:3]}


def host() -> dict[str, Any]:
    def sysctl(name: str) -> str:
        return subprocess.run(["sysctl", "-n", name], capture_output=True, text=True, check=False).stdout.strip()

    info: dict[str, Any] = {"uname": platform.uname()._asdict(), "python": platform.python_version()}
    if sys.platform == "darwin":
        info["cpu"] = sysctl("machdep.cpu.brand_string")
        info["ncpu"] = sysctl("hw.ncpu")
        info["memsize"] = sysctl("hw.memsize")
        info["macos"] = platform.mac_ver()[0]
    load = subprocess.run(["uptime"], capture_output=True, text=True, check=False).stdout.strip()
    info["uptime"] = load
    return info


def arm_bin(args: argparse.Namespace, out: Path, arm: str) -> str:
    if arm == "S":
        return os.path.abspath(args.s)
    wrapper = out / "x-solo.sh"
    wrapper.write_text(f'#!/bin/sh\nexec {os.path.abspath(args.x)} --solo "$@"\n')
    wrapper.chmod(0o755)
    return str(wrapper)


def rounds_of(text: str) -> list[int]:
    return [int(r) for r in text.split(",") if r]


def run(args: argparse.Namespace) -> int:
    harness, data, out = Path(args.harness).resolve(), Path(args.data).resolve(), Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    corpus = args.corpus
    doc_path = sample(data, corpus, args.limit)
    q_path = Path(args.queries).resolve() if args.queries else queries(data, corpus)
    for p in (doc_path, q_path):
        if not p.exists():
            raise SystemExit(f"{p} is missing: run prepare first")
    (out / "binaries.json").write_text(json.dumps({"S": binary(args.s), "X": binary(args.x)}, indent=2) + "\n")
    bins = {arm: arm_bin(args, out, arm) for arm in ARMS}
    for k in rounds_of(args.rounds):
        (out / f"host-{corpus}-r{k}.json").write_text(json.dumps(host(), indent=2) + "\n")
        order = [a for a in (ARMS if k % 2 else ARMS[::-1]) if a in args.arms.split(",")]
        for arm in order:
            dest = out / corpus / arm
            dest.mkdir(parents=True, exist_ok=True)
            argv = [
                sys.executable,
                os.path.abspath(__file__),
                "loadtest",
                str(harness),
                "--system", "xapiand",
                "--target", f"127.0.0.1:{args.port}",
                "--index", corpus,
                "--label", arm,
                "--out", str(dest / f"r{k}.json"),
                "--corpus", str(doc_path),
                "--schema", corpus,
                "--limit", str(args.limit),
                "--clients", str(args.clients),
                "--batch-docs", str(args.batch_docs),
                "--queries", str(q_path),
                *(["--latency"] if args.runs else []),
                "--runs", str(args.runs),
                "--duration", "0",
                "--bin", bins[arm],
                "--workdir", str(out / "work" / f"{corpus}-{arm}"),
                "--cpus", str(args.cpus),
                "--shards", "1",
                *(["--launch-prefix", args.launch_prefix] if args.launch_prefix else []),
                *(["--keep"] if args.keep else []),
            ]  # fmt: skip
            log(f"round {k} {corpus} {arm}")
            t0 = time.monotonic()
            prof = None
            if args.profile or args.probe:
                datadir = str(out / "work" / f"{corpus}-{arm}" / "data")
                prof = threading.Thread(target=profile, args=(datadir, args, dest / f"r{k}.sample.txt"), daemon=True)
                prof.start()
            with open(dest / f"r{k}.log", "w") as fh:
                rc = subprocess.run(argv, stdout=fh, stderr=subprocess.STDOUT, check=False).returncode
            if prof is not None:
                prof.join(timeout=30)
            log(f"round {k} {corpus} {arm}: exit {rc} in {time.monotonic() - t0:.1f} s")
            if rc != 0:
                print((dest / f"r{k}.log").read_text()[-3000:], file=sys.stderr)
                return rc
            if not args.keep and (bad := assert_row(dest / f"r{k}.json", arm, args.limit)):
                log(f"round {k} {corpus} {arm}: not a row: {bad}")
                return 3
        if args.check:
            check(harness, out, corpus, q_path, bins, args.port, k, data)
    return 0


def assert_row(path: Path, arm: str, limit: int) -> str:
    """What makes the run at `path` not a row ("" when it is one): every document searchable, peak memory read from
    the platform's D243 source and non-zero, peak RSS non-zero, the server one process."""
    ip = json.loads(path.read_text()).get("index_phase", {})
    want = MEMORY_SOURCE.get(sys.platform, "rss")
    problems = [
        f"searchable {ip.get('searchable_count')} of {limit}" if not ip.get("ok") or ip.get("docs") != limit else "",
        f"memory_source {ip.get('memory_source')}, not {want}" if ip.get("memory_source") != want else "",
        "peak_memory_bytes is 0" if not ip.get("peak_memory_bytes") else "",
        "peak_rss_bytes is 0" if not ip.get("peak_rss_bytes") else "",
        f"{ip.get('memory_pids')} server processes" if ip.get("memory_pids") != 1 else "",
    ]
    bad = "; ".join(p for p in problems if p)
    if not bad:
        log(
            f"{arm}: {ip['docs_per_sec']} docs/s, peak memory {ip['peak_memory_bytes'] / 2**20:.1f} MiB "
            f"({ip['memory_source']}), peak RSS {ip['peak_rss_bytes'] / 2**20:.1f} MiB, disk {ip['disk_bytes']}"
        )
    return bad


def server_pid(datadir: str, wait: float = 120.0) -> str:
    """The pid of the server whose command line names `datadir` (`-D DATADIR`), or "" after `wait` seconds."""
    end = time.monotonic() + wait
    while time.monotonic() < end:
        found = subprocess.run(["pgrep", "-f", f"[-]D {datadir}"], capture_output=True, text=True, check=False)
        if found.stdout.split():
            return found.stdout.split()[0]
        time.sleep(0.05)
    return ""


def profile(datadir: str, args: argparse.Namespace, dest: Path) -> None:
    """macOS `sample` of the server for `--profile` seconds from `--profile-delay` seconds after it starts; and
    `--probe CMD` ({pid} replaced) every `--probe-every` seconds while it runs, appended to DEST.probe.txt."""
    pid = server_pid(datadir)
    if not pid:
        log(f"profile: no server on {datadir}")
        return
    t0 = time.monotonic()
    time.sleep(args.profile_delay)
    if args.profile:
        argv = ["sample", pid, str(args.profile), "1", "-mayDie", "-file", str(dest)]
        rc = subprocess.run(argv, capture_output=True, check=False).returncode
        log(f"profile: sample {pid} for {args.profile} s: exit {rc}, {dest}")
    if args.probe:
        with open(dest.with_suffix(".probe.txt"), "w") as fh:
            while subprocess.run(["kill", "-0", pid], capture_output=True, check=False).returncode == 0:
                res = subprocess.run(
                    args.probe.replace("{pid}", pid), shell=True, capture_output=True, text=True, check=False
                )
                fh.write(f"=== t={time.monotonic() - t0:.2f} s\n{res.stdout}{res.stderr}\n")
                fh.flush()
                time.sleep(args.probe_every)


def adapt(harness: Path) -> Any:
    """The closing harness's `systems` with X's sort form: v1.0.0-alpha.11 takes `{"field": {"_order": "desc"}}`
    (src/query_dsl.cc get_sorter) and answers 500 to the adapter's `{"field": "desc"}`; S takes both."""
    sys.path.insert(0, str(harness))
    import systems as sy  # pyrefly: ignore[missing-import]  # the closing harness, from --harness

    plain = sy.Xapiand.search_request

    def search_request(self: Any, index: str, schema: Any, q: Any) -> Any:
        req = plain(self, index, schema, q)
        if not q.sort:
            return req
        body = json.loads(req.body)
        body["_sort"] = [{q.sort[0]: {"_order": q.sort[1]}}]
        return replace(req, body=json.dumps(body).encode())

    sy.Xapiand.search_request = search_request
    return sy


class RusageV4(ctypes.Structure):
    """`struct rusage_info_v4` (macOS sys/resource.h), field for field."""

    _fields_ = [("ri_uuid", ctypes.c_uint8 * 16)] + [
        (name, ctypes.c_uint64)
        for name in [
            "ri_user_time",
            "ri_system_time",
            "ri_pkg_idle_wkups",
            "ri_interrupt_wkups",
            "ri_pageins",
            "ri_wired_size",
            "ri_resident_size",
            "ri_phys_footprint",
            "ri_proc_start_abstime",
            "ri_proc_exit_abstime",
            "ri_child_user_time",
            "ri_child_system_time",
            "ri_child_pkg_idle_wkups",
            "ri_child_interrupt_wkups",
            "ri_child_pageins",
            "ri_child_elapsed_abstime",
            "ri_diskio_bytesread",
            "ri_diskio_byteswritten",
            "ri_cpu_time_qos_default",
            "ri_cpu_time_qos_maintenance",
            "ri_cpu_time_qos_background",
            "ri_cpu_time_qos_utility",
            "ri_cpu_time_qos_legacy",
            "ri_cpu_time_qos_user_initiated",
            "ri_cpu_time_qos_user_interactive",
            "ri_billed_system_time",
            "ri_serviced_system_time",
            "ri_logical_writes",
            "ri_lifetime_max_phys_footprint",
            "ri_instructions",
            "ri_cycles",
            "ri_billed_energy",
            "ri_serviced_energy",
            "ri_interval_max_phys_footprint",
            "ri_runnable_time",
        ]
    ]


def rusage(pid: int) -> RusageV4 | None:
    """proc_pid_rusage(pid, RUSAGE_INFO_V4): None when the process is gone or not readable."""
    libc = ctypes.CDLL(ctypes.util.find_library("c"), use_errno=True)
    ri = RusageV4()
    return ri if libc.proc_pid_rusage(pid, 4, ctypes.byref(ri)) == 0 else None


def vm_hwm(pid: int) -> int:
    """Linux: the process's peak RSS (VmHWM) in bytes, 0 when unreadable."""
    try:
        with open(f"/proc/{pid}/status") as fh:
            return next((int(ln.split()[1]) * 1024 for ln in fh if ln.startswith("VmHWM:")), 0)
    except OSError:
        return 0


def floor_sampler(lt: Any) -> Any:
    """The harness's `Sampler` reading D243's peak memory: on macOS the process group's physical footprint, its peak
    `ri_lifetime_max_phys_footprint` at the end of the load; on Linux the cgroup's `memory.peak`, as the harness reads
    it. Each also keeps the group's peak RSS (macOS: sampled; Linux: VmHWM) and how many processes it held."""

    class FloorSampler(lt.Sampler):
        last: Any = None

        def __init__(self, system: Any, every: float = 0.25) -> None:
            super().__init__(system, every)
            self.rss_peak = 0
            self.pids = 0
            FloorSampler.last = self

        def sample(self) -> int:
            pids = self.system.group_pids()
            self.pids = max(self.pids, len(pids))
            self.rss_peak = max(self.rss_peak, (self.system.rss_kb() or 0) * 1024)
            if sys.platform == "darwin":
                return sum(ri.ri_phys_footprint for p in pids if (ri := rusage(p)) is not None)
            return super().sample()

        def finish(self) -> int:
            peak = super().finish()
            pids = self.system.group_pids()
            if sys.platform == "darwin":
                peak = max(peak, sum(ri.ri_lifetime_max_phys_footprint for p in pids if (ri := rusage(p)) is not None))
            elif sys.platform.startswith("linux"):
                self.rss_peak = max(self.rss_peak, sum(vm_hwm(p) for p in pids))
            return peak

    return FloorSampler


def loadtest(harness: str, argv: list[str]) -> int:
    """The harness's `loadtest.py` with `adapt`'s systems and `floor_sampler`'s peak memory."""
    adapt(Path(harness))
    lt: Any = importlib.import_module("loadtest")  # the closing harness's, first on sys.path after adapt()

    sampler = lt.Sampler = floor_sampler(lt)
    plain_load = lt.load_index

    def load_index(*a: Any, **kw: Any) -> dict[str, Any]:
        res = plain_load(*a, **kw)
        s = sampler.last
        res["peak_rss_bytes"] = s.rss_peak if s is not None else 0
        res["memory_pids"] = s.pids if s is not None else 0
        if sys.platform == "darwin":
            res["memory_source"] = "phys_footprint"
        return res

    lt.load_index = load_index
    sys.argv = [str(Path(harness) / "loadtest.py"), *argv]
    lt.main()
    return 0


def check(
    harness: Path, out: Path, corpus: str, q_path: Path, bins: dict[str, str], port: int, k: int, data: Path
) -> None:
    """D8 between S and X on the indexes the round left (each arm restarted on its own data). The queries whose exact
    counts agree go to DATA/queries/CORPUS.kept.jsonl, the set the timed rounds run; `stop` (a class over 5% dropped)
    is recorded and logged, for the report to state, not enforced: this is a dry run's floor, not a publication."""
    sy = adapt(harness)
    schema = sy.Schema.load(corpus)
    members: list[Any] = []
    try:
        for n, arm in enumerate(ARMS):
            target = f"127.0.0.1:{port + n}"
            system = sy.make("xapiand", target)
            workdir = str(out / "work" / f"{corpus}-{arm}")
            system.start(sy.Launch(bins[arm], workdir, port + n, cpus=4, keep=True))
            members.append(sy.Member(arm, system, sy.Client(target), corpus))
        result = sy.check_systems(members, schema, sy.load_queries(str(q_path)))
    finally:
        for m in members:
            m.system.stop()
    path = out / corpus / f"check-r{k}.json"
    path.write_text(json.dumps(result, indent=2) + "\n")
    log(
        f"check r{k} {corpus}: kept {len(result['kept'])}, dropped {len(result['dropped'])}, "
        f"S/X order diffs {len(result['order_diffs'])}, aggregation diffs {len(result['agg_diffs'])}, "
        f"stop {result['stop']}"
    )
    (data / "queries" / f"{corpus}.kept.jsonl").write_text("".join(q + "\n" for q in result["kept"]))


# ---------------------------------------------------------------------------------------------
# report


def metrics(doc: dict[str, Any]) -> dict[str, float]:
    ip = doc.get("index_phase", {})
    m: dict[str, float] = {
        "docs_per_sec": float(ip["docs_per_sec"]),
        "disk_bytes": float(ip["disk_bytes"]),
    }
    if "peak_rss_bytes" in ip:  # D243: peak_memory_bytes is the footprint or memory.peak, RSS beside it
        m["peak_memory"] = float(ip["peak_memory_bytes"])
        m["peak_rss"] = float(ip["peak_rss_bytes"])
    else:  # a run before D243: the harness's sampled RSS
        m["peak_rss"] = float(ip["peak_memory_bytes"])
    for cls, v in doc.get("latency", {}).get("classes", {}).items():
        for p in ("p50", "p99"):
            if v.get(f"{p}_ms") is not None:
                m[f"{p}:{cls}"] = float(v[f"{p}_ms"])
    return m


def geomean(values: list[float]) -> float:
    return math.exp(sum(math.log(v) for v in values) / len(values))


def spread(values: list[float]) -> str:
    return f"{min(values):.3g}-{max(values):.3g}" if len(values) > 1 else "-"


def verdict(metric: str, ratios: list[float]) -> str:
    kind, bound = MARGINS[metric.split(":")[0]]
    if kind == "info":
        return "reported"
    lo, mid, hi = min(ratios), statistics.median(ratios), max(ratios)

    def good(r: float) -> bool:
        return r >= bound if kind == "min" else r <= bound

    if good(lo) and good(hi):
        return "meets"
    if not good(lo) and not good(hi):
        return "**misses**"
    return "meets (range straddles)" if good(mid) else "**misses** (range straddles)"


def report(args: argparse.Namespace) -> int:
    out = Path(args.out).resolve()
    wanted = set(rounds_of(args.rounds)) if args.rounds else None
    for corpus in ("wiki", "logs"):
        per: dict[str, dict[int, dict[str, float]]] = {arm: {} for arm in ARMS}
        for arm in ARMS:
            for f in sorted((out / corpus / arm).glob("r*.json")):
                k = int(f.stem[1:])
                doc = json.loads(f.read_text())
                if "index_phase" in doc and (wanted is None or k in wanted):  # a --keep run is a profile, not a round
                    per[arm][k] = metrics(doc)
        common = sorted(set(per["S"]) & set(per["X"]))
        if not common:
            continue
        names = sorted(set.intersection(*(set(per[a][k]) for a in ARMS for k in common)))
        ratios: dict[str, list[float]] = {n: [per["S"][k][n] / per["X"][k][n] for k in common] for n in names}
        for p in ("p50", "p99"):
            cls = [n for n in names if n.startswith(f"{p}:")]
            if cls:
                ratios[f"{p}:mix (geomean of classes)"] = [
                    geomean([ratios[n][i] for n in cls]) for i in range(len(common))
                ]
        print(f"\n### {corpus}: rounds {','.join(map(str, common))}\n")
        print("| Metric | S median (range) | X median (range) | S/X median (range) | Margin | Verdict |")
        print("|---|---|---|---|---|---|")
        for n in [*names, *(r for r in ratios if "mix" in r)]:
            r = ratios[n]
            kind, bound = MARGINS[n.split(":")[0]]
            margin = "-" if kind == "info" else f"{'>=' if kind == 'min' else '<='} {bound}"
            if n in names:
                s = [per["S"][k][n] for k in common]
                x = [per["X"][k][n] for k in common]
                sx = f"{statistics.median(s):.4g} ({spread(s)}) | {statistics.median(x):.4g} ({spread(x)})"
            else:
                sx = "- | -"
            print(f"| {n} | {sx} | {statistics.median(r):.3f} ({spread(r)}) | {margin} | {verdict(n, r)} |")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    pr = sub.add_parser("prepare")
    pr.add_argument("--harness", required=True)
    pr.add_argument("--data", required=True)
    pr.add_argument("--wiki-limit", type=int, default=50_000)
    pr.add_argument("--logs-limit", type=int, default=200_000)
    rn = sub.add_parser("run")
    rn.add_argument("--harness", required=True)
    rn.add_argument("--data", required=True)
    rn.add_argument("--out", required=True)
    rn.add_argument("--s", required=True, help="Xapiand on strata")
    rn.add_argument("--x", required=True, help="the final Xapian-only release")
    rn.add_argument("--corpus", choices=("wiki", "logs"), required=True)
    rn.add_argument("--limit", type=int, required=True, help="the sample's size, as prepared")
    rn.add_argument("--rounds", default="1")
    rn.add_argument("--runs", type=int, default=10)
    rn.add_argument("--cpus", type=int, default=4)
    rn.add_argument("--clients", type=int, default=4)
    rn.add_argument("--batch-docs", type=int, default=1000)
    rn.add_argument("--port", type=int, default=18990)
    rn.add_argument("--check", action="store_true")
    rn.add_argument(
        "--launch-prefix",
        default="systemd-run --user --scope --quiet" if sys.platform.startswith("linux") else "",
        help="the server's launcher (Linux: a cgroup scope of its own, for memory.peak)",
    )
    rn.add_argument("--queries", help="the query set (default: DATA/queries/CORPUS.jsonl; a check writes .kept.jsonl)")
    rn.add_argument("--arms", default="S,X", help="the arms to run (a profile run names one)")
    rn.add_argument("--keep", action="store_true", help="no load: the latency pass on the data a run left")
    rn.add_argument("--profile", type=int, default=0, help="seconds of macOS `sample` on the server (0: none)")
    rn.add_argument("--profile-delay", type=float, default=0.0, help="seconds after the server starts")
    rn.add_argument("--probe", default="", help="a shell command run on the server's {pid} while it runs")
    rn.add_argument("--probe-every", type=float, default=2.0)
    rp = sub.add_parser("report")
    rp.add_argument("--out", required=True)
    rp.add_argument("--rounds", default="")
    if sys.argv[1:2] == ["loadtest"]:
        return loadtest(sys.argv[2], sys.argv[3:])
    args = ap.parse_args()
    return {"prepare": prepare, "run": run, "report": report}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
