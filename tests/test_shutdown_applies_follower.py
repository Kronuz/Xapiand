#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A follower's shutdown closes its group before the catalog's close chore, while its leader still appends
(docs/mechanisms/pool-shutdown.md).

Three nodes, one index of one shard at two copies. At the shard's leader a writer sends RESTOREs at ack=none, one
after another. A second after the writer starts, the follower gets its SIGTERM; the writer goes on until 1.5 s past
the follower's Stop 3. Every
node's group applies each write slowly (XAPIAND_GROUP_APPLY_DELAY_US), and its close chore holds the chore bit for
a while (XAPIAND_CLOSE_COMMIT_HOLD_MS). Without the early close, the transport carries the leader's appends through
the follower's Stop 3. An apply's lease-less read (`find_key`) then meets the close chore's check-in, and strata's
owner check aborts the follower (write_lease::check_read, an assert).

Checked: the leader acknowledges writes after the follower's Stop 3 (the window is real). The follower exits 0,
logs its group's close, and logs no failed assert and no sanitizer report.

  test_shutdown_applies_follower.py XAPIAND_BINARY [ROUNDS [HOGS]]

The harness is tests/cluster/test_cluster_process.py's; the cluster's start and the index's create are
test_replica_checkpoint.py's.
"""

from __future__ import annotations

import json
import os
import shutil
import signal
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

APPLY_DELAY_US = 2000  # per write on each group's chore
CLOSE_HOLD_MS = 500  # the close chore's hold of its chore bit
BATCH = 40  # documents per RESTORE
LEAD_SECONDS = 1.0  # the writer's head start before the follower's stop
STOP3 = "Stop 3: the indexes"  # the follower's pool shutdown begins (manager.cc join)
STOP3_SECONDS = 30.0  # from the follower's SIGTERM to its Stop 3, at most
AFTER_STOP3 = 1.5  # the writer's run past the follower's Stop 3: three close-chore holds
WRITE_SECONDS = 30.0  # a RESTORE's client timeout
DEADLINE = 10 * 60  # the whole run, in seconds
ABORTS = ("Assertion failed", "owner-only state changed", "a read while another thread's check-in runs chores")


class Writer:
    """RESTOREs at ack=none at `port`, one after another on a thread of its own, until stopped: the time of each
    acknowledgment."""

    def __init__(self, port: int, index: str) -> None:
        self.port, self.index = port, index
        self.stopped = threading.Event()
        self.acked: list[float] = []
        self.refused: list[str] = []
        self.thread = threading.Thread(target=self.run, daemon=True)

    def run(self) -> None:
        n = 0
        while not self.stopped.is_set():
            docs = [{"_id": f"w{n + i}", "text": f"write {n + i}"} for i in range(BATCH)]
            st, _, text = t.http_put(
                self.port, f"/{self.index}/?ack=none", json.dumps(docs), WRITE_SECONDS, method="RESTORE"
            )
            if 200 <= st < 300:
                self.acked.append(time.monotonic())
                n += BATCH
            else:
                self.refused.append(f"{st} {text[:120]}")
                time.sleep(0.05)


def test_follower(binary: str, root: Path) -> None:
    signal.signal(signal.SIGALRM, rc.expired)
    signal.alarm(DEADLINE)
    os.environ["XAPIAND_GROUP_APPLY_DELAY_US"] = str(APPLY_DELAY_US)  # every node's, from its start
    os.environ["XAPIAND_CLOSE_COMMIT_HOLD_MS"] = str(CLOSE_HOLD_MS)
    nodes: list[t.Process] = []
    writer: Writer | None = None
    index = "follow"
    try:
        if not rc.start(binary, root, nodes):
            return
        copies, leader = rc.create(nodes, index)
        follower = next((p for p in copies if p is not leader), None)
        if leader is None or follower is None:
            t.check(False, f"{index}: a leader and a follower copy")
            return
        writer = Writer(leader.http, index)
        writer.thread.start()
        time.sleep(LEAD_SECONDS)
        # One SIGTERM (a second is the stop's insistence): the writer goes on until AFTER_STOP3 past the follower's
        # Stop 3, so the leader's appends reach it while its close chore holds the chore bit.
        follower.process.send_signal(signal.SIGTERM)
        reached = t.until(lambda: STOP3 in follower.text(), STOP3_SECONDS, 0.05)
        stop3 = time.monotonic()
        time.sleep(AFTER_STOP3)
        writer.stopped.set()
        writer.thread.join(WRITE_SECONDS + 5)
        code = follower.exited(t.STOP_WITHIN + t.EXIT_TAIL)
        t.check(
            reached, f"{index}: {follower.name} (the follower) reaches Stop 3 within {STOP3_SECONDS:g} s of its SIGTERM"
        )
        after = sum(1 for at in writer.acked if at > stop3)
        t.check(
            after > 0,
            f"{index}: the leader acknowledges {after} RESTOREs at ack=none after {follower.name}'s Stop 3 "
            f"({len(writer.acked)} in all)",
        )
        text = follower.text()
        t.check(
            code == 0,
            f"{index}: {follower.name} (the follower) exits 0 from its stop, under the leader's appends (exit {code})",
        )
        t.check("closes its group" in text, f"{index}: {follower.name} logs its group's close")
        aborts = [line for line in text.splitlines() if any(a in line for a in ABORTS)]
        t.check(not aborts, f"{index}: {follower.name} logs no failed assert or owner check ({aborts[:2]})")
        reports = t.sanitizer_reports(text)
        t.check(not reports, f"{index}: {follower.name} logs no sanitizer report ({len(reports)})")
    except rc.Deadline as e:
        t.check(False, str(e))
    finally:
        signal.alarm(0)
        if writer is not None:
            writer.stopped.set()
        for p in nodes:
            p.stop()
        os.environ.pop("XAPIAND_GROUP_APPLY_DELAY_US", None)
        os.environ.pop("XAPIAND_CLOSE_COMMIT_HOLD_MS", None)


def main() -> int:
    binary = sys.argv[1]
    label = "shutdown_applies_follower"

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"{label}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(t.run_case, test_follower, binary, label, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
