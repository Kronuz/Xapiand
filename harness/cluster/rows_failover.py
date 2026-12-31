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

"""R5: write unavailability after a group leader's `kill -9` (docs/gates/cluster-rows.md).

One index of one shard replicated on every node is one group. Each of --kills rounds waits for a settled cluster
(every node sees every member under one leader; the root has at least three voters and no learner), finds the
group's leader from the node logs' "leads its group in term" lines (the highest term), and SIGKILLs it. From the
kill, a write attempt starts every --interval seconds through the survivors in turn, each its own connection and
id; the unavailability is the time from the kill to the first acknowledged write. The killed node then restarts
and must read the last acknowledged write before the next round. At the end every acknowledged write must read
back. p50, p99 and max are printed, against the Xapian-era cluster's 300 s stall plus a 10 to 30 s election.

rows.sh failover [--nodes 3] [--kills 100] [--bin B] [--out DIR]
Exit 0 when every kill recovered and every acknowledged write reads back, 1 when not, 2 on a harness error.
"""

from __future__ import annotations

import argparse
import asyncio
import concurrent.futures
import os
import re
import sys
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path

sys.path.insert(0, os.environ["FAULTLAB_PYTHON"])  # the pinned faultlab checkout (rows.sh)

from faultlab.history import Recorder

from checklist import Checklist, until
from cluster import Cluster, Node
from rows_lib import Http, Reply, arguments, fmt, remove_data, run_dir, run_main, summary, write_result

INDEX = "rows_failover"
VERBOSITY = "--verbosity 3"  # logs each group's "leads its group in term" notice
LEADS = re.compile(r"The index '[^']*/" + INDEX + r"' leads its group in term (\d+)")
OLD_STALL = (310.0, 330.0)  # the Xapian-era failover: a 300 s stall, then a 10 to 30 s election


@dataclass
class Kill:
    round: int
    leader: str
    term: int
    root_leader: str | None
    unavailable: float | None = None  # seconds from the kill to the first acknowledged write; None: never
    attempts: int = 0
    first_ack_via: str = ""
    new_term: int = 0
    rejoin: float | None = None
    errors: dict[str, int] = field(default_factory=dict)


class Failover:
    def __init__(self, cluster: Cluster, args: argparse.Namespace, out: Path) -> None:
        self.cluster = cluster
        self.args = args
        self.out = out
        self.recorder = Recorder(out / "history.jsonl")
        view_args = argparse.Namespace(wait=args.wait, read_level="prefix", read_query="", write_level="quorum")
        self.checklist = Checklist(cluster, self.recorder, view_args)
        self.http = Http(timeout=args.attempt_timeout)
        self.pool = concurrent.futures.ThreadPoolExecutor(max_workers=64)
        self.acked: list[str] = []
        self.ack = f"?ack={args.ack}" if args.ack else ""

    def endpoint(self, node: Node) -> str:
        return f"127.0.0.1:{node.http}"

    async def call(self, node: Node, method: str, path: str, body: object = None) -> Reply:
        loop = asyncio.get_running_loop()
        return await loop.run_in_executor(self.pool, self.http.call, self.endpoint(node), method, path, body)

    async def put(self, node: Node, doc_id: str, body: dict[str, object]) -> Reply:
        reply = await self.call(node, "PUT", f"/{INDEX}/{doc_id}{self.ack}", body)
        if 200 <= reply.status < 300:
            self.acked.append(doc_id)
        return reply

    def leader(self) -> tuple[str, int] | None:
        """The node whose log names the highest term this group was led in, and the term."""
        best: tuple[str, int] | None = None
        for node in self.cluster.nodes.values():
            if not node.log.exists():
                continue
            for m in LEADS.finditer(node.log.read_text(errors="replace")):
                term = int(m.group(1))
                if best is None or term > best[1]:
                    best = (node.name, term)
        return best

    async def create(self) -> bool:
        n = len(self.cluster)
        body = {"_settings": {"number_of_shards": 1, "number_of_replicas": n - 1}}

        async def probe() -> bool | None:
            reply = await self.call(self.cluster.nodes[1], "PUT", f"/{INDEX}/", body)
            return True if 200 <= reply.status < 300 else None

        return bool(await until(probe, 60.0, 1.0))

    async def settled(self) -> str | None:
        """Waits for every node to see every member under one leader, and for the root's voters; why not, or None."""
        nodes = list(self.cluster.nodes.values())
        members = frozenset(node.name for node in nodes)
        views = await self.checklist.converge(nodes, members, self.args.wait)
        if self.checklist.agreed(views) is None or not all(v and members <= v.members for v in views.values()):
            return f"the nodes never agreed on {sorted(members)} under one leader"
        if await self.checklist.root_settled(nodes) is None:
            return "the root never settled at three voters or more"
        return None

    async def led(self, round_: int) -> tuple[str, int] | None:
        """Writes through every node until one is acknowledged and a leadership line names the group's leader."""
        nodes = list(self.cluster.nodes.values())
        deadline = time.monotonic() + self.args.wait
        k = 0
        while time.monotonic() < deadline:
            k += 1
            reply = await self.put(nodes[k % len(nodes)], f"warm{round_}-{k}", {"round": round_, "warm": k})
            found = self.leader()
            if 200 <= reply.status < 300 and found is not None:
                return found
            await asyncio.sleep(0.2)
        return None

    async def kill_once(self, round_: int) -> Kill | str:
        why = await self.settled()
        if why:
            return why
        found = await self.led(round_)
        if found is None:
            return "no write was acknowledged, or no log names the group's leader"
        name, term = found
        leader = self.cluster.by_name(name)
        if leader is None or not leader.alive:
            return f"the leadership line names {name}, which is not a live node"
        views = await self.checklist.views(list(self.cluster.nodes.values()))
        record = Kill(round_, name, term, self.checklist.agreed(views))
        survivors = [node for node in self.cluster.nodes.values() if node is not leader]
        attempts: list[asyncio.Task[tuple[Node, Reply, float]]] = []

        async def attempt(node: Node, a: int) -> tuple[Node, Reply, float]:
            reply = await self.put(node, f"k{round_}-{a}", {"round": round_, "attempt": a})
            return node, reply, time.monotonic()

        killed = time.monotonic()
        await self.cluster.kill9(leader)
        first: tuple[Node, float] | None = None
        give_up = killed + self.args.max_unavailable
        while first is None and time.monotonic() < give_up:
            if len([t for t in attempts if not t.done()]) < 48:
                a = len(attempts) + 1
                attempts.append(asyncio.create_task(attempt(survivors[a % len(survivors)], a)))
            done = [t for t in attempts if t.done()]
            for node, reply, ended in (t.result() for t in done):
                if 200 <= reply.status < 300 and (first is None or ended < first[1]):
                    first = (node, ended)
            await asyncio.sleep(self.args.interval)
        record.attempts = len(attempts)
        await asyncio.gather(*attempts, return_exceptions=True)
        for node, reply, ended in (t.result() for t in attempts if not t.cancelled() and t.exception() is None):
            if 200 <= reply.status < 300 and (first is None or ended < first[1]):
                first = (node, ended)
            elif not 200 <= reply.status < 300:
                key = str(reply.status) if reply.status else reply.error.split(":")[0]
                record.errors[key] = record.errors.get(key, 0) + 1
        if first is not None:
            record.unavailable = first[1] - killed
            record.first_ack_via = first[0].name
        after = self.leader()
        record.new_term = after[1] if after else 0
        relaunched = time.monotonic()
        await self.cluster.launch(leader)
        if not await self.cluster.ready(leader):
            return f"{leader.name} never answered after its restart"
        last = self.acked[-1] if self.acked else ""

        async def caught_up() -> bool | None:
            reply = await self.call(leader, "GET", f"/{INDEX}/{last}")
            return True if reply.status == 200 else None

        if last and not await until(caught_up, self.args.wait, 0.25):
            return f"{leader.name} never read {INDEX}/{last} after it rejoined"
        record.rejoin = time.monotonic() - relaunched
        return record

    async def readback(self) -> list[str]:
        """The acknowledged ids no node returns."""
        nodes = list(self.cluster.nodes.values())
        missing: list[str] = []
        for k, doc_id in enumerate(self.acked):
            node = nodes[k % len(nodes)]

            async def probe(doc_id: str = doc_id, node: Node = node) -> bool | None:
                reply = await self.call(node, "GET", f"/{INDEX}/{doc_id}")
                return True if reply.status == 200 else None

            if not await until(probe, 10.0, 0.25):
                missing.append(doc_id)
        return missing

    async def go(self) -> int:
        if len(self.cluster) < 3:
            print("rows failover: a group keeps a quorum without its leader only at 3 nodes or more", flush=True)
            return 2
        print(f"== failover: {len(self.cluster)} nodes, {self.args.kills} kills, {self.args.bin}", flush=True)
        missing = await self.cluster.start()
        if missing:
            print(f"=== VERDICT: HARNESS ERROR ({', '.join(missing)} never answered GET /)", flush=True)
            return 2
        if not await self.create():
            print(f"=== VERDICT: HARNESS ERROR (PUT /{INDEX}/ never succeeded)", flush=True)
            return 2
        kills: list[Kill] = []
        harness = ""
        for round_ in range(1, self.args.kills + 1):
            result = await self.kill_once(round_)
            if isinstance(result, str):
                harness = f"round {round_}: {result}"
                break
            kills.append(result)
            took = f"{result.unavailable:.3f} s" if result.unavailable is not None else "never"
            print(
                f"kill {round_}/{self.args.kills}: {result.leader} (group leader, term {result.term}; root leader "
                f"{result.root_leader}): first ack after {took} via {result.first_ack_via or '-'} (term "
                f"{result.new_term}, {result.attempts} attempts, errors {result.errors}); rejoined in "
                f"{result.rejoin:.1f} s",
                flush=True,
            )
        lost: list[str] = await self.readback() if not harness else []
        times = [k.unavailable for k in kills if k.unavailable is not None]
        unrecovered = [k.round for k in kills if k.unavailable is None]
        stats = summary(times)
        print(f"\n== write unavailability after a leader kill: {fmt(stats)}")
        print(f"   the Xapian-era cluster: {OLD_STALL[0]:g} to {OLD_STALL[1]:g} s (300 s stall + 10-30 s election)")
        print(f"   acknowledged writes: {len(self.acked)}, not read back: {len(lost)} {lost[:10]}")
        write_result(
            self.out,
            "R5 failover",
            {
                "nodes": len(self.cluster),
                "kills": [asdict(k) for k in kills],
                "unavailable": stats,
                "unrecovered": unrecovered,
                "old_stall_seconds": list(OLD_STALL),
                "acked": len(self.acked),
                "lost": lost,
                "harness": harness,
                "args": {k: str(v) for k, v in vars(self.args).items()},
            },
        )
        if harness:
            print(f"=== VERDICT: HARNESS ERROR ({harness})")
            return 2
        ok = not unrecovered and not lost and len(kills) == self.args.kills
        print(f"=== VERDICT: {'GREEN' if ok else 'RED'}")
        return 0 if ok else 1

    async def close(self) -> None:
        try:
            await self.cluster.close()
        finally:
            self.recorder.close()
            self.pool.shutdown(wait=False, cancel_futures=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="rows.sh failover", description=__doc__.split("\n\n")[0])
    arguments(parser)
    parser.add_argument("--nodes", type=int, default=3)
    parser.add_argument("--kills", type=int, default=100)
    parser.add_argument("--interval", type=float, default=0.05, help="seconds between write attempts after a kill")
    parser.add_argument("--attempt-timeout", type=float, default=60.0, help="seconds one write attempt may take")
    parser.add_argument("--max-unavailable", type=float, default=120.0, help="seconds before a kill counts unrecovered")
    parser.add_argument("--wait", type=float, default=60.0, help="seconds each convergence may take")
    parser.add_argument(
        "--ack", choices=("", "quorum", "none"), default="", help="the writes' ?ack= (default: none sent)"
    )
    parser.add_argument("--node-args", default="", help="arguments for every node (a template; see cluster.py)")
    args = parser.parse_args(argv)
    if not os.access(args.bin, os.X_OK):
        print(f"missing binary: {args.bin} (build it or pass --bin)", file=sys.stderr)
        return 2
    out = run_dir(args, "failover")
    cluster = Cluster(args.bin, out, args.nodes, f"{VERBOSITY} {args.node_args}")
    failover = Failover(cluster, args, out)
    status = run_main(failover.go, cluster.kill_now, failover.close, args.timeout)
    if status == 0 and not args.keep:
        remove_data(out)
    print(f"== run directory: {out}")
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
