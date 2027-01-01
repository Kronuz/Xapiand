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
10 s, while a writer and a `linearizable` reader send to the cut node itself). Then every fault heals, one fresh
value is written to each key, and the run reads it at `linearizable`, then at `prefix` on every node until it
returns that value, all within one deadline. Every node is stopped by SIGTERM at the end. A seed passes when:

1. faultlab's history checker finds no violation (every acknowledged `quorum` write survives; `quorum` writes and
   `linearizable` reads linearize; `prefix` reads are a consistent prefix);
2. the cut node acknowledged no write and answered no `linearizable` read inside its cut (partition);
3. every node serves each key's final value after healing, blobs by SHA-256 (a convergence check of the 12 keys);
4. no group has two leaders in one term (every node log's "leads its group in term" lines, keyed by the index path
   without the node), and some line exists;
5. every node exit is one the harness caused, and each node exits 0 within the grace of its final SIGTERM;
6. both indexes acknowledged writes under faults, and every key one after healing;
7. no request was answered 5xx other than 503, 504 and the kinds in TOLERATED;
8. the seed ends within its bound (--seed-seconds, and what --budget leaves).

A harness error (exit 2) is a run that cannot judge: nodes that never formed, a nemesis or client that raised, no
fault healed, no leadership line, or (partition) no operation sent inside a cut.

gate_faults.py --tier kill9|sigstop|partition --seeds A-B [--nodes 3] [--seconds 60] [--bin B] [--out DIR] [--vm]
               [--seed-seconds 420] [--budget MINUTES]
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
INDEXES = ("gate", "gate_blobs")
VERBOSITY = "--verbosity 3"  # logs each group's "leads its group in term" notice (R3)
LEADS = re.compile(r"The index '?(?:xapiand://[^/\s']+/)?([^\s']+)'? leads its group in term (\d+)")
CONVERGE_SECONDS = 90.0  # the whole converge phase: fresh writes, linearizable reads, every node's prefix reads
CUT_TIMEOUT = 3.0  # a request to the cut node: short, so a cut of 2 to 10 s holds several
# 5xx answers that fail no release criterion (D247): `superseded` is a write whose entry another term replaced,
# answered 500 instead of a retryable status (F1's class, an error-code nuance for hunt.md); its outcome stays `info`.
TOLERATED = frozenset({"superseded"})
KINDS = (
    ("superseded", "another term's entry committed"),
    ("blob-locator", "ends before its locator"),
)


def blob_call(port: int, method: str, path: str, body: bytes | None = None, timeout: float = 10) -> Response:
    headers = {"Accept": "application/octet-stream, application/json;q=0.5"}  # an error answers its message in JSON
    if body is not None:
        headers["Content-Type"] = "application/octet-stream"
    return call(port, method, path, body, headers, timeout)


def failure(response: Response) -> dict[str, str]:
    """Why a request got no answer (`local`, `refused` or `connect` when it never left, `timeout` or `closed`),
    or a 5xx answer's message."""
    if response.status == 0:
        return {"error": response.error}
    if response.status >= 500:
        text = response.data.decode(errors="replace")
        with contextlib.suppress(ValueError):
            body = json.loads(text)
            text = str(body["message"]) if isinstance(body, dict) and "message" in body else text
        return {"error": " ".join(text.split())[:200]}
    return {}


def kind(status: int, message: str) -> str:
    """A 5xx answer's kind: a known one by its message, else the message's start."""
    for name, text in KINDS:
        if text in message:
            return f"{status} {name}"
    return f"{status} {message[:60]}"


def answers_5xx(entries: list[dict[str, object]]) -> tuple[dict[str, int], dict[str, int]]:
    """Every 5xx answer by kind, and those that fail the seed: not 503 or 504, nor a TOLERATED kind."""
    every: dict[str, int] = {}
    failing: dict[str, int] = {}
    for entry in entries:
        status = entry.get("status")
        if not isinstance(status, int) or status < 500:
            continue
        what = kind(status, str(entry.get("error", "")))
        every[what] = every.get(what, 0) + 1
        if status not in (503, 504) and what.split(" ", 1)[1] not in TOLERATED:
            failing[what] = failing.get(what, 0) + 1
    return dict(sorted(every.items())), dict(sorted(failing.items()))


def leaders(logs: dict[str, str]) -> dict[str, object]:
    """R3 over the node logs (name -> text): the nodes that led each group (the index path) in each term."""
    terms: dict[tuple[str, int], set[str]] = {}
    for name, text in logs.items():
        for m in LEADS.finditer(text):
            terms.setdefault((m.group(1), int(m.group(2))), set()).add(name)
    split = [f"{index} term {term}: {sorted(names)}" for (index, term), names in terms.items() if len(names) > 1]
    return {"leaderships": len(terms), "split": split}


def minority(lines: list[str]) -> dict[str, object]:
    """G1: the operations sent to a cut node (clients `cut-*`) inside its cut, from the `cut` fault line to the
    `healing` one; none may be acknowledged, nor a `linearizable` read answered (a 404 included)."""
    entries = [json.loads(line) for line in lines]
    windows: list[tuple[str, float, float]] = []
    opened: dict[str, float] = {}
    for entry in entries:
        if "fault" in entry and entry.get("phase") == "cut":
            opened[str(entry["node"])] = float(entry["time"])
        elif "fault" in entry and entry.get("phase") == "healing" and str(entry["node"]) in opened:
            windows.append((str(entry["node"]), opened.pop(str(entry["node"])), float(entry["time"])))
    inside = 0
    answered: list[str] = []
    for op in history.load_log(lines).ops:
        if not op.client.startswith("cut-"):
            continue
        for node, begin, end in windows:
            if begin < op.invoke < end:
                inside += 1
                if op.outcome == "ok" and op.complete < end:
                    answered.append(f"{node} answered {op.describe()} inside its cut [{begin:.3f}, {end:.3f}]")
    return {"cuts": len(windows), "inside": inside, "answered": answered[:20]}


class Run:
    def __init__(self, args: argparse.Namespace, seed: int, out: Path, cluster: Cluster) -> None:
        self.args, self.seed, self.out, self.cluster = args, seed, out, cluster
        self.rng = random.Random(seed)
        self.recorder = Recorder(out / "history.jsonl")
        self.faulted: set[int] = set()
        self.cut: set[int] = set()
        self.serial = 0
        self.done = False
        self.phase = "start"
        self.faults = {"begun": 0, "healed": 0}
        self.late: list[str] = []  # faults whose node did not answer within 30 s of healing
        self.side: list[asyncio.Task[None]] = []  # the cut-side clients
        self.tasks: list[asyncio.Task[None]] = []  # the nemesis and the clients

    def healthy(self, rng: random.Random) -> Node:
        choices = [n for i, n in self.cluster.nodes.items() if i not in self.faulted] or list(
            self.cluster.nodes.values()
        )
        return rng.choice(choices)

    async def put(self, client: str, node: Node, key: str, blob: bool, timeout: float = 10) -> tuple[str, str]:
        self.serial += 1
        value = f"s{self.seed}-{client}-{self.serial}"
        body = hashlib.sha256(value.encode()).digest() * (BLOB_BYTES // 32) if blob else None
        token = hashlib.sha256(body).hexdigest() if body else value
        # No `node` on a write: the node a client sends it to may only forward it, so it is not the one that acknowledges.
        self.recorder.record(client, "write", key, token, "quorum", "invoke", sent=node.name)
        if body is not None:
            response = await asyncio.to_thread(blob_call, node.http, "PUT", f"/{key}", body, timeout)
        else:
            response = await request(node.http, "PUT", f"/{key}", {"token": token}, timeout=timeout)
        status = response.status
        outcome = (
            "ok" if 200 <= status < 300 else "info" if (status == 0 and response.sent) or status >= 500 else "fail"
        )
        self.recorder.record(
            client, "write", key, token, "quorum", outcome, sent=node.name, status=status, **failure(response)
        )
        return outcome, token

    async def get(self, client: str, node: Node, key: str, level: str, timeout: float = 10) -> tuple[str, str | None]:
        rec: dict[str, str | int] = {"node": node.name, "launch": node.launches}
        self.recorder.record(client, "get", key, None, level, "invoke", **rec)
        query = "?read=linearizable" if level == "linearizable" else ""
        value: str | None = None
        if key.startswith("gate_blobs/"):
            response = await asyncio.to_thread(blob_call, node.http, "GET", f"/{key}{query}", None, timeout)
            if response.status == 200:
                value = hashlib.sha256(response.data).hexdigest()
        else:
            response = await request(node.http, "GET", f"/{key}{query}", timeout=timeout)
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

    async def cut_side(self, i: int, write: bool) -> None:
        """Sends to the cut node itself while its cut lasts (G1): what it acknowledges is judged by `minority`."""
        rng = random.Random(self.seed * 100 + 90 + i * 2 + write)
        node = self.cluster.nodes[i]
        while i in self.cut and not self.done:
            if write:
                blob = rng.random() < 0.2
                key = f"gate_blobs/b{rng.randrange(BLOBS)}" if blob else f"gate/k{rng.randrange(KEYS)}"
                await self.put("cut-w", node, key, blob, CUT_TIMEOUT)
            else:
                await self.get("cut-r", node, rng.choice(self.keys()), "linearizable", CUT_TIMEOUT)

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
            self.faults["begun"] += 1
            self.recorder.fault(tier, node=node.name, phase="begin")
            if tier == "kill9":
                await self.cluster.kill9(node)
                await asyncio.sleep(self.rng.uniform(1, 5))
                await self.cluster.launch(node)
            elif tier == "sigstop":
                self.cluster.pause(node)
                await asyncio.sleep(self.rng.uniform(1, 8))
                self.cluster.resume(node)
            else:
                await self.net(i, "partition")
                self.cut.add(i)
                self.recorder.fault(tier, node=node.name, phase="cut")
                self.side += [asyncio.create_task(self.cut_side(i, write)) for write in (True, False)]
                await asyncio.sleep(self.rng.uniform(2, 10))
                self.cut.discard(i)
                self.recorder.fault(tier, node=node.name, phase="healing")
                await self.net(i, "heal")
            self.recorder.fault(tier, node=node.name, phase="heal")
            if await self.cluster.ready(node, 30):
                self.faults["healed"] += 1
            else:
                self.late.append(node.name)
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
        """A fresh write per key, its value at linearizable, then every node's prefix read until it returns it; all
        inside CONVERGE_SECONDS, so a node that never serves fails the seed in about that long."""
        end = time.monotonic() + CONVERGE_SECONDS

        def left() -> float:
            return min(10.0, max(1.0, end - time.monotonic()))

        nodes = list(self.cluster.nodes.values())
        final: dict[str, str | None] = {}
        for j, key in enumerate(self.keys()):
            while (await self.put("final", nodes[j % len(nodes)], key, key.startswith("gate_blobs/"), left()))[
                0
            ] != "ok":
                if time.monotonic() > end:
                    return {"error": f"{key}: no write acknowledged after healing in {CONVERGE_SECONDS:.0f} s"}
                await asyncio.sleep(0.5)
            while True:
                outcome, value = await self.get("final", nodes[0], key, "linearizable", left())
                if outcome == "ok":
                    final[key] = value
                    break
                if time.monotonic() > end:
                    return {"error": f"{key}: no linearizable read after healing in {CONVERGE_SECONDS:.0f} s"}
                await asyncio.sleep(0.5)
        digests: dict[str, str] = {}
        stale: list[str] = []
        for node in nodes:
            seen: dict[str, str | None] = {}
            for key, want in final.items():
                while True:
                    _, value = await self.get(f"digest@{node.name}", node, key, "prefix", left())
                    if value == want or time.monotonic() > end:
                        break
                    await asyncio.sleep(0.5)
                seen[key] = value
                if value != want:
                    stale.append(f"{node.name} {key}: {value} != {want}")
            digests[node.name] = hashlib.sha256(json.dumps(seen, sort_keys=True).encode()).hexdigest()
        return {"keys": len(final), "digests": digests, "equal": len(set(digests.values())) == 1, "stale": stale[:10]}

    def leaders(self) -> dict[str, object]:
        return leaders(
            {n.name: n.log.read_text(errors="replace") if n.log.exists() else "" for n in self.cluster.nodes.values()}
        )

    async def go(self) -> dict[str, object]:
        missing = await self.cluster.start()
        if missing:
            return {"harness": f"never answered: {missing}"}
        self.phase = "create"
        if not (await self.create("gate") and await self.create("gate_blobs")):
            return {"harness": "index creation never landed"}
        self.phase = "faults"
        nemesis = asyncio.create_task(self.nemesis())
        tasks = [asyncio.create_task(self.writer(c)) for c in range(3)]
        tasks += [asyncio.create_task(self.reader(0, "linearizable")), asyncio.create_task(self.reader(1, "prefix"))]
        self.tasks = [nemesis, *tasks]
        await asyncio.sleep(self.args.seconds)
        self.done = True
        self.phase = "stop"
        raised: list[str] = []
        try:
            ends = await asyncio.wait_for(asyncio.gather(nemesis, *tasks, return_exceptions=True), 120)
            ends += await asyncio.wait_for(asyncio.gather(*self.side, return_exceptions=True), 30)
            raised = [f"{type(e).__name__}: {e}" for e in ends if isinstance(e, BaseException)]
        except TimeoutError:
            raised = ["the nemesis or a client did not stop within 120 s"]
        self.phase = "heal"
        for i, node in self.cluster.nodes.items():  # heal whatever a stopped nemesis left
            if node.paused:
                self.cluster.resume(node)
            if i in self.cut:
                self.cut.discard(i)
                await self.net(i, "heal")
            if not node.alive:
                await self.cluster.launch(node)
        unready = [node.name for node in self.cluster.nodes.values() if not await self.cluster.ready(node, 60)]
        self.phase = "converge"
        digests = {"error": f"{unready} never answered after healing"} if unready else await self.converge()
        self.recorder.file.flush()
        lines = self.recorder.path.read_text().splitlines()
        log = history.load_log(lines)
        violations = history.check(log.ops, faults=log.faults)
        entries = [json.loads(line) for line in lines]
        unanswered: dict[str, int] = {}
        for entry in entries:
            if entry.get("status") == 0:
                why = f"{entry.get('op')} {entry.get('level')} {str(entry.get('error', '?')).split(':')[0]}"
                unanswered[why] = unanswered.get(why, 0) + 1
        every, failing = answers_5xx(entries)
        writes = [op for op in log.ops if op.op == "write"]
        first = min((fault.time for fault in log.faults), default=0.0)
        under = [op for op in writes if op.outcome == "ok" and op.client.startswith("w") and op.invoke > first]
        acknowledged = {index: sum(1 for op in under if op.key.startswith(f"{index}/")) for index in INDEXES}
        result: dict[str, object] = {
            "unanswered": dict(sorted(unanswered.items())),
            "answers_5xx": every,
            "failing_5xx": failing,
            "connections": sum(connects.get(node.http, 0) for node in self.cluster.nodes.values()),
            "operations": len(log.ops),
            "writes": len(writes),
            "acknowledged": acknowledged,  # by index, the clients' writes sent after the first fault
            "acknowledged_all": sum(1 for op in writes if op.outcome == "ok"),
            "violations": violations[:20],
            "converge": digests,
            "leaders": self.leaders(),
            "faults": self.faults | {"late": self.late},
            "raised": raised,
        }
        if self.args.tier == "partition":
            result["minority"] = minority(lines)
        return result


def verdict(result: dict[str, object]) -> tuple[int, str]:
    """0 when the seed passes, 1 with every reason it fails, 2 when it cannot be judged and nothing failed."""
    why: list[str] = []
    cannot: list[str] = []
    if "harness" in result:
        cannot.append(str(result["harness"]))
    if "bound" in result:
        why.append(str(result["bound"]))
    crashes: object = result.get("crashes") or []
    if crashes:
        why.append(f"node exits the harness did not cause: {crashes}")
    closed: object = result.get("closed") or {}
    assert isinstance(closed, dict)
    if any(code != 0 for code in closed.values()):
        why.append(f"exits at the final SIGTERM, 0 wanted within the grace: {closed}")
    if "harness" in result or "bound" in result:
        return (1, "; ".join(why + cannot)) if why else (2, "; ".join(cannot))
    converge, lead, faults = result["converge"], result["leaders"], result["faults"]
    assert isinstance(converge, dict) and isinstance(lead, dict) and isinstance(faults, dict)
    if result["violations"]:
        why.append(f"{len(result['violations'])} history violations")  # type: ignore[arg-type]
    if "error" in converge:
        why.append(str(converge["error"]))
    elif not converge["equal"]:
        why.append(f"digests differ: {converge['stale']}")
    if lead["split"]:
        why.append(f"split brain: {lead['split']}")
    acknowledged = result["acknowledged"]
    assert isinstance(acknowledged, dict)
    if not all(acknowledged.values()):
        why.append(f"an index acknowledged no write under faults: {acknowledged}")
    if result["failing_5xx"]:
        why.append(f"5xx answers: {result['failing_5xx']}")
    side = result.get("minority")
    if isinstance(side, dict):
        if side["answered"]:
            why.append(f"the cut side answered: {side['answered']}")
        if not side["inside"]:
            cannot.append(f"no operation reached a cut node inside its cut ({side['cuts']} cuts)")
    if result["raised"]:
        cannot.append(f"the nemesis or a client raised: {result['raised']}")
    if not faults["healed"]:
        cannot.append(f"no fault healed with its node answering ({faults})")
    if not lead["leaderships"]:
        cannot.append("no leadership line in any node log (R3 cannot be checked)")
    if why:
        return 1, "; ".join(why + cannot)
    return (2, "; ".join(cannot)) if cannot else (0, "ok")


async def one(args: argparse.Namespace, seed: int, out: Path, bound: float) -> dict[str, object]:
    if args.vm:
        from gate_vm import GuestCluster

        cluster: Cluster = GuestCluster(args.bin, out, args.nodes, VERBOSITY)
    else:
        cluster = Cluster(args.bin, out, args.nodes, VERBOSITY)
    run = Run(args, seed, out, cluster)
    result: dict[str, object]
    try:
        result = await asyncio.wait_for(run.go(), bound)
    except TimeoutError:
        result = {"bound": f"past its {bound:.0f} s bound, in phase {run.phase}"}
    except Exception as error:  # a harness defect is a harness error, not a pass
        result = {"harness": f"{type(error).__name__}: {error}"}
    finally:
        run.done = True
        for task in run.tasks + run.side:
            task.cancel()
        closed = await cluster.close()
        run.recorder.close()
    result["closed"], result["crashes"] = closed, cluster.crashes()
    return result


def main(argv: list[str]) -> int:
    began_all = time.monotonic()
    repo = HERE.parents[1]
    p = argparse.ArgumentParser(prog="gate.sh faults", description=__doc__.split("\n\n")[0])
    p.add_argument("--tier", choices=("kill9", "sigstop", "partition"), required=True)
    p.add_argument("--seeds", required=True, help="A-B, inclusive")
    p.add_argument("--nodes", type=int, default=3)
    p.add_argument("--seconds", type=float, default=60.0)
    p.add_argument("--bin", type=Path, default=Path(os.environ.get("BIN", repo / "build/bin/xapiand")))
    p.add_argument("--out", type=Path)
    p.add_argument("--vm", action="store_true", help="one node per guest of $CLUSTER_VM_RUN")
    p.add_argument("--seed-seconds", type=float, default=420.0, help="one seed's bound, start to close")
    p.add_argument("--budget", type=float, help="minutes for every seed: the job's bound less its setup")
    args = p.parse_args(argv)
    if args.tier == "partition" and not args.vm:
        p.error("partition runs on VMs: the process tier's nodes dial each other's own addresses, not the proxy's")
    first, _, last = args.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)
    # JOB_OUT before CLUSTER_VM_OUT: a job keeps its VM seeds' histories and node logs after its checkout goes.
    root = args.out or os.environ.get("JOB_OUT") or os.environ.get("CLUSTER_VM_OUT") or repo / "build/gate"
    base = Path(root) / f"{args.tier}"
    summary: dict[str, object] = {}
    worst = 0
    for seed in seeds:
        bound = args.seed_seconds
        if args.budget is not None:
            left = args.budget * 60 - (time.monotonic() - began_all) - 45  # the close and the summary
            if left < 120:
                why = f"seeds {seed}-{seeds[-1]} not run: {left + 45:.0f} s left of the {args.budget:g}-minute budget"
                print(f"seed {seed} {args.tier}: HARNESS {why}", flush=True)
                summary[str(seed)] = {"exit": 2, "why": why}
                worst = worst or 2
                break
            bound = min(bound, left)
        out = base / f"seed-{seed}"
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        began = time.monotonic()
        result = asyncio.run(one(args, seed, out, bound))
        status, why = verdict(result)
        result["exit"], result["seconds"] = status, round(time.monotonic() - began, 1)
        (out / "result.json").write_text(json.dumps(result, indent=1, default=str))
        acks = result.get("acknowledged_all")
        every_5xx = result.get("answers_5xx")
        fives = sum(every_5xx.values()) if isinstance(every_5xx, dict) else 0
        summary[str(seed)] = {"exit": status, "why": why, "writes": result.get("writes"), "acknowledged": acks,
                              "answers_5xx": result.get("answers_5xx"), "seconds": result["seconds"]}  # fmt: skip
        print(f"seed {seed} {args.tier}: {'ok' if status == 0 else 'FAIL' if status == 1 else 'HARNESS'} {why} "
              f"({result.get('writes')} writes, {acks} acknowledged, {result.get('operations')} ops, "
              f"5xx {fives}, failing {result.get('failing_5xx') or {}}, {result['seconds']} s)", flush=True)  # fmt: skip
        worst = 1 if 1 in (worst, status) else max(worst, status)
        if status == 0:
            for data in out.glob("node*/data"):
                shutil.rmtree(data, ignore_errors=True)
    (base / "summary.json").parent.mkdir(parents=True, exist_ok=True)
    (base / "summary.json").write_text(json.dumps(summary, indent=1))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
