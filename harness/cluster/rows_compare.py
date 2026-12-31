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

"""R8: one ingest, search and aggregation workload against several clusters, trials interleaved
(docs/gates/cluster-rows.md).

Each --target is NAME=KIND:WHERE. KIND is `current` (this tree's cluster: `?ack=none` and `?ack=quorum` ingest rows)
or `xapian` (the Xapian-era cluster, v1.0.0-alpha.11: one ingest row, its asynchronous replication). WHERE is
`bin=PATH`, N local processes the driver starts fresh for every trial (`current` forms as cluster.py does; `xapian`
over multicast on 127.0.0.1), or `at=HOST:PORT,...`, nodes already running (the VM tier), where each trial uses
fresh index names.

A trial on one target: per ingest level, create an index (--shards, a replica on every node), PUT the corpus's
documents (site/public/assets/accounts.ndjson, --replicate copies, distinct ids) from --clients threads round-robin
over the nodes, then wait until every node's search counts them all. Then --seconds of the search mix and of the
aggregation mix, each from --clients threads over the nodes. Trials run target after target, the order reversed
every trial (ABBA), so drift on the host falls on both. Each row's median over trials is compared; every query's
total must match between targets (the same corpus answers the same).

rows.sh compare --target this=current:bin=build/bin/xapiand [--target old=xapian:bin=PATH] [--trials 5] [--nodes 3]
Exit 0 when every trial ran without request errors and the totals agree, 1 when not, 2 on a harness error.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import shlex
import shutil
import statistics
import sys
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, os.environ["FAULTLAB_PYTHON"])  # the pinned faultlab checkout (rows.sh)

from cluster import Cluster, free_port
from rows_lib import REPO, Http, Reply, arguments, run_dir, run_main, summary, write_result

CORPUS = REPO / "site/public/assets/accounts.ndjson"

# loadtest.py's validated mix over the accounts corpus, and aggregations over the same fields.
SEARCHES: dict[str, dict[str, object]] = {
    "match_all": {},
    "term_gender": {"_query": {"gender": "male"}},
    "nested_name": {"_query": {"name.firstName": "Michael"}},
    "range_age": {"_query": {"age": {"_in": {"_range": {"_from": 20, "_to": 30}}}}},
    "range_bal": {"_query": {"balance": {"_in": {"_range": {"_from": 1000, "_to": 3000}}}}},
    "term_state": {"_query": {"contact.state": "California"}},
    "bool_and": {"_query": {"_and": [{"gender": "male"}, {"age": {"_in": {"_range": {"_from": 25, "_to": 40}}}}]}},
}
# Both releases read `_schema` beside `_settings` at the index's creation: keywords for `_terms`, numbers for the rest.
SCHEMA: dict[str, object] = {
    "_schema": {
        "_type": "object",
        "gender": {"_type": "keyword"},
        "contact": {"_type": "object", "state": {"_type": "keyword"}},
        "age": {"_type": "positive"},
        "balance": {"_type": "floating"},
    }
}
AGGREGATIONS: dict[str, dict[str, object]] = {
    "terms_gender": {"g": {"_terms": {"_field": "gender"}}},
    "terms_state_avg": {"s": {"_terms": {"_field": "contact.state"}, "_aggs": {"b": {"_avg": {"_field": "balance"}}}}},
    "stats_age": {"a": {"_stats": {"_field": "age"}}},
    "histogram_age": {"h": {"_histogram": {"_field": "age", "_interval": 10}}},
}


@dataclass
class Target:
    name: str
    kind: str  # current | xapian
    binary: Path | None = None
    endpoints: list[str] = field(default_factory=list)  # at=: fixed nodes

    @property
    def levels(self) -> list[str]:
        return ["none", "quorum"] if self.kind == "current" else ["async"]


def parse_target(text: str) -> Target:
    name, sep, spec = text.partition("=")
    kind, _, where = spec.partition(":")
    key, _, value = where.partition("=")
    if not sep or kind not in ("current", "xapian") or key not in ("bin", "at") or not value:
        raise argparse.ArgumentTypeError(f"--target NAME=current|xapian:bin=PATH|at=HOST:PORT,..., not {text!r}")
    if key == "bin":
        return Target(name, kind, binary=Path(value).resolve())
    return Target(name, kind, endpoints=value.split(","))


class XapianProcesses:
    """N Xapian-era nodes on 127.0.0.1 that find each other by multicast discovery, each with its own ports."""

    def __init__(self, binary: Path, root: Path, count: int) -> None:
        self.binary = binary
        self.root = root
        self.cluster = f"rows{os.getpid()}"
        self.discovery = free_port()
        self.ports = [(free_port(), free_port(), free_port()) for _ in range(count)]  # http, xapian, replica
        self.processes: list[asyncio.subprocess.Process] = []

    @property
    def endpoints(self) -> list[str]:
        return [f"127.0.0.1:{http}" for http, _, _ in self.ports]

    async def start(self) -> list[str]:
        for i, (http, xapian, replica) in enumerate(self.ports, 1):
            node = self.root / f"node{i}"
            (node / "data").mkdir(parents=True, exist_ok=True)
            argv = [
                *("--cluster", self.cluster, "--name", f"node{i}", "--bind-address", "127.0.0.1"),
                *("--port", str(http), "--xapian-port", str(xapian), "--replica-port", str(replica)),
                *("--discovery-port", str(self.discovery), "--discovery-interface", "127.0.0.1"),
                *("-D", str(node / "data")),
            ]
            with (node / "node.log").open("ab") as log:
                log.write(f"\n=== launch: {shlex.join(argv)}\n".encode())
                self.processes.append(
                    await asyncio.create_subprocess_exec(
                        str(self.binary), *argv, stdin=asyncio.subprocess.DEVNULL, stdout=log, stderr=log
                    )
                )
            if i == 1 and not await answers(self.endpoints[0], self.processes[0]):
                return ["node1"]
        return [f"node{i}" for i, p in enumerate(self.processes, 1) if not await answers(self.endpoints[i - 1], p)]

    async def close(self) -> None:
        for process in self.processes:
            if process.returncode is None:
                process.terminate()
        for process in self.processes:
            try:
                await asyncio.wait_for(process.wait(), 10)
            except TimeoutError:
                process.kill()
                await process.wait()

    def kill_now(self) -> None:
        for process in self.processes:
            if process.returncode is None:
                process.kill()


async def answers(endpoint: str, process: asyncio.subprocess.Process, seconds: float = 60.0) -> bool:
    http = Http(timeout=2)
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline and process.returncode is None:
        if (await asyncio.to_thread(http.call, endpoint, "GET", "/")).status == 200:
            return True
        await asyncio.sleep(0.25)
    return False


def corpus(replicate: int) -> list[dict[str, object]]:
    """The corpus's documents, `replicate` times, without their `_id`: the PUT's path names each one."""
    docs = [json.loads(line) for line in CORPUS.read_text().splitlines() if line.strip()]
    bare = [{k: v for k, v in doc.items() if k != "_id"} for doc in docs]
    return [doc | {"copy": c} for c in range(replicate) for doc in bare]


class Load:
    """--clients threads, each sending its share of the work to the nodes in turn on kept connections."""

    def __init__(self, endpoints: list[str], clients: int, retry: float) -> None:
        self.endpoints = endpoints
        self.clients = clients
        self.retry = retry  # seconds a write retries its 503s
        self.http = Http(timeout=60)

    def run(
        self, work: list[tuple[str, str, object]] | None, seconds: float, mix: list[tuple[str, object]]
    ) -> dict[str, object]:
        """Runs `work` (method, path, body) once, split over the clients, or `mix` for `seconds`. Its stats."""
        latencies: list[float] = []
        errors: dict[str, int] = {}
        samples: dict[str, str] = {}  # one reply body per error, for the log
        totals: dict[str, set[int]] = {}
        retried = [0]
        lock = threading.Lock()
        stop = time.monotonic() + seconds

        def record(reply: Reply, label: str, retries: int = 0) -> None:
            with lock:
                retried[0] += retries
                if 200 <= reply.status < 300:
                    latencies.append(reply.seconds)
                    total = reply.body.get("total") if isinstance(reply.body, dict) else None
                    if label and isinstance(total, int):
                        totals.setdefault(label, set()).add(total)
                else:
                    key = str(reply.status) if reply.status else reply.error.split(":")[0]
                    errors[key] = errors.get(key, 0) + 1
                    where = f"{label.split('|')[0]} {key} after {retries} resends"
                    if len(samples) < 20:
                        samples.setdefault(where, json.dumps(reply.body)[:300] if reply.body else reply.error)

        def worker(w: int) -> None:
            i = w
            if work is not None:
                for method, path, body in work[w :: self.clients]:
                    endpoint = self.endpoints[i % len(self.endpoints)]
                    reply, retries = self.http.call_retrying(endpoint, method, path, body, self.retry)
                    record(reply, f"{method} {path} via {endpoint}", retries)
                    i += 1
                return
            while time.monotonic() < stop:
                label, body = mix[i % len(mix)]
                path = str(label).split("|", 1)[1]
                record(self.http.call(self.endpoints[i % len(self.endpoints)], "POST", path, body), label)
                i += 1

        cpu = os.times()
        started = time.monotonic()
        threads = [threading.Thread(target=worker, args=(w,)) for w in range(self.clients)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        wall = time.monotonic() - started
        used = os.times()
        driver = (used.user - cpu.user + used.system - cpu.system) / wall if wall > 0 else 0.0
        stats = summary(latencies)
        return {
            "requests": len(latencies),
            "seconds": wall,
            "rate": len(latencies) / wall if wall > 0 else 0.0,
            "latency": stats,
            "errors": errors,
            "retries": retried[0],  # 503s answered again: an election in progress
            "error_samples": samples,
            "totals": {k.split("|")[0]: sorted(v) for k, v in totals.items()},
            "driver_cores": driver,  # near 1.0: the Python client, not the cluster, may bound the rate
        }


class Compare:
    def __init__(self, args: argparse.Namespace, out: Path) -> None:
        self.args = args
        self.out = out
        self.docs = corpus(args.replicate)
        self.running: list[Cluster | XapianProcesses] = []

    async def cluster(self, target: Target, trial: int) -> tuple[list[str], Cluster | XapianProcesses | None, str]:
        if target.endpoints:
            return target.endpoints, None, ""
        assert target.binary is not None
        root = self.out / f"t{trial}-{target.name}"
        if target.kind == "current":
            cluster = Cluster(target.binary, root, self.args.nodes, self.args.node_args)
            self.running.append(cluster)
            missing = await cluster.start()
            return [f"127.0.0.1:{n.http}" for n in cluster.nodes.values()], cluster, ", ".join(missing)
        processes = XapianProcesses(target.binary, root, self.args.nodes)
        self.running.append(processes)
        missing = await processes.start()
        return processes.endpoints, processes, ", ".join(missing)

    async def visible(self, http: Http, endpoints: list[str], index: str, count: int) -> float | None:
        """Seconds until every node's search counts `count` documents, or None."""
        started = time.monotonic()
        deadline = started + self.args.wait
        pending = list(endpoints)
        while pending and time.monotonic() < deadline:
            for endpoint in list(pending):
                body = {"_query": "*", "_limit": 0}
                reply = await asyncio.to_thread(http.call, endpoint, "POST", f"/{index}/:search", body)
                if reply.status == 200 and isinstance(reply.body, dict) and reply.body.get("total") == count:
                    pending.remove(endpoint)
            if pending:
                await asyncio.sleep(0.2)
        return None if pending else time.monotonic() - started

    async def trial(self, target: Target, trial: int) -> dict[str, object]:
        endpoints, cluster, missing = await self.cluster(target, trial)
        try:
            if missing:
                return {"harness": f"{missing} never answered GET /"}
            http = Http(timeout=60)
            load = Load(endpoints, self.args.clients, self.args.retry)
            result: dict[str, object] = {"target": target.name, "kind": target.kind, "trial": trial}
            replicas = len(endpoints) - 1
            settings = {"_settings": {"number_of_shards": self.args.shards, "number_of_replicas": replicas}} | SCHEMA
            searched = ""
            for level in target.levels:
                index = f"rows_ingest_{level}_t{trial}"
                created = await asyncio.to_thread(http.call, endpoints[0], "PUT", f"/{index}/", settings)
                if not 200 <= created.status < 300:
                    return result | {"harness": f"PUT /{index}/: http {created.status} {created.body or created.error}"}
                query = f"?ack={level}" if target.kind == "current" else ""
                warm, _ = await asyncio.to_thread(
                    http.call_retrying, endpoints[0], "PUT", f"/{index}/warm{query}", self.docs[0], self.args.wait
                )
                if not 200 <= warm.status < 300:
                    return result | {"harness": f"PUT /{index}/warm: http {warm.status} {warm.body or warm.error}"}
                work: list[tuple[str, str, object]] = [
                    ("PUT", f"/{index}/d{k}{query}", doc) for k, doc in enumerate(self.docs)
                ]
                ingest = await asyncio.to_thread(load.run, work, 0.0, [])
                ingest["visible_seconds"] = await self.visible(http, endpoints, index, len(work) + 1)
                result[f"ingest_{level}"] = ingest
                searched = searched or index
                print(f"   {target.name} trial {trial} ingest {level}: {ingest['rate']:.0f} docs/s", flush=True)
            for row, mix in (("search", SEARCHES), ("aggregation", AGGREGATIONS)):
                bodies: list[tuple[str, object]] = []
                for label, body in mix.items():
                    query = body if row == "search" else {"_query": "*", "_limit": 0, "_aggs": body}
                    bodies.append((f"{label}|/{searched}/:search", query))
                stats = await asyncio.to_thread(load.run, None, self.args.seconds, bodies)
                result[row] = stats
                print(f"   {target.name} trial {trial} {row}: {stats['rate']:.0f} requests/s", flush=True)
            return result
        finally:
            if cluster is not None:
                await cluster.close()
                self.running.remove(cluster)
                if not self.args.keep:
                    shutil.rmtree(self.out / f"t{trial}-{target.name}", ignore_errors=True)

    async def go(self) -> int:
        targets: list[Target] = self.args.target
        print(f"== compare: {[t.name for t in targets]}, {self.args.trials} trials, {len(self.docs)} documents")
        trials: list[dict[str, object]] = []
        for trial in range(1, self.args.trials + 1):
            order = targets if trial % 2 else list(reversed(targets))
            for target in order:
                result = await self.trial(target, trial)
                trials.append(result)
                if "harness" in result:
                    print(f"=== VERDICT: HARNESS ERROR ({target.name} trial {trial}: {result['harness']})", flush=True)
                    write_result(self.out, "R8 compare", {"trials": trials})
                    return 2
        return self.report(targets, trials)

    def report(self, targets: list[Target], trials: list[dict[str, object]]) -> int:
        rows: dict[str, dict[str, float]] = {}  # row -> target -> median rate
        bad: list[str] = []
        totals: dict[str, dict[str, list[int]]] = {}
        for target in targets:
            mine = [t for t in trials if t.get("target") == target.name]
            for key in sorted(
                {k for t in mine for k in t if k.startswith("ingest_") or k in ("search", "aggregation")}
            ):
                stats = [t[key] for t in mine if isinstance(t.get(key), dict)]
                rates = [float(s["rate"]) for s in stats if isinstance(s, dict)]
                rows.setdefault(key, {})[target.name] = statistics.median(rates)
                for s in stats:
                    assert isinstance(s, dict)
                    if s.get("errors"):
                        bad.append(f"{target.name} {key}: errors {s['errors']}")
                    if key.startswith("ingest_") and s.get("visible_seconds") is None:
                        bad.append(f"{target.name} {key}: never visible on every node")
                    for label, seen in (s.get("totals") or {}).items():
                        totals.setdefault(label, {}).setdefault(target.name, []).extend(seen)
        print("\n== medians over trials (rate: documents or requests per second)")
        for row, by in rows.items():
            print(f"   {row:18} " + "  ".join(f"{name} {rate:10.1f}" for name, rate in by.items()))
        if len(targets) == 2 and targets[1].kind == "xapian":
            this, old = targets[0].name, targets[1].name
            old_ingest = rows.get("ingest_async", {}).get(old)
            for row, by in rows.items():
                mine = by.get(this)
                base = by.get(old) if not row.startswith("ingest_") else old_ingest
                if mine and base:
                    ratio = mine / base
                    word = f"{ratio:.2f}x faster" if ratio >= 1 else f"{1 / ratio:.2f}x slower"
                    print(f"   {row}: {this} {word} than {old}")
        for label, by in totals.items():
            if len({tuple(sorted(set(v))) for v in by.values()}) > 1 or any(len(set(v)) > 1 for v in by.values()):
                bad.append(f"query {label}: totals differ {by}")
        write_result(
            self.out, "R8 compare", {"rows": rows, "trials": trials, "problems": bad, "args": vars_text(self.args)}
        )
        for line in bad:
            print(f"  FAIL: {line}")
        print(f"=== VERDICT: {'GREEN' if not bad else 'RED'}")
        return 0 if not bad else 1

    async def close(self) -> None:
        for cluster in list(self.running):
            await cluster.close()

    def kill_now(self) -> None:
        for cluster in self.running:
            cluster.kill_now()


def vars_text(args: argparse.Namespace) -> dict[str, str]:
    return {k: str(v) for k, v in vars(args).items()}


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="rows.sh compare", description=__doc__.split("\n\n")[0])
    arguments(parser, binary=False)
    parser.add_argument("--target", type=parse_target, action="append", required=True)
    parser.add_argument("--trials", type=int, default=5)
    parser.add_argument("--nodes", type=int, default=3, help="nodes a bin= target starts")
    parser.add_argument("--shards", type=int, default=3)
    parser.add_argument("--replicate", type=int, default=10, help="copies of the 1,000-document corpus")
    parser.add_argument("--clients", type=int, default=16)
    parser.add_argument("--seconds", type=float, default=20.0, help="seconds of each read mix")
    parser.add_argument("--retry", type=float, default=30.0, help="seconds a write retries its 503s")
    parser.add_argument("--wait", type=float, default=120.0, help="seconds the ingested documents may take to show")
    parser.add_argument("--node-args", default="", help="arguments for every current node (cluster.py's template)")
    args = parser.parse_args(argv)
    for target in args.target:
        if target.binary is not None and not os.access(target.binary, os.X_OK):
            print(f"missing binary: {target.binary}", file=sys.stderr)
            return 2
    out = run_dir(args, "compare")
    compare = Compare(args, out)
    status = run_main(compare.go, compare.kill_now, compare.close, args.timeout)
    print(f"== run directory: {out}")
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
