#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""Stall probes for the cluster process tests' derived deadlines (docs/dev/cluster-tests.md).

    harness_stall.py TEST_FILE BINARY CASE EVENT TARGET SECONDS

Runs one case of TEST_FILE (test_cluster_process.py, of any commit) unchanged but for one stall: at EVENT it
SIGSTOPs TARGET's process for SECONDS, then SIGCONTs it.

EVENT is `kill:NAME[#N]` (just after the Nth SIGKILL of node NAME, `*` for any node) or `term:NAME[#N]`
(just before the Nth SIGTERM of node NAME, so the node takes the signal when it resumes). TARGET is a node name,
or `leader`: the last node the case's `root_leader()` named. A stopped node is resumed when the probe exits, however it exits.
The stall is recorded in the harness's SLACK when it has `stall` (a stopped node's timers run late by it, which the
harness's own wakes do not see).
"""

from __future__ import annotations

import atexit
import importlib.util
import os
import signal
import subprocess
import sys
import threading
import time
from typing import Any


def load(path: str) -> Any:  # the test file of any commit: its names are dynamic
    spec = importlib.util.spec_from_file_location("cluster_process", path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules["cluster_process"] = module
    spec.loader.exec_module(module)
    return module


def main() -> int:
    path, binary, case, event, target, seconds = sys.argv[1:7]
    kind, _, spec = event.partition(":")
    name, _, nth = spec.partition("#")
    wanted, stall = int(nth or 1), float(seconds)
    module = load(path)

    procs: list[Any] = []
    init = module.Process.__init__

    def tracked(self: Any, *args: object, **kwargs: object) -> None:
        procs.append(self)
        init(self, *args, **kwargs)

    module.Process.__init__ = tracked

    led: list[Any] = []
    root_leader = module.root_leader

    def tracked_leader(*args: object, **kwargs: object) -> object:
        found = root_leader(*args, **kwargs)
        if found is not None:
            led.append(found)
        return found

    module.root_leader = tracked_leader

    stopped: set[int] = set()

    def resume_all() -> None:
        for pid in stopped:
            try:
                os.kill(pid, signal.SIGCONT)
            except OSError:
                pass

    atexit.register(resume_all)
    seen = [0]

    def name_of(popen: subprocess.Popen[bytes]) -> str | None:
        return next((p.name for p in reversed(procs) if getattr(p, "process", None) is popen), None)

    def fire(popen: subprocess.Popen[bytes], at: str) -> None:
        if at != kind or name not in ("*", name_of(popen)):
            return
        seen[0] += 1
        if seen[0] != wanted:
            return
        node = led[-1] if target == "leader" and led else next(p for p in reversed(procs) if p.name == target)
        pid = node.process.pid
        os.kill(pid, signal.SIGSTOP)
        stopped.add(pid)
        if hasattr(getattr(module, "SLACK", None), "stall"):  # a harness that counts injected stalls is told of it
            module.SLACK.stall(node.name, time.monotonic(), stall)
        print(f"stall: SIGSTOP {node.name} (pid {pid}) for {stall:g} s at {event}", flush=True)

        def resume() -> None:
            time.sleep(stall)
            os.kill(pid, signal.SIGCONT)
            stopped.discard(pid)
            print(f"stall: SIGCONT {node.name} (pid {pid})", flush=True)

        threading.Thread(target=resume, name="stall", daemon=True).start()

    kill = subprocess.Popen.kill
    send_signal = subprocess.Popen.send_signal

    def killing(self: subprocess.Popen[bytes]) -> None:
        kill(self)
        fire(self, "kill")

    def signalling(self: subprocess.Popen[bytes], sig: int) -> None:
        if sig == signal.SIGTERM:
            fire(self, "term")
        send_signal(self, sig)

    subprocess.Popen.kill = killing  # type: ignore[method-assign]
    subprocess.Popen.send_signal = signalling  # type: ignore[method-assign]
    sys.argv = [path, binary, case]
    code = module.main()
    if seen[0] < wanted:
        print(f"stall: probe error: {event} happened {seen[0]} of {wanted} times: it stalled nothing", flush=True)
        return 2
    return code


if __name__ == "__main__":
    sys.exit(main())
