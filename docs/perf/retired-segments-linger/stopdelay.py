#!/usr/bin/env python3
"""retired-segments-linger: runs XAPIAND (the real binary) in its own session and passes a SIGTERM on to it only
STOPDELAY_S seconds after it arrives, so a harness that stops the server right after its last commit stops it
after the merges that load started have finished. `--version` execs the binary (the harness reads it).

  STOPDELAY_BIN=XAPIAND STOPDELAY_S=SECONDS stopdelay.py ARGS...
"""

from __future__ import annotations

import os
import signal
import subprocess
import sys
import time


def main() -> int:
    real = os.environ["STOPDELAY_BIN"]
    if sys.argv[1:] == ["--version"]:
        os.execv(real, [real, "--version"])
    delay = float(os.environ.get("STOPDELAY_S", "0"))
    child = subprocess.Popen([real, *sys.argv[1:]], start_new_session=True)
    asked: list[float] = []

    def on_term(_sig: int, _frame: object) -> None:
        asked.append(time.monotonic())

    signal.signal(signal.SIGTERM, on_term)
    signal.signal(signal.SIGINT, on_term)
    while child.poll() is None:
        if asked and time.monotonic() - asked[0] >= delay:
            child.send_signal(signal.SIGTERM)
            return child.wait()
        time.sleep(0.05)
    return child.returncode


if __name__ == "__main__":
    sys.exit(main())
