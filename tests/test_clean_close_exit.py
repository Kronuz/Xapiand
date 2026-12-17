#!/usr/bin/env python3
#
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

"""A stop that ends with a status joins before main returns (msg-10).

exit() destroys the main thread's thread-locals before its atexit handlers run, so a join left to the atexit
handler resumes tasks on freed state (TSan: heap-use-after-free in task's trampoline). Each case ends a node with
a status and checks the stop's phases are logged before main's last line, "Removing the pid file.":
- name: the data directory holds another node's name (78 at run()'s start, before the loop);
- port: the HTTP port is taken (the node setup fails on the control loop, which breaks it with the status).
Exits 1 when a case's node exits 0, or logs a Stop line after main's last line or not at all.
"""

from __future__ import annotations

import argparse
import os
import shutil
import socket
import subprocess
import sys
import tempfile

LAST = "Removing the pid file."
STOPS = ("Stop 2: the autocommits", "Stop 3: the indexes")


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def run(binary: str, tmp: str, name: str, port: int, case: str) -> tuple[int | None, str]:
    log = os.path.join(tmp, f"{case}.log")
    argv = [binary, "-vv", "--port", str(port), "--name", name, "--pidfile", os.path.join(tmp, f"{case}.pid")]
    argv += ["--no-multicast", "-D", os.path.join(tmp, "data")]
    with open(log, "w") as out:
        node = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
    try:
        code: int | None = node.wait(timeout=90)
    except subprocess.TimeoutExpired:
        node.kill()
        node.wait()
        code = None
    with open(log, errors="replace") as fh:
        return code, fh.read()


def check(case: str, code: int | None, text: str) -> bool:
    last = text.find(LAST)
    found = {stop: text.find(stop) for stop in STOPS}
    late = [stop for stop, at in found.items() if at < 0 or (last >= 0 and at > last)]
    ok = code not in (None, 0) and last >= 0 and not late
    print(f"{'ok' if ok else 'FAIL'}: {case}: exits {code}, the stop's phases before main's last line (late or missing: {late})")
    if not ok:
        print(text[-3000:])
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    args = ap.parse_args()
    scratch = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), ".scratch")
    os.makedirs(scratch, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="clean_close_exit_", dir=scratch)
    try:
        # The directory gets its name from a first start, ended by the taken port.
        with socket.socket() as taken:
            taken.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            taken.bind(("0.0.0.0", 0))
            taken.listen()
            code, text = run(args.binary, tmp, "exitnode", taken.getsockname()[1], "port")
        ok = check("port", code, text)
        code, text = run(args.binary, tmp, "othernode", free_port(), "name")
        ok = check("name", code, text) and ok
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
