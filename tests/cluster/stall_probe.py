#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A probe, not a ctest: start a three-node cluster ROUNDS times, stop it, and stop at the first node that misses
GET / in 60 s or takes over 10 s to end after SIGTERM, with its threads dumped (test_cluster_process.hung, 5 s
after SIGTERM, while the stop still waits) and every log kept. Every
fourth round sends each node SIGUSR1 (a callstack dump: SIGUSR2 to every thread) at 20 Hz for 10 s first.

  stall_probe.py XAPIAND_BINARY ROUNDS OUT_DIR
"""

from __future__ import annotations

import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import test_cluster_process as h


def storm(nodes: list[h.Process], seconds: float) -> None:
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        for n in nodes:
            if n.process.poll() is None:
                n.process.send_signal(signal.SIGUSR1)
        time.sleep(0.05)


def stopped(n: h.Process) -> bool:
    """SIGTERM, then True if the node ends within 10 s; one still running at 5 s has its threads taken then."""
    if n.process.poll() is not None:
        return True
    n.process.send_signal(signal.SIGTERM)
    try:
        n.process.wait(5.0)
        return True
    except subprocess.TimeoutExpired:
        h.hung(n, "still running 5 s after SIGTERM")
    try:
        n.process.wait(5.0)
        return True
    except subprocess.TimeoutExpired:
        pass
    try:
        n.process.wait(20.0)  # one SIGTERM only: a second is an insistence, which cuts the stop short
    except subprocess.TimeoutExpired:
        n.process.kill()
        n.process.wait()
    return False


def round_ok(binary: str, root: Path, r: int) -> bool:
    ports = {f"node{i}": h.free_port() for i in range(1, 4)}
    nodes: list[h.Process] = []

    def start(name: str, token: str | None = None) -> h.Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"]
        args += [a for n in ports if n != name for a in ("--seed", f"127.0.0.1:{ports[n]}")]
        p = h.Process(binary, root, name, args, token=token)
        nodes.append(p)
        return p

    ok = True
    try:
        one = start("node1")
        ok = one.ready(60.0)
        if ok:
            token = one.create("--ttl", "never")
            two, three = start("node2", token), start("node3", token)
            ok = two.ready(60.0) and three.ready(60.0)
        if ok and r % 4 == 0:
            storm(nodes, 10.0)
            ok = all(n.ready(30.0) for n in nodes)
    finally:
        for n in nodes:
            if not stopped(n):
                ok = False
    return ok


def main() -> int:
    binary, rounds, out = sys.argv[1], int(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    return h.spawn_user.as_node_user(out, lambda: probe(binary, rounds, out))


def probe(binary: str, rounds: int, out: Path) -> int:
    for r in range(rounds):
        root = Path(tempfile.mkdtemp(prefix=f"stall.{r}.", dir=out))
        ok = round_ok(binary, root, r)
        print(f"round {r}: {'ok' if ok else 'STALL'}", flush=True)
        if not ok:
            for threads in h.HUNG:
                print(f"--- threads of {threads}")
            for log in sorted(root.glob("*.log")):
                print(f"--- {log}\n" + "\n".join(log.read_text(errors="replace").splitlines()[-30:]))
            return 1
        shutil.rmtree(root, ignore_errors=True)
    print("no stall")
    return 0


if __name__ == "__main__":
    sys.exit(main())
