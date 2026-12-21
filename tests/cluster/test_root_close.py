#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A root leader's stop with an install of its checkpoint in flight to a learner that never answers
(src/cluster/membership_root.cc RootRecords::close, docs/mechanisms/cluster-membership.md).

held_learner  the learner stays stopped (SIGSTOP) through the leader's SIGTERM: the leader's root close ends at the
              stop's deadline and the process exits within the stop budget (35 s, src/manager.cc), logging the close
              it left (A1); the learner resumed and the leader restarted, the learner becomes a voter (A2)

  test_root_close.py XAPIAND_BINARY CASE [ROUNDS [HOGS]]

The harness is test_cluster_process.py's: its processes, checks, rounds and logs.
"""

from __future__ import annotations

import os
import re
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
LEFT = "The cluster's root close did not end by the stop's deadline: left to the next root leader"

JOINED = re.compile(r"cluster: joined cluster \w+ as node (\d+)")
ADMITTED = re.compile(r"cluster: admitted node \d+ \(admission")
REPORT = re.compile(r"cluster: (?:no root install under way|root install under way to node ([\d, ]+))")


def installing(text: str) -> list[str]:
    """The nodes a leader's latest install report names."""
    last = None
    for last in REPORT.finditer(text):
        pass
    return last.group(1).split(", ") if last and last.group(1) else []


def held_install(binary: str, at: Path, attempt: int) -> tuple[list[t.Process], int, str] | None:
    """Node1 founds, restarts after its first token (its stop's checkpoint cuts the root log, so a joiner's replica
    installs a checkpoint), and node2 and node3 join. Node3 is stopped as soon as it is admitted, then runs in slices
    of a few ms, each followed by 0.3 s stopped, until node1's latest report names it, and still does 0.5 s later:
    an install flight to node3 that cannot end while it is stopped. The processes, node1's cluster port and node3's
    id; None, the processes stopped, when no flight was held."""
    port1 = t.free_port()
    one = t.Process(binary, at, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        if not t.check(one.ready(), "node1 founds and answers GET /"):
            return None
        token = one.create("--ttl", "never")
        if not t.check(one.stop() == 0, "node1 stops after its first token"):  # its checkpoint cuts the root log
            return None
        one = t.Process(binary, at, "node1", ["--cluster-port", str(port1), "--no-multicast"], http=one.http)
        nodes[0] = one
        if not t.check(one.ready(), "node1 restarts with its port open"):
            return None
        for name in ("node2", "node3"):
            args = ["--cluster-port", str(t.free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]
            nodes.append(t.Process(binary, at, name, args, token=token))
        last = nodes[-1]

        def stopped_at_admission() -> bool:
            if not ADMITTED.search(last.text()):
                return False
            last.process.send_signal(signal.SIGSTOP)
            return True

        if not t.until(stopped_at_admission, 60.0, 0.002):
            print(f"held_learner: attempt {attempt}: node3 not admitted in 60 s")
            return None
        m = JOINED.search(last.text())
        node3 = m.group(1) if m else ""

        def named() -> bool:
            return node3 != "" and node3 in installing(one.text())

        slices, step, ends = 0, 0.001, time.monotonic() + 60.0
        while not named() and time.monotonic() < ends:
            last.process.send_signal(signal.SIGCONT)
            time.sleep(step)
            last.process.send_signal(signal.SIGSTOP)
            slices += 1
            step = min(step * 1.5, 0.004)
            t.until(named, 0.3, 0.01)
        if not named():
            print(f"held_learner: attempt {attempt}: no install to node {node3 or '?'} in {slices} slices")
            return None
        time.sleep(0.5)
        if not named():
            print(f"held_learner: attempt {attempt}: the install ended: no flight to hold")
            return None
        print(f"held_learner: attempt {attempt}: node3 (node {node3}) held after {slices} slices")
        held, nodes = nodes, []
        return held, port1, node3
    finally:
        for n in nodes:  # a round that held nothing
            n.process.send_signal(signal.SIGCONT)
            n.stop()


def test_held_learner(binary: str, root: Path) -> None:
    """A1: the root leader's SIGTERM with node3's install flight held, node3 stopped throughout: node1's root close,
    its checkpoint refused behind the flight, ends at the stop's deadline and node1 exits within the stop budget,
    never at the flight's 60 s timeout, naming the close it left. A2: node3 resumed and node1 restarted from its
    state, the root grows to three voters, node3 among them: its install completed under the next leader."""
    budget = time.monotonic() + 150.0  # an attempt that holds ends within about 100 s
    for attempt in range(ATTEMPTS):
        if time.monotonic() > budget:
            print(f"held_learner: no attempt left in the budget after {attempt}")
            break
        at = root / f"try{attempt}"
        got = held_install(binary, at, attempt)
        if got is None:
            continue
        nodes, port1, _ = got
        one, _, three = nodes
        try:
            one.create("--ttl", "never")  # a root write after the flight's bundle: the close's checkpoint is past it
            began = time.monotonic()
            one.process.send_signal(signal.SIGTERM)
            code = one.exited(STOP_BUDGET + 10.0)
            took = time.monotonic() - began
            print(f"held_learner: node1 exited {code} in {took:.1f} s, node3 stopped")
            if code is None:
                t.hung(one, f"still running {STOP_BUDGET + 10.0:g} s after SIGTERM")
            t.check(
                code is not None and took < STOP_BUDGET,
                f"node1 exits within the {STOP_BUDGET:g} s stop budget ({code} in {took:.1f} s)",
            )
            t.check(LEFT in one.text(), "node1 logs the root close it left at the deadline")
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
