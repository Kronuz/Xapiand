#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A probe that must fail on one named FAIL line (docs/dev/cluster-tests.md "Stall probes").

    harness_expect.py RUNS LINE -- CMD [ARG ...]

Runs CMD up to RUNS times and stops at its first failing run. It exits 1, printing that run's output, when the
output holds `FAIL: LINE...` (LINE is the line's start). A run that failed on another line, or RUNS runs that passed,
exit 0 with every FAIL line renamed, so a `--fails-without` job counts only the named failure.
"""

from __future__ import annotations

import signal
import subprocess
import sys
from types import FrameType


def main() -> int:
    runs, line = int(sys.argv[1]), sys.argv[2]
    cmd = sys.argv[4:] if sys.argv[3] == "--" else sys.argv[3:]
    child: list[subprocess.Popen[str]] = []

    def stop(signum: int, _: FrameType | None) -> None:
        for c in child:
            c.terminate()
        sys.exit(128 + signum)

    signal.signal(signal.SIGTERM, stop)
    for k in range(1, runs + 1):
        child[:] = [subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)]
        out, _ = child[0].communicate()
        code = child[0].returncode
        if code == 0:
            print(out.replace("FAIL:", "fail:"), end="", flush=True)
            print(f"expect: run {k} of {runs} passed", flush=True)
            continue
        if f"FAIL: {line}" in out:
            print(out, end="", flush=True)
            print(f"expect: run {k} of {runs} failed on `FAIL: {line}` (exit {code})", flush=True)
            return 1
        print(out.replace("FAIL:", "fail (not the named line):"), end="", flush=True)
        print(f"expect: run {k} of {runs} failed (exit {code}) without `FAIL: {line}`", flush=True)
        return 0
    print(f"expect: {runs} runs passed: no `FAIL: {line}`", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
