#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""Self-tests of the cluster process harness's checks (docs/dev/cluster-tests.md "Harness self-tests").

    harness_selftest.py TEST_FILE [all|vacuous|stub|e922cd]

`all` (the default) passes when the down check (check_down) admits job 261223-193516-6c260d run 4's down across a
leader change and job 261224-025622-e922cd run 3's `up -> down` by a leader stalled 2.5 s, and rejects downs no leader
change or stall explains, and when run_case fails a case whose stub node logs a stop's deadline line and exits 0
within its bound, one line at a time. `vacuous` and `stub` run one rejected input through the real check and fail on
its FAIL line: a 4 s down with no leader change while a follower is cut off, and a stub that logs every deadline line.
`e922cd` runs e922cd run 3 through the real check: it passes where the check reads `up -> down` and the stall.
"""

from __future__ import annotations

import contextlib
import importlib.util
import io
import os
import shutil
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path
from typing import Any

STUB = """#!/usr/bin/env python3
import os, signal, sys, time
lines = [line for line in os.environ.get("STUB_LINES", "").split("\\n") if line]
def term(*_):
    print("Signal received: term", flush=True)
    for line in lines:
        print(time.strftime("\\u258c%Y%m%d%H%M%S.000000 ") + line, flush=True)
    sys.exit(0)
signal.signal(signal.SIGTERM, term)
print("stub ready", flush=True)
while True:
    time.sleep(1)
"""
# Each deadline line src/manager.cc logs, as it logs it.
DEADLINES = [
    "1 control tasks and 1 tasks of the index registry did not end",
    "The cluster's root close did not end by the stop's deadline: left to the next root leader",
    "Index chores were still running at the shutdown deadline",
    "The control loop's unfinished tasks are left running",
    "Shutdown abandoned 1 unfinished item after waiting 35000 ms for the writes in flight:",
    "Shutdown abandoned the indexes that are still in use:",
    "Exiting with unfinished writes abandoned (see above).",
]


def load(path: str) -> Any:  # the test file of any commit: its names are dynamic
    sys.path.insert(0, str(Path(path).parent))
    spec = importlib.util.spec_from_file_location("cluster_process", path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules["cluster_process"] = module
    spec.loader.exec_module(module)
    return module


def at(t: float) -> str:
    """Epoch seconds as a log line's local stamp."""
    return time.strftime("%Y%m%d%H%M%S", time.localtime(t)) + f".{int(t % 1 * 1e6):06d}"


def run_6c260d(t: Any) -> bool:
    """Job 261223-193516-6c260d run 4: node2 led from 230006.4, stepped down 450 ms after node3's kill (its one-pass
    `up -> suspect -> down`), and node1, elected, logged the down 2,620 ms after the kill."""
    node2 = (
        "▍20261223230011.905325 cluster: root install under way to node 4\n"
        "▌20261223230012.405828 cluster: this node (2) up -> suspect\n"
        "▌20261223230012.405837 cluster: this node (2) suspect -> down\n"
        "▍20261223230013.661519 cluster: this node (2) down -> up\n"
    )
    node1 = (
        "▌20261223230014.069604 cluster: node 3 up -> suspect\n▌20261223230014.571756 cluster: node 3 suspect -> down\n"
    )
    killed = t.stamp_of("20261223230014.571756") - 2.620
    return t.check_down(3, {"node1": node1, "node2": node2}, "node2", killed, time.monotonic())


def run_e922cd(t: Any, took: float = 2.511, stall: float | None = 2.5) -> bool:
    """Job 261224-025622-e922cd run 3: node3 led and was SIGSTOPped `stall` s (None: no stall recorded) at node2's
    kill; resumed, its first sweep found every silence past both thresholds and logged `up -> down` for all four,
    node 2's `took` s after the kill (2,511 ms), the live ones back up within 27 ms, then its CheckQuorum step-down
    251 ms later."""
    killed, since = time.time() - 60.0, time.monotonic()
    downs = "".join(f"▌{at(killed + took)} cluster: node {n} up -> down\n" for n in (1, 2, 4, 5))
    node3 = (
        downs
        + f"▍{at(killed + took + 0.027)} cluster: node 1 down -> up\n"
        + f"▌{at(killed + took + 0.251)} cluster: this node (3) up -> suspect\n"
        + f"▌{at(killed + took + 0.251)} cluster: this node (3) suspect -> down\n"
    )
    node1 = f"▌{at(killed + 0.9)} cluster: this node (1) up -> suspect\n"
    if stall is not None and hasattr(t.SLACK, "stall"):
        t.SLACK.stall("node3", since + 0.001, stall)
    try:
        return t.check_down(2, {"node1": node1, "node3": node3}, "node3", killed, since)
    finally:
        if hasattr(t.SLACK, "stalls"):
            t.SLACK.stalls.clear()


def run_down(t: Any, took: float, step_down: float | None, by: str, was: str = "suspect") -> bool:
    """A down `took` s after the kill, logged by `by` (node1 led at the kill) as `was -> down`, node1's step-down line
    `step_down` s after it (None: none), while node2's standing is lapsed from before the kill to the end."""
    killed = time.time() - 60.0
    logs = {
        "node1": "",
        "node2": f"▌{at(killed - 5.0)} cluster: this node (2) up -> suspect\n"
        f"▌{at(killed - 4.5)} cluster: this node (2) suspect -> down\n",
    }
    if step_down is not None:
        logs["node1"] += f"▌{at(killed + step_down)} cluster: this node (1) up -> suspect\n"
    logs[by] += f"▌{at(killed + took)} cluster: node 3 {was} -> down\n"
    return t.check_down(3, logs, "node1", killed, time.monotonic())


def run_stub(t: Any, lines: list[str]) -> int:
    """run_case of one case whose stub node logs `lines` on SIGTERM and exits 0 at once."""
    root = Path(tempfile.mkdtemp(prefix="harness_selftest.", dir=os.getcwd()))
    try:
        stub = root / "stub.py"
        stub.write_text(STUB)
        stub.chmod(0o755)
        os.environ["STUB_LINES"] = "\n".join(lines)

        def case(binary: str, at: Path) -> None:
            node = t.Process(binary, at, "stub", [])
            t.check(t.until(lambda: "stub ready" in node.text(), 10.0), "the stub starts")
            t.check(node.stop() == 0, "the stub exits 0 on SIGTERM")

        return t.run_case(case, str(stub), "stub", root)
    finally:
        os.environ.pop("STUB_LINES", None)
        shutil.rmtree(root, ignore_errors=True)


def quietly(t: Any, run: Callable[[], object]) -> tuple[object, str]:
    """`run`'s result and output, its checks kept out of the harness's FAILURES."""
    kept = list(t.FAILURES)
    t.FAILURES.clear()
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        result = run()
    t.FAILURES[:] = kept
    return result, out.getvalue().replace("FAIL:", "rejected:").strip()


def main() -> int:
    t = load(sys.argv[1])
    mode = sys.argv[2] if len(sys.argv) > 2 else "all"
    if mode == "vacuous":
        run_down(t, 4.0, None, "node1")
        return 1 if t.FAILURES else 0
    if mode == "stub":
        return run_stub(t, DEADLINES)
    if mode == "e922cd":
        run_e922cd(t)
        return 1 if t.FAILURES else 0

    def expect(want: object, run: Callable[[], object], what: str) -> None:
        got, out = quietly(t, run)
        said = [line for line in out.splitlines() if "rejected:" in line] or out.splitlines()[-1:] or ["no output"]
        t.check(got == want, f"{what} ({said[0].strip()})")

    expect(True, lambda: run_6c260d(t), "6c260d run 4's down across a leader change passes")
    expect(True, lambda: run_down(t, 1.5, None, "node1"), "a 1.5 s down by the leader passes")
    expect(True, lambda: run_down(t, 1.5, None, "node1", "up"), "a 1.5 s `up -> down` by the leader passes")
    expect(True, lambda: run_e922cd(t), "e922cd run 3's `up -> down` by the leader stalled 2.5 s passes")
    expect(False, lambda: run_e922cd(t, stall=None), "e922cd run 3's down with no stall recorded fails")
    expect(False, lambda: run_e922cd(t, took=4.5), "a 4.5 s down by a leader stalled 2.5 s fails")
    expect(False, lambda: run_e922cd(t, stall=0.5), "e922cd run 3's down with a 0.5 s stall recorded fails")
    for took in (4.0, 9.0):
        expect(False, lambda took=took: run_down(t, took, None, "node1"), f"a {took:g} s down, no leader change, fails")
    expect(False, lambda: run_down(t, 4.0, 5.0, "node1"), "a 4 s down before the leader's step-down fails")
    expect(False, lambda: run_down(t, 4.0, None, "node2"), "a 4 s down by another node, no step-down line, fails")
    expect(True, lambda: run_down(t, 4.0, 1.0, "node2"), "a 4 s down 1 s after the leader's step-down passes")
    expect(0, lambda: run_stub(t, []), "a stub stop with no deadline line passes run_case")
    for line in DEADLINES:
        expect(1, lambda line=line: run_stub(t, [line]), f"a stub stop that logs `{line}` and exits 0 fails run_case")
    if t.FAILURES:
        print(f"{len(t.FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
