#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""Concurrent first PUTs of new ids are stored, never answered 409 (docs/mechanisms/request-deadline.md).

A PUT without an expected version of an id that does not exist has no version to conflict with. Each case creates
INDEXES indexes of three shards per level and, right after each create, PER_NODE writers per node send PUTs of fresh
ids at once, each document with one of FIELDS new fields: every node's first writes of the index race (each saves the
node's settings of the index, which it has not seen yet) and every write grows the schema while the others do.

- one: a cluster of one node (the schema in the shards' metadata), at ack=quorum;
- three: three nodes, three copies of each shard (the schema in the root's record), at ack=quorum and at ack=none.

Checked: no answer is 409; each PUT is answered 2xx (a 503 with Retry-After, which applied nothing, is sent again
until LANDED); every document reads back at every node with its own field's value; the index's search counts
every document.

  test_put_fresh_http.py XAPIAND_BINARY [ROUNDS [HOGS]]

The harness is tests/cluster/test_cluster_process.py's; the three nodes' start is test_replica_checkpoint.py's.
"""

from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))  # the harness
sys.path.insert(0, str(Path(__file__).resolve().parent))  # spawn_user
import test_cluster_process as t
import test_replica_checkpoint as rc

import spawn_user

PER_NODE = 16  # concurrent writers per node, released together
PER_WRITER = 3  # fresh ids each writer PUTs, each with its own field
INDEXES = 3  # indexes per level, each a race of first writes
FIELDS = 16  # new fields per index: the first writes' schema changes race
LANDED = 60.0  # seconds a PUT resends its 503s with Retry-After
VISIBLE = 30.0  # seconds a document has to read back
DEADLINE = 10 * 60  # the whole run, in seconds
CORPUS = [json.loads(line) for line in Path(os.environ.get("PUT_FRESH_CORPUS", os.devnull)).read_text().splitlines()]
SETTINGS = {"_settings": {"number_of_shards": 3}, "_schema": {"_type": "object", "common": {"_type": "keyword"}}}


def field(k: int) -> str:
    return f"f{k % FIELDS}"


def doc(k: int) -> dict[str, object]:
    """Document `k`: its value in one of FIELDS new fields, beside a shared one (a probe's corpus document instead)."""
    if CORPUS:
        return {key: v for key, v in CORPUS[k % len(CORPUS)].items() if key != "_id"} | {"f": k}
    return {"common": f"c{k % 7}", field(k): k, "nested": {field(k): f"v{k}"}}


def put(port: int, path: str, body: dict[str, object]) -> tuple[int, str]:
    """PUT until an answer other than a 503 with Retry-After (one that applied nothing), or LANDED: the last."""
    got = (0, "")
    deadline = time.monotonic() + LANDED
    while True:
        status, retry, text = t.http_put(port, path, json.dumps(body), 30.0)
        got = (status, text)
        if status != 503 or not retry or time.monotonic() > deadline:
            return got
        time.sleep(float(retry))


def ingest(nodes: list[t.Process], index: str, query: str, docs: int) -> dict[int, tuple[int, str]]:
    """`docs` fresh ids PUT by PER_NODE writers per node, released together, writer w at node w mod the nodes: each
    id's last answer."""
    answers: dict[int, tuple[int, str]] = {}
    lock = threading.Lock()
    writers = PER_NODE * len(nodes)
    start = threading.Barrier(writers)

    def writer(w: int) -> None:
        start.wait()
        for k in range(w, docs, writers):
            answer = put(nodes[w % len(nodes)].http, f"/{index}/d{k}{query}", doc(k))
            with lock:
                answers[k] = answer

    threads = [threading.Thread(target=writer, args=(w,), daemon=True) for w in range(writers)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join(DEADLINE)
    return answers


def stored(p: t.Process, index: str, k: int) -> bool:
    status, text = t.http_get(p.http, f"/{index}/d{k}", 10.0)
    if status != 200:
        return False
    try:
        got = json.loads(text)
    except ValueError:
        return False
    if CORPUS:
        return isinstance(got, dict) and got.get("f") == k
    return isinstance(got, dict) and got.get(field(k)) == k and got.get("nested", {}).get(field(k)) == f"v{k}"


def counted(p: t.Process, index: str) -> int | None:
    status, _, _, text = t.http_post(p.http, f"/{index}/:search", json.dumps({"_query": "*", "_limit": 0}), 10.0)
    if status != 200:
        return None
    try:
        return json.loads(text).get("total")
    except ValueError:
        return None


def all_counted(p: t.Process, index: str, docs: int, totals: list[int | None]) -> bool:
    totals.append(counted(p, index))
    return totals[-1] == docs


def checked(nodes: list[t.Process], index: str, query: str) -> None:
    docs = PER_NODE * len(nodes) * PER_WRITER
    answers = ingest(nodes, index, query, docs)
    conflicts = sorted(k for k, (status, _) in answers.items() if status == 409)
    t.check(
        not conflicts,
        f"{index}{query}: no first PUT of a fresh id is answered 409 ({len(conflicts)}: "
        f"{[(k, answers[k][1][:120]) for k in conflicts[:3]]})",
    )
    refused = sorted(k for k, (status, _) in answers.items() if not 200 <= status < 300)
    t.check(
        len(answers) == docs and not refused,
        f"{index}{query}: every PUT of {docs} is answered 2xx ({len(answers)} answered, {len(refused)} not: "
        f"{[(k, answers[k][0], answers[k][1][:120]) for k in refused[:3]]})",
    )
    for p in nodes:
        missing = set(range(docs))

        def read_back(p: t.Process = p, missing: set[int] = missing) -> bool:
            missing.difference_update([k for k in sorted(missing) if stored(p, index, k)])
            return not missing

        t.check(
            t.until(read_back, VISIBLE, 0.2),
            f"{index}{query}: {p.name} reads every document back by value ({len(missing)} missing: {sorted(missing)[:8]})",
        )
        totals: list[int | None] = []
        t.check(
            t.until(partial(all_counted, p, index, docs, totals), VISIBLE, 0.2),
            f"{index}{query}: {p.name}'s search counts {docs} ({totals[-1:]})",
        )


def create(nodes: list[t.Process], index: str, replicas: int) -> bool:
    settings = {**SETTINGS, "_settings": {**SETTINGS["_settings"], "number_of_replicas": replicas}}
    status, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{index}/", json.dumps(settings)), 60.0)
    return t.check(200 <= status < 300, f"{index}: created ({status} {body[:160]})")


def test_one(binary: str, root: Path) -> None:
    node = t.Process(binary, root, "node1", ["--cluster-port", str(t.free_port()), "--no-multicast", "-v"])
    try:
        if not t.check(node.ready(), "node1 ready"):
            return
        for n in range(INDEXES):
            if create([node], f"fresh_one{n}", 0):
                checked([node], f"fresh_one{n}", "?ack=quorum")
    finally:
        node.stop()


def test_three(binary: str, root: Path) -> None:
    nodes: list[t.Process] = []
    try:
        if not rc.start(binary, root, nodes):
            return
        for level in ("quorum", "none"):
            for n in range(INDEXES):
                index = f"fresh_{level}{n}"
                if create(nodes, index, 2):
                    checked(nodes, index, f"?ack={level}")
    finally:
        for p in nodes:
            p.stop()


def main() -> int:
    binary = sys.argv[1]
    cases = os.environ.get("PUT_FRESH_CASES", "one,three").split(",")

    def once() -> int:
        code = 0
        for case in cases:
            test = {"one": test_one, "three": test_three}[case]
            root = Path(tempfile.mkdtemp(prefix=f"put_fresh_{case}.", dir=os.getcwd()))
            try:
                code |= spawn_user.as_node_user(root, partial(t.run_case, test, binary, f"put_fresh_{case}", root))
            finally:
                if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                    shutil.rmtree(root, ignore_errors=True)
        return code

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
