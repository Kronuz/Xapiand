#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A request's deadline counts the server's work, not the client's upload (docs/mechanisms/request-deadline.md).

Three nodes, one index of one shard at one copy. A blob streamed over STREAM_SECONDS, past the request's budget
(REQUEST_SECONDS), while a document with a new field changes the index's record CHANGE_AFTER seconds in: the root's
notice of that change erases every node's cached record, so the blob's write after its body reads the record from
the root. Its deadline runs from its body's end, so that read has the budget and the blob answers 2xx within
REQUEST_SECONDS of its body's end. A deadline from the request's arrival has passed by then: the read answers
unknown at once and the blob 503 "The root's record of ... is not available".

served   the blob at the copy's node, which serves it in place
relayed  the blob at a node that holds no copy, which streams it to the copy's node (that node's relayed request has
         its own deadline, from its body's end there); the forward's call is bounded by the request's deadline
         plus 1 s per MiB (src/cluster/write_route.cc), so this blob streams faster than 1 MiB/s

  test_request_deadline.py XAPIAND_BINARY [ROUNDS [HOGS]]

fan      an index's info view of two shards at one copy each, whose first shard's part takes FAN_SLOW seconds to
         serve (XAPIAND_PART_VIEW_DELAY, src/server/search_views.cc), more than half the budget: fan_view's relays
         each take what remains, so the view answers whole at every node (an equal share would cut the first at
         half the budget and answer 504)

control  a control route (`xapiand token list`) at a node whose root has no leader (the other two stopped) waits
         for one until the request's deadline, request_budget from its arrival at the control socket, and answers
         503 "no root leader answers" then: never at a fixed bound of its own, shorter or longer

REQUEST_DEADLINE_CASES names one case (fan, control) to run alone.

The harness is test_cluster_process.py's; the cluster and the stream are test_replica_checkpoint.py's.
"""

from __future__ import annotations

import hashlib
import os
import shutil
import sys
import tempfile
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # tests/cluster, for the harness
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))  # tests/, for spawn_user
import test_cluster_process as t
import test_replica_checkpoint as rc

import spawn_user

REQUEST_SECONDS = rc.REQUEST_SECONDS  # the request's budget (request_budget, src/cluster/deadline.h)
STREAM_SECONDS = 11.0  # the blob's upload, past the budget
CHANGE_AFTER = 3.0  # the record's change, mid-body
SIZES = {"served": 4 << 20, "relayed": 8 << 20}  # relayed: under the forward's 1 s per MiB
FAN_SLOW = 5.0  # the first shard's part of the info view: past half the budget, within it
os.environ["XAPIAND_PART_VIEW_DELAY"] = f"0={int(FAN_SLOW * 1000)}"  # every node inherits it


def fan(nodes: list[t.Process]) -> None:
    """An info view of a two-shard index answers whole at every node though its first shard's part is slow."""
    index = "fan"
    settings = '{"_settings":{"number_of_shards":2,"number_of_replicas":0}}'
    st, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{index}/", settings), 30.0)
    t.check(200 <= st < 300, f"fan: created ({st} {body[:160]})")
    for k in range(4):
        st, body = t.landed(lambda k=k: t.http_put(nodes[0].http, f"/{index}/d{k}", '{"x": 1}'), 60.0)
        t.check(200 <= st < 300, f"fan: a write lands ({st} {body[:120]})")
    for p in nodes:
        start = time.monotonic()
        st, body = t.http_get(p.http, f"/{index}/:info", timeout=30.0)
        took = time.monotonic() - start
        t.check(
            st == 200 and took < REQUEST_SECONDS,
            f"fan: the info view at {p.name} answers {st} in {took:.1f} s (its first shard's part takes {FAN_SLOW:g} s, "
            f"within {REQUEST_SECONDS:g} s): {body[:160]}",
        )


def control(nodes: list[t.Process]) -> None:
    """At a node left with no root leader, `token list` answers 503 at its request's deadline."""
    alone = nodes[0]
    for p in nodes[1:]:
        t.check(p.stop() == 0, f"control: {p.name} stops")
    t.check(
        t.until(lambda: "no root leader answers" in alone.token("list").stderr, 60.0, 0.5),
        f"control: {alone.name} sees no root leader",
    )
    start = time.monotonic()
    r = alone.token("list")
    took = time.monotonic() - start
    t.check(
        r.returncode != 0
        and "no root leader answers" in r.stderr
        and REQUEST_SECONDS - 0.5 <= took <= REQUEST_SECONDS + 1.5,
        f"control: token list at {alone.name} answers at its deadline, {took:.1f} s (the budget {REQUEST_SECONDS:g} s): "
        f"exit {r.returncode}, {r.stderr.strip()[:160]}",
    )


def blob(index: str, case: str, at: t.Process, other: t.Process, holder: t.Process) -> None:
    """The blob of `case` streamed at `at` while `other` changes the record of `index`, read back at `holder`."""
    size = SIZES[case]
    changed: list[tuple[int, str]] = []

    def change() -> None:
        time.sleep(CHANGE_AFTER)
        changed.append(
            t.landed(lambda: t.http_put(other.http, f"/{index}/{case}_change", f'{{"{case}_field": "z"}}'), 30.0)
        )

    writer = threading.Thread(target=change)
    writer.start()
    block = hashlib.sha256(case.encode()).digest() * (1 << 11)  # 64 KiB
    st, said, took, after = rc.put_streamed(at.http, f"/{index}/{case}", size, STREAM_SECONDS, block)
    writer.join()
    t.check(
        bool(changed) and 200 <= changed[0][0] < 300,
        f"{case}: a document with a new field at {other.name} changes the record mid-body ({changed[:1]})",
    )
    t.check(
        200 <= st < 300 and after < REQUEST_SECONDS,
        f"{case}: a {size >> 20} MiB blob over {took:.1f} s at {at.name} answers {st} {after:.1f} s after its body, "
        f"within {REQUEST_SECONDS:g} s: {said}",
    )
    if not 200 <= st < 300:
        return
    digest = hashlib.sha256(block * (size // len(block))).hexdigest()
    ok, said = rc.read_back(
        holder,
        f"/{index}/{case}",
        "application/octet-stream",
        lambda body: len(body) == size and hashlib.sha256(body).hexdigest() == digest,
    )
    t.check(ok, f"{case}: {holder.name} reads back the blob, {size} bytes ({said[:60]})")


def test_request_deadline(binary: str, root: Path) -> None:
    nodes: list[t.Process] = []
    try:
        if not rc.start(binary, root, nodes):
            return
        only = os.environ.get("REQUEST_DEADLINE_CASES")
        if only in (None, "fan"):
            fan(nodes)
        if only == "control":
            control(nodes)
        if only is not None:
            return
        index = "late"
        _, holder = rc.create(nodes, index, 1)
        if holder is None:
            return
        others = [p for p in nodes if p is not holder]
        for p in nodes:  # every node reads (and caches) the record before the blobs
            st, body = t.landed(lambda p=p: t.http_put(p.http, f"/{index}/warm_{p.name}", '{"x": 1}'), 60.0)
            t.check(200 <= st < 300, f"{index}: a write at {p.name} lands ({st} {body[:120]})")
        blob(index, "served", holder, others[0], holder)
        blob(index, "relayed", others[0], others[1], holder)
        control(nodes)
    finally:
        for p in nodes:
            p.stop()


def main() -> int:
    binary = sys.argv[1]
    label = "request_deadline"

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"{label}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(t.run_case, test_request_deadline, binary, label, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
