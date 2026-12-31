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

"""R10: what one group costs a node, and a group's first write (docs/gates/cluster-rows.md).

The nodes run with `--shards 1`, so each index is one group. Phases, each sampled per node from the OS (resident
memory, open descriptors, CPU seconds over --idle-seconds of no requests) with the node's `xapiand_databases`
gauge and its data directory's bytes per top-level entry:

1. `empty`: the formed cluster, before any index.
2. create --groups indexes with one PUT each, from --clients threads: the creation rate.
3. `new`: --probes more new indexes, one PUT each from one client: a new index's first-write latency.
4. `open`: the groups just written; per group = (open - empty) / groups.
5. reopen (--reopen): `restart` stops and starts every node; `idle` waits --close-wait seconds for the catalog's
   sweep to close the idle groups (10 min by default). Sampled as `closed`.
6. `reopen`: one PUT into each of --probes existing indexes, spread over them, from one client: a reopened
   group's first-write latency.

rows.sh groups [--groups 10000] [--nodes 1] [--reopen restart|idle] [--bin B] [--out DIR]
Exit 0 when every write was acknowledged, 1 when not, 2 on a harness error.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import http.client
import os
import re
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, os.environ["FAULTLAB_PYTHON"])  # the pinned faultlab checkout (rows.sh)

from cluster import Cluster, Node
from rows_lib import Http, arguments, fmt, remove_data, run_dir, run_main, sample, summary, write_result

GAUGES = re.compile(
    r"^(xapiand_databases|xapiand_file_descriptors|xapiand_resident_memory_bytes)(?:\{[^}]*\})?\s+(\S+)$", re.MULTILINE
)


def tree_bytes(path: Path) -> dict[str, int]:
    """Bytes under each top-level entry of a data directory."""
    sizes: dict[str, int] = {}
    if not path.is_dir():
        return sizes
    for entry in path.iterdir():
        files = (
            [entry] if not entry.is_dir() else [Path(root, name) for root, _, names in os.walk(entry) for name in names]
        )
        total = 0
        for file in files:
            with contextlib.suppress(OSError):
                total += file.lstat().st_size
        sizes[entry.name] = total
    return sizes


class Groups:
    def __init__(self, cluster: Cluster, args: argparse.Namespace, out: Path) -> None:
        self.cluster = cluster
        self.args = args
        self.out = out
        self.http = Http(timeout=60)
        self.failed: list[str] = []
        self.phases: dict[str, dict[str, object]] = {}

    def endpoint(self, node: Node) -> str:
        return f"127.0.0.1:{node.http}"

    def put(self, node: Node, index: str, doc: dict[str, object]) -> float | None:
        reply = self.http.call(self.endpoint(node), "PUT", f"/{index}/1", doc)
        if 200 <= reply.status < 300:
            return reply.seconds
        self.failed.append(f"{index}: http {reply.status} {reply.error}")
        return None

    async def gauges(self, node: Node) -> dict[str, float]:
        text = await asyncio.to_thread(self.metrics_text, node)
        return {m.group(1): float(m.group(2)) for m in GAUGES.finditer(text)}

    @staticmethod
    def metrics_text(node: Node) -> str:
        """`GET /:metrics` in Prometheus text, or empty."""
        connection = http.client.HTTPConnection("127.0.0.1", node.http, timeout=30)
        try:
            connection.request("GET", "/:metrics", headers={"Accept": "text/plain"})
            return connection.getresponse().read().decode(errors="replace")
        except (OSError, http.client.HTTPException):
            return ""
        finally:
            connection.close()

    async def phase(self, name: str) -> None:
        """Samples every node after --settle seconds, and its CPU over --idle-seconds without requests."""
        await asyncio.sleep(self.args.settle)
        nodes = [n for n in self.cluster.nodes.values() if n.alive and n.process is not None]
        before = {n.name: sample(n.process.pid) for n in nodes if n.process is not None}
        started = time.monotonic()
        await asyncio.sleep(self.args.idle_seconds)
        wall = time.monotonic() - started
        record: dict[str, object] = {}
        for node in nodes:
            assert node.process is not None
            after = sample(node.process.pid)
            first = before[node.name]
            record[node.name] = {
                "rss": after.rss,
                "fds": after.fds,
                "idle_cpu": (after.cpu - first.cpu) / wall,  # cores
                "gauges": await self.gauges(node),
                "data_bytes": tree_bytes(node.data),
            }
        self.phases[name] = record
        for node_name, values in record.items():
            assert isinstance(values, dict)
            print(
                f"   [{name}] {node_name}: rss {values['rss'] / 2**20:.1f} MiB, {values['fds']} fds, idle "
                f"{values['idle_cpu'] * 100:.2f}% of a core, gauges {values['gauges']}",
                flush=True,
            )

    def per_group(self, base: str, loaded: str, groups: int) -> dict[str, dict[str, float]]:
        result: dict[str, dict[str, float]] = {}
        for name, values in self.phases[loaded].items():
            first = self.phases[base].get(name)
            if not isinstance(values, dict) or not isinstance(first, dict):
                continue
            result[name] = {
                key: (float(values[key]) - float(first[key])) / groups for key in ("rss", "fds", "idle_cpu")
            }
        return result

    def create(self, names: list[str], clients: int) -> tuple[list[float], float]:
        """One PUT into each of `names` from `clients` threads over the nodes; the latencies and the wall seconds."""
        nodes = list(self.cluster.nodes.values())
        latencies: list[float] = []
        lock = threading.Lock()

        def worker(w: int) -> None:
            for k in range(w, len(names), clients):
                took = self.put(nodes[k % len(nodes)], names[k], {"n": k})
                if took is not None:
                    with lock:
                        latencies.append(took)

        started = time.monotonic()
        threads = [threading.Thread(target=worker, args=(w,)) for w in range(clients)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        return latencies, time.monotonic() - started

    async def reopen(self) -> str:
        if self.args.reopen == "restart":
            nodes = list(self.cluster.nodes.values())
            for node in nodes:
                await self.cluster.stop(node, grace=60.0)
            for node in nodes:
                await self.cluster.launch(node)
            for node in nodes:
                if not await self.cluster.ready(node):
                    return f"{node.name} never answered after its restart"
            return ""
        print(f"   waiting {self.args.close_wait:g} s for the sweep to close the idle groups", flush=True)
        await asyncio.sleep(self.args.close_wait)
        return ""

    async def go(self) -> int:
        args = self.args
        print(f"== groups: {args.groups} groups on {len(self.cluster)} node(s), {args.bin}", flush=True)
        missing = await self.cluster.start()
        if missing:
            print(f"=== VERDICT: HARNESS ERROR ({', '.join(missing)} never answered GET /)", flush=True)
            return 2
        await self.phase("empty")
        names = [f"rows_g{k:06d}" for k in range(args.groups)]
        latencies, wall = await asyncio.to_thread(self.create, names, args.clients)
        creation = {"groups": args.groups, "seconds": wall, "per_second": len(latencies) / wall if wall else 0.0}
        creation["latency"] = summary(latencies)
        print(f"   created {len(latencies)}/{args.groups} in {wall:.1f} s ({creation['per_second']:.1f}/s)", flush=True)
        probes = min(args.probes, args.groups)
        fresh, _ = await asyncio.to_thread(self.create, [f"rows_new{k:04d}" for k in range(probes)], 1)
        print(f"   new index, first write: {fmt(summary(fresh), 1000, 'ms')}", flush=True)
        await self.phase("open")
        why = await self.reopen()
        if why:
            print(f"=== VERDICT: HARNESS ERROR ({why})", flush=True)
            return 2
        await self.phase("closed")
        step = max(1, args.groups // probes)
        reopened, _ = await asyncio.to_thread(self.create, names[::step][:probes], 1)
        print(f"   reopened group, first write: {fmt(summary(reopened), 1000, 'ms')}", flush=True)
        per_group = self.per_group("empty", "open", args.groups + probes)
        for name, values in per_group.items():
            print(
                f"== per group on {name}: {values['rss'] / 1024:.1f} KiB resident, {values['fds']:.3f} descriptors, "
                f"{values['idle_cpu'] * 1e6:.2f} micro-cores idle",
                flush=True,
            )
        write_result(
            self.out,
            "R10 groups",
            {
                "nodes": len(self.cluster),
                "groups": args.groups,
                "creation": creation,
                "first_write_new": summary(fresh),
                "first_write_reopen": summary(reopened),
                "reopen": args.reopen,
                "phases": self.phases,
                "per_group": per_group,
                "failed": self.failed[:100],
                "args": {k: str(v) for k, v in vars(args).items()},
            },
        )
        for line in self.failed[:20]:
            print(f"  FAIL: {line}")
        print(f"=== VERDICT: {'GREEN' if not self.failed else 'RED'} ({len(self.failed)} writes failed)")
        return 0 if not self.failed else 1


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="rows.sh groups", description=__doc__.split("\n\n")[0])
    arguments(parser)
    parser.add_argument("--nodes", type=int, default=1)
    parser.add_argument("--groups", type=int, default=10000)
    parser.add_argument("--probes", type=int, default=100, help="first writes timed, new and reopened")
    parser.add_argument("--clients", type=int, default=8, help="threads creating the groups")
    parser.add_argument("--settle", type=float, default=5.0, help="seconds before each sample")
    parser.add_argument("--idle-seconds", type=float, default=30.0, help="seconds of idle CPU each sample measures")
    parser.add_argument("--reopen", choices=("restart", "idle"), default="restart")
    parser.add_argument("--close-wait", type=float, default=660.0, help="seconds --reopen idle waits")
    parser.add_argument("--node-args", default="", help="arguments for every node (cluster.py's template)")
    args = parser.parse_args(argv)
    if not os.access(args.bin, os.X_OK):
        print(f"missing binary: {args.bin} (build it or pass --bin)", file=sys.stderr)
        return 2
    out = run_dir(args, "groups")
    cluster = Cluster(args.bin, out, args.nodes, f"--shards 1 {args.node_args}")
    groups = Groups(cluster, args, out)
    status = run_main(groups.go, cluster.kill_now, cluster.close, args.timeout)
    if status == 0 and not args.keep:
        remove_data(out)
    print(f"== run directory: {out}")
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
