#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A relayed write runs by the deadline of the forward that carries it (src/cluster/write_route.cc, reply_allowance).

Three nodes, one index of one shard at three copies: a PUT at a node that does not lead the shard's group goes to its
leader in a forward whose call takes half of what remains of the request's deadline (two forwards possible). The
serving node runs the write by that call's deadline less the reply allowance (250 ms), so its answer reaches the
relayer before the relayer gives up on it; past it the write is busy (503 with Retry-After) and applied nothing. A
deadline of its own (request_budget from the relay's arrival) outlives the forward: the relayer answers 504 and the
write is stored after.

slow  each node PUTs a document whose relayed write waits SLOW seconds at its serving node under its request's
      deadline (XAPIAND_RELAYED_WRITE_DELAY), past the forward's share: each answer is 2xx with the document read
      back by value, or 503 busy inside the share with the document absent; never 504
late  each node PUTs a document it routes only LEFT ms before its deadline (XAPIAND_ROUTED_WRITE_LEFT), whose
      relayed write would then wait LATE seconds: the forward arrives with less than the allowance left and its
      serving node refuses it busy at once, before running it; the document is absent

  test_relay_deadline_http.py XAPIAND_BINARY [ROUNDS [HOGS]]

RELAY_DEADLINE_CASES names one case (slow, late) to run alone. The harness is tests/cluster/test_cluster_process.py's;
the three nodes' start is test_replica_checkpoint.py's.
"""

from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))  # the harness
sys.path.insert(0, str(Path(__file__).resolve().parent))  # spawn_user
import test_cluster_process as t
import test_replica_checkpoint as rc

import spawn_user

REQUEST_SECONDS = rc.REQUEST_SECONDS  # the request's budget (request_budget, src/cluster/deadline.h)
SHARE = REQUEST_SECONDS / 2  # a first forward's share with a second one possible
SLOW = 5.0  # the slow case's wait at the serving node: past the share, within a fresh budget
LEFT = 100  # ms of its deadline the late case's receiving node keeps when it routes: under the allowance
LATE = 1.0  # the late case's wait at the serving node, were it run
SLACK = 0.5  # the client's and the relayer's own time around an answer
INDEX = "relay"
os.environ["XAPIAND_RELAYED_WRITE_DELAY"] = f"slow={int(SLOW * 1000)},late={int(LATE * 1000)}"  # every node's
os.environ["XAPIAND_ROUTED_WRITE_LEFT"] = f"late={LEFT}"


def put(port: int, path: str, body: dict[str, object]) -> tuple[int, str, str, str, float]:
    """One PUT: the status, Retry-After, Content-Type, body and seconds it took."""
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data=json.dumps(body).encode(),
        method="PUT",
        headers={"Content-Type": "application/json", "Accept": "application/json"},
    )
    start = time.monotonic()
    try:
        with urllib.request.urlopen(request, timeout=30.0) as r:
            got = (r.status, r.headers.get("Retry-After") or "", r.headers.get("Content-Type") or "", r.read().decode())
    except urllib.error.HTTPError as e:
        got = (e.code, e.headers.get("Retry-After") or "", e.headers.get("Content-Type") or "", e.read().decode())
    return (*got, time.monotonic() - start)


def message(text: str) -> str | None:
    """The message of a JSON error body, None when the body is no such JSON."""
    try:
        got = json.loads(text)
    except ValueError:
        return None
    return got.get("message") if isinstance(got, dict) and isinstance(got.get("message"), str) else None


def value(p: t.Process, doc: str) -> object:
    """`doc`'s `k` at `p`, None when absent (404), the status otherwise."""
    status, text = t.http_get(p.http, f"/{INDEX}/{doc}", 10.0)
    if status == 404:
        return None
    try:
        return json.loads(text).get("k") if status == 200 else status
    except ValueError:
        return status


def at_every_node(nodes: list[t.Process], prefix: str) -> dict[str, tuple[int, str, str, str, float]]:
    """Each node PUTs document `prefix`-node, all at once: each answer."""
    answers: dict[str, tuple[int, str, str, str, float]] = {}
    lock = threading.Lock()
    start = threading.Barrier(len(nodes))

    def writer(p: t.Process, k: int) -> None:
        start.wait()
        got = put(p.http, f"/{INDEX}/{prefix}{k}", {"k": k})
        with lock:
            answers[p.name] = got

    threads = [threading.Thread(target=writer, args=(p, k), daemon=True) for k, p in enumerate(nodes)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join(60.0)
    return answers


def checked(nodes: list[t.Process], prefix: str, within: float, refused: str | None) -> None:
    """Every answer to `prefix`'s PUTs is 2xx with its document stored, or 503 busy within `within` seconds with its
    document absent at every node, once the serving node's wait is past; at least one is a forward's 503, whose
    message holds `refused` when given."""
    answers = at_every_node(nodes, prefix)
    time.sleep(SLOW + 2.0)  # a write the serving node still ran has landed by now
    busy = 0
    for k, p in enumerate(nodes):
        status, retry, ctype, text, took = answers.get(p.name, (0, "", "", "", 0.0))
        doc = f"{prefix}{k}"
        stored = [value(q, doc) for q in nodes]
        t.check(status != 504, f"{prefix} at {p.name}: not 504 ({status} in {took:.2f} s, stored after: {stored}: {text[:160]})")
        if 200 <= status < 300:
            t.check(all(v == k for v in stored), f"{prefix} at {p.name}: {status}, {doc} reads back {k} at every node ({stored})")
            continue
        t.check(
            status == 503 and retry != "" and ctype.startswith("application/json") and message(text) is not None,
            f"{prefix} at {p.name}: 503 with Retry-After and a JSON message ({status}, Retry-After {retry!r}, {ctype!r}: {text[:160]})",
        )
        t.check(took < within, f"{prefix} at {p.name}: answered in {took:.2f} s, within {within:g} s")
        t.check(all(v is None for v in stored), f"{prefix} at {p.name}: {status}, {doc} is absent at every node ({stored})")
        if refused is None or refused in (message(text) or ""):
            busy += 1
    t.check(busy >= 1, f"{prefix}: a forward's write answers 503 busy ({busy} of {len(nodes)}{', ' + refused if refused else ''})")


def test_relay(binary: str, root: Path, cases: list[str]) -> None:
    nodes: list[t.Process] = []
    try:
        if not rc.start(binary, root, nodes):
            return
        settings = {"_settings": {"number_of_shards": 1, "number_of_replicas": 2}}
        status, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{INDEX}/", json.dumps(settings)), 60.0)
        if not t.check(200 <= status < 300, f"{INDEX}: created ({status} {body[:160]})"):
            return
        for k, p in enumerate(nodes):  # each node learns the group's leader, and the index opens everywhere
            status, body = t.landed(lambda p=p, k=k: t.http_put(p.http, f"/{INDEX}/warm{k}", json.dumps({"k": k})), 60.0)
            t.check(200 <= status < 300, f"warm{k} at {p.name} lands ({status} {body[:120]})")
        if "slow" in cases:
            checked(nodes, "slow", SHARE + SLACK, None)
        if "late" in cases:
            checked(nodes, "late", REQUEST_SECONDS + SLACK, "leaves no time")
    finally:
        for p in nodes:
            p.stop()


def main() -> int:
    binary = sys.argv[1]
    cases = os.environ.get("RELAY_DEADLINE_CASES", "slow,late").split(",")

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix="relay_deadline.", dir=os.getcwd()))
        try:
            test = partial(test_relay, cases=cases)
            return spawn_user.as_node_user(root, partial(t.run_case, test, binary, "relay_deadline", root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
