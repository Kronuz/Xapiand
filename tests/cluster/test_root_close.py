#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A root leader's stop with an install of its checkpoint in flight to a learner that never answers
(src/cluster/membership_root.cc RootRecords::close, docs/mechanisms/cluster-membership.md).

held_learner  the learner stays stopped (SIGSTOP) through the leader's SIGTERM: the leader's root close ends at the
              stop's deadline and the process exits 75 (an abandoned stop's code) within the stop budget (35 s,
              src/manager.cc), logging the close it left (A1); the learner resumed and the leader restarted, the
              learner becomes a voter (A2) and the root keeps the tokens committed before the stop

  test_root_close.py XAPIAND_BINARY CASE [ROUNDS [HOGS]]

The harness is test_cluster_process.py's: its processes, checks, rounds, logs and the held install flight
(held_install), which its root_close_in_flight case shares.
"""

from __future__ import annotations

import os
import shutil
import signal
import sys
import tempfile
import time
from collections.abc import Callable
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # tests/cluster, for the harness
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))  # tests/, for spawn_user
import test_cluster_process as t

import spawn_user

ATTEMPTS = 12
STOP_BUDGET = 35.0  # default_shutdown_write_bound (src/manager.cc): DB_TIMEOUT 30 s plus the 5 s reserve
EX_TEMPFAIL = 75  # an abandoned stop's exit (src/manager.cc), a left root close's too


def token_ids(nodes: list[t.Process]) -> list[str]:
    """The ids `token list` names at the root leader."""
    r = t.at_leader(nodes, "list")
    return [line.split("\t")[0] for line in r.stdout.splitlines()[1:]] if r.returncode == 0 else []


def test_held_learner(binary: str, root: Path) -> None:
    """A1: the root leader's SIGTERM with node3's install flight held, node3 stopped throughout: node1's root close,
    its checkpoint refused behind the flight, ends at the stop's deadline and node1 exits 75 within the stop budget,
    never at the flight's 60 s timeout, naming the close it left. A2: node3 resumed and node1 restarted from its
    state, the root grows to three voters, node3 among them: its install completed under the next leader; the
    tokens the root committed before the stop are all there."""
    budget = time.monotonic() + 150.0  # an attempt that holds ends within about 100 s
    for attempt in range(ATTEMPTS):
        if time.monotonic() > budget:
            print(f"held_learner: no attempt left in the budget after {attempt}")
            break
        at = root / f"try{attempt}"
        got = t.held_install(binary, at, "held_learner", attempt)
        if got is None:
            continue
        nodes, port1 = got
        one, _, three = nodes
        try:
            one.create("--ttl", "never")  # a root write after the flight's bundle: the close's checkpoint is past it
            tokens = token_ids(nodes)
            began = time.monotonic()
            one.process.send_signal(signal.SIGTERM)
            code = one.exited(STOP_BUDGET + 10.0)
            took = time.monotonic() - began
            print(f"held_learner: node1 exited {code} in {took:.1f} s, node3 stopped")
            if code is None:
                t.hung(one, f"still running {STOP_BUDGET + 10.0:g} s after SIGTERM")
            t.check(
                code == EX_TEMPFAIL and took < STOP_BUDGET,
                f"node1 exits {EX_TEMPFAIL} within the {STOP_BUDGET:g} s stop budget ({code} in {took:.1f} s)",
            )
            t.check(t.ROOT_CLOSE_LEFT in one.text(), "node1 logs the root close it left at the deadline")
            # A2: node3 resumes, node1 restarts from its state; a leader is elected and installs node3.
            three.process.send_signal(signal.SIGCONT)
            if one.process.poll() is None:
                one.process.kill()
                one.process.wait()
            one = t.Process(binary, at, "node1", ["--cluster-port", str(port1), "--no-multicast"], http=one.http)
            nodes[0] = one
            t.check(one.ready(), "node1 restarts from its state")
            t.check(
                t.root_grown(nodes, 3, 90.0),
                "the root grows to three voters after the stop: node3 installed and promoted",
            )
            roles = t.root_roles(three.http) or {}
            t.check(roles.get("node3") == "voter", f"node3 is a root voter ({roles})")
            after = token_ids(nodes)
            t.check(
                len(tokens) == 2 and after == tokens,
                f"the root keeps what it committed before the stop ({tokens}, then {after})",
            )
        finally:
            for n in nodes:
                n.process.send_signal(signal.SIGCONT)
                n.stop()
            logs(at)
        return
    t.check(False, f"node1 stopped with a root install held in flight (one of {ATTEMPTS} attempts)")


def logs(at: Path) -> None:
    """Each node log of the attempt holds no sanitizer report (a node that exits by _Exit keeps TSan's exit code
    from its status); every log's tail printed once a check failed."""
    for log in sorted(at.glob("*.log")):
        text = log.read_text(errors="replace")
        reports = t.sanitizer_reports(text)
        if not t.check(not reports, f"{log.name}: no sanitizer report ({len(reports)})"):
            print(f"--- {log.name}: the first sanitizer report\n{reports[0]}")
        if t.FAILURES:
            print(f"--- {log.name} (last 40 lines)")
            print("\n".join(text.splitlines()[-40:]))


def main() -> int:
    binary, case = sys.argv[1], sys.argv[2]
    cases: dict[str, Callable[[str, Path], None]] = {"held_learner": test_held_learner}

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"root_close.{case}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(t.run_case, cases[case], binary, case, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[3:])


if __name__ == "__main__":
    sys.exit(main())
