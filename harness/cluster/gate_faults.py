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

"""R2 and R3 of the cluster gate: seeded runs under one fault tier (docs/gates/cluster-release.md).

One run per seed, on a fresh cluster of --nodes (3): an index `gate` and a blob index `gate_blobs`, one shard each
on every node. For --seconds (60), three writers PUT unique values (`quorum`, the default ack) to 8 keys and, one in
five, a 32 KiB stored blob to 4 keys, each on a random node outside the fault; two readers get by id at
`linearizable` and at `prefix`. A nemesis, seeded, faults one node at a time every 2 to 6 s: `kill9` (then a launch
after 1 to 5 s), `sigstop` (resumed after 1 to 8 s) or, on VMs, `partition` (the node's L2 cut both ways for 2 to
10 s). Then every fault heals, and the run reads each key at `linearizable`, then at `prefix` on every node until it
returns that value. A seed passes when:

1. faultlab's history checker finds no violation (every acknowledged `quorum` write survives; `quorum` writes and
   `linearizable` reads linearize; `prefix` reads are a consistent prefix);
2. every node's digest of every key, blobs by SHA-256, is equal after healing;
3. no group has two leaders in one term (every node log's "leads its group in term" lines), and some line exists.

gate_faults.py --tier kill9|sigstop|partition --seeds A-B [--nodes 3] [--seconds 60] [--bin B] [--out DIR] [--vm]
Exit 0 when every seed passes, 1 when one fails, 2 on a harness error. summary.json in --out.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import hashlib
import json
import os
import random
import re
import shutil
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [os.environ["FAULTLAB_PYTHON"], str(HERE)]

from faultlab import history
from faultlab.history import Recorder

from cluster import Cluster, Node, Response, call, connects, request

KEYS, BLOBS, BLOB_BYTES = 8, 4, 32 * 1024
VERBOSITY = "--verbosity 3"  # logs each group's "leads its group in term" notice (R3)
LEADS = re.compile(r"The index (\S+) leads its group in term (\d+)")


def blob_call(port: int, method: str, path: str, body: bytes | None = None, timeout: float = 10) -> Response:
    headers = {"Accept": "application/octet-stream"}
    if body is not None:
        headers["Content-Type"] = "application/octet-stream"
    return call(port, method, path, body, headers, timeout)


def failure(response: Response) -> dict[str, str]:
    """Why a request got no answer: `local`, `refused` or `connect` when it never left, `timeout` or `closed`."""
    return {"error": response.error} if response.status == 0 else {}


class Run:
    def __init__(self, args: argparse.Namespace, seed: int, out: Path, cluster: Cluster) -> None:
        self.args, self.seed, self.out, self.cluster = args, seed, out, cluster
        self.rng = random.Random(seed)
        self.recorder = Recorder(out / "history.jsonl")
        self.faulted: set[int] = set()
        self.dead: set[int] = set()
        self.cut: set[int] = set()
        self.serial = 0
        self.done = False

    def healthy(self, rng: random.Random) -> Node:
        choices = [n for i, n in self.cluster.nodes.items() if i not in self.faulted] or list(
            self.cluster.nodes.values()
        )
        return rng.choice(choices)

    async def put(self, client: str, node: Node, key: str, blob: bool) -> None:
        self.serial += 1
        value = f"s{self.seed}-{client}-{self.serial}"
        body = hashlib.sha256(value.encode()).digest() * (BLOB_BYTES // 32) if blob else None
        token = hashlib.sha256(body).hexdigest() if body else value
        # No `node` on a write: the node a client sends it to may only forward it, so it is not the one that acknowledges.
        self.recorder.record(client, "write", key, token, "quorum", "invoke", sent=node.name)
        if body is not None:
            response = await asyncio.to_thread(blob_call, node.http, "PUT", f"/{key}", body)
        else:
            response = await request(node.http, "PUT", f"/{key}", {"token": token}, timeout=10)
        status = response.status
        outcome = (
            "ok" if 200 <= status < 300 else "info" if (status == 0 and response.sent) or status >= 500 else "fail"
        )
        self.recorder.record(
            client, "write", key, token, "quorum", outcome, sent=node.name, status=status, **failure(response)
        )

    async def get(self, client: str, node: Node, key: str, level: str) -> tuple[str, str | None]:
        rec: dict[str, str | int] = {"node": node.name, "launch": node.launches}
        self.recorder.record(client, "get", key, None, level, "invoke", **rec)
        query = "?read=linearizable" if level == "linearizable" else ""
        value: str | None = None
        if key.startswith("gate_blobs/"):
            response = await asyncio.to_thread(blob_call, node.http, "GET", f"/{key}{query}")
            if response.status == 200:
                value = hashlib.sha256(response.data).hexdigest()
        else:
            response = await request(node.http, "GET", f"/{key}{query}", timeout=10)
            body = response.body
            if response.status == 200 and isinstance(body, dict) and isinstance(body.get("token"), str):
                value = body["token"]
        status = response.status
        outcome = "ok" if status in (200, 404) else "info"
        self.recorder.record(client, "get", key, value, level, outcome, status=status, **rec, **failure(response))
        return outcome, value

    def keys(self) -> list[str]:
        return [f"gate/k{j}" for j in range(KEYS)] + [f"gate_blobs/b{j}" for j in range(BLOBS)]

    async def writer(self, c: int) -> None:
        rng = random.Random(self.seed * 100 + c)
        while not self.done:
            blob = rng.random() < 0.2
            key = f"gate_blobs/b{rng.randrange(BLOBS)}" if blob else f"gate/k{rng.randrange(KEYS)}"
            await self.put(f"w{c}", self.healthy(rng), key, blob)

    async def reader(self, c: int, level: str) -> None:
        rng = random.Random(self.seed * 100 + 50 + c)
        while not self.done:
            await self.get(f"r{c}", self.healthy(rng), rng.choice(self.keys()), level)

    async def net(self, i: int, verb: str) -> None:
        others = [j for j in self.cluster.nodes if j != i]
        for a, b in [(i, j) for j in others] + [(j, i) for j in others]:
            cmd = f"sudo python3 -I /opt/cluster/guest/net.py {verb}" + (f" {b}" if verb == "partition" else "")
            await asyncio.to_thread(self.cluster.ssh, a, cmd, None, 60)  # type: ignore[attr-defined]

    async def nemesis(self) -> None:
        tier = self.args.tier
        while not self.done:
            await asyncio.sleep(self.rng.uniform(2, 6))
            if self.done:
                break
            i = self.rng.choice(list(self.cluster.nodes))
            node = self.cluster.nodes[i]
            self.faulted.add(i)
            self.recorder.fault(tier, node=node.name, phase="begin")
            if tier == "kill9":
                await self.cluster.kill9(node)
                self.dead.add(i)
                await asyncio.sleep(self.rng.uniform(1, 5))
                await self.cluster.launch(node)
                self.dead.discard(i)
            elif tier == "sigstop":
                self.cluster.pause(node)
                await asyncio.sleep(self.rng.uniform(1, 8))
                self.cluster.resume(node)
            else:
                await self.net(i, "partition")
                self.cut.add(i)
                await asyncio.sleep(self.rng.uniform(2, 10))
                await self.net(i, "heal")
                self.cut.discard(i)
            self.recorder.fault(tier, node=node.name, phase="heal")
            await self.cluster.ready(node, 30)
            self.faulted.discard(i)

    async def create(self, index: str) -> bool:
        n = len(self.cluster.nodes)
        body = {"_settings": {"number_of_shards": 1, "number_of_replicas": n - 1}}
        end = time.monotonic() + 60
        while time.monotonic() < end:
            status = (await request(self.cluster.nodes[1].http, "PUT", f"/{index}/", body, timeout=30)).status
            if 200 <= status < 300:
                return True
            await asyncio.sleep(1)
        return False

    async def converge(self) -> dict[str, object]:
        """Each key's value at linearizable, then every node's prefix read until it returns it; their digests."""
        final: dict[str, str | None] = {}
        for key in self.keys():
            for _ in range(60):
                outcome, value = await self.get("final", self.cluster.nodes[1], key, "linearizable")
                if outcome == "ok":
                    final[key] = value
                    break
                await asyncio.sleep(1)
            else:
                return {"error": f"{key}: no linearizable read in 60 s"}
        digests: dict[str, str] = {}
        stale: list[str] = []
        for node in self.cluster.nodes.values():
            seen: dict[str, str | None] = {}
            for key, want in final.items():
                end = time.monotonic() + 60
                while True:
                    _, value = await self.get(f"digest@{node.name}", node, key, "prefix")
                    if value == want or time.monotonic() > end:
                        break
                    await asyncio.sleep(0.5)
                seen[key] = value
                if value != want:
                    stale.append(f"{node.name} {key}: {value} != {want}")
            digests[node.name] = hashlib.sha256(json.dumps(seen, sort_keys=True).encode()).hexdigest()
        return {"digests": digests, "equal": len(set(digests.values())) == 1, "stale": stale[:10]}

    def leaders(self) -> dict[str, object]:
        terms: dict[tuple[str, int], set[str]] = {}
        for node in self.cluster.nodes.values():
            text = node.log.read_text(errors="replace") if node.log.exists() else ""
            for m in LEADS.finditer(text):
                terms.setdefault((m.group(1), int(m.group(2))), set()).add(node.name)
        split = [f"{index} term {term}: {sorted(names)}" for (index, term), names in terms.items() if len(names) > 1]
        return {"leaderships": len(terms), "split": split}

    async def go(self) -> dict[str, object]:
        missing = await self.cluster.start()
        if missing:
            return {"harness": f"never answered: {missing}"}
        if not (await self.create("gate") and await self.create("gate_blobs")):
            return {"harness": "index creation never landed"}
        tasks = [asyncio.create_task(self.writer(c)) for c in range(3)]
        tasks += [asyncio.create_task(self.reader(0, "linearizable")), asyncio.create_task(self.reader(1, "prefix"))]
        nemesis = asyncio.create_task(self.nemesis())
        await asyncio.sleep(self.args.seconds)
        self.done = True
        with contextlib.suppress(asyncio.TimeoutError):
            await asyncio.wait_for(asyncio.gather(nemesis, *tasks, return_exceptions=True), 120)
        for i, node in self.cluster.nodes.items():  # heal whatever a stopped nemesis left
            if node.paused:
                self.cluster.resume(node)
            if i in self.cut:
                await self.net(i, "heal")
            if not node.alive:
                await self.cluster.launch(node)
        for node in self.cluster.nodes.values():
            if not await self.cluster.ready(node, 60):
                return {"harness": f"{node.name} never answered after healing"}
        digests = await self.converge()
        self.recorder.file.flush()
        log = history.load_log(self.recorder.path.read_text().splitlines())
        violations = history.check(log.ops, faults=log.faults)
        writes = [op for op in log.ops if op.op == "write"]
        unanswered: dict[str, int] = {}
        for line in self.recorder.path.read_text().splitlines():
            entry = json.loads(line)
            if entry.get("status") == 0:
                why = f"{entry.get('op')} {entry.get('level')} {str(entry.get('error', '?')).split(':')[0]}"
                unanswered[why] = unanswered.get(why, 0) + 1
        return {
            "unanswered": dict(sorted(unanswered.items())),
            "connections": sum(connects.get(node.http, 0) for node in self.cluster.nodes.values()),
            "operations": len(log.ops),
            "writes": len(writes),
            "violations": violations[:20],
            "converge": digests,
            "leaders": self.leaders(),
        }


def verdict(result: dict[str, object]) -> tuple[int, str]:
    if "harness" in result:
        return 2, str(result["harness"])
    converge = result["converge"]
    leaders = result["leaders"]
    assert isinstance(converge, dict) and isinstance(leaders, dict)
    why = []
    if result["violations"]:
        why.append(f"{len(result['violations'])} history violations")  # type: ignore[arg-type]
    if "error" in converge:
        why.append(str(converge["error"]))
    elif not converge["equal"]:
        why.append(f"digests differ: {converge['stale']}")
    if leaders["split"]:
        why.append(f"split brain: {leaders['split']}")
    if not leaders["leaderships"]:
        return 2, "no leadership line in any node log (R3 cannot be checked)"
    return (1, "; ".join(why)) if why else (0, "ok")


async def one(args: argparse.Namespace, seed: int, out: Path) -> dict[str, object]:
    if args.vm:
        from gate_vm import GuestCluster

        cluster: Cluster = GuestCluster(args.bin, out, args.nodes, VERBOSITY)
    else:
        cluster = Cluster(args.bin, out, args.nodes, VERBOSITY)
    run = Run(args, seed, out, cluster)
    try:
        return await run.go()
    finally:
        await cluster.close()
        run.recorder.close()


def main(argv: list[str]) -> int:
    repo = HERE.parents[1]
    p = argparse.ArgumentParser(prog="gate.sh faults", description=__doc__.split("\n\n")[0])
    p.add_argument("--tier", choices=("kill9", "sigstop", "partition"), required=True)
    p.add_argument("--seeds", required=True, help="A-B, inclusive")
    p.add_argument("--nodes", type=int, default=3)
    p.add_argument("--seconds", type=float, default=60.0)
    p.add_argument("--bin", type=Path, default=Path(os.environ.get("BIN", repo / "build/bin/xapiand")))
    p.add_argument("--out", type=Path)
    p.add_argument("--vm", action="store_true", help="one node per guest of $CLUSTER_VM_RUN")
    args = p.parse_args(argv)
    if args.tier == "partition" and not args.vm:
        p.error("partition runs on VMs: the process tier's nodes dial each other's own addresses, not the proxy's")
    first, _, last = args.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)
    base = (
        args.out or Path(os.environ.get("CLUSTER_VM_OUT") or os.environ.get("JOB_OUT") or repo / "build/gate")
    ) / f"{args.tier}"
    summary: dict[str, object] = {}
    worst = 0
    for seed in seeds:
        out = base / f"seed-{seed}"
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        began = time.monotonic()
        result = asyncio.run(one(args, seed, out))
        status, why = verdict(result)
        result["exit"], result["seconds"] = status, round(time.monotonic() - began, 1)
        (out / "result.json").write_text(json.dumps(result, indent=1, default=str))
        summary[str(seed)] = {"exit": status, "why": why, "writes": result.get("writes"), "seconds": result["seconds"]}
        print(f"seed {seed} {args.tier}: {'ok' if status == 0 else 'FAIL' if status == 1 else 'HARNESS'} {why} "
              f"({result.get('writes')} writes, {result.get('operations')} ops, {result['seconds']} s)", flush=True)  # fmt: skip
        worst = max(worst, status)
        if status == 0:
            for data in out.glob("node*/data"):
                shutil.rmtree(data, ignore_errors=True)
    (base / "summary.json").write_text(json.dumps(summary, indent=1))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
