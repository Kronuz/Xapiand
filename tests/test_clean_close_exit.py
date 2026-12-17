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

"""A stop joins once, on the main thread, and the process exits with the first status raised, or 0 without one.

exit() destroys the main thread's thread-locals before its atexit handlers run, so a join left to the atexit
handler resumes tasks on freed state (TSan: heap-use-after-free in task's trampoline, msg-10). Each case stops a node
before it serves and checks its exit code and the whole stop: each Stop line logged once, in order, before main's
last line, "Removing the pid file.":
- port: the HTTP port is taken (the node setup fails on the control loop, which breaks it with the status: 69);
- name: the data directory holds another node's name (78 at run()'s start, before the loop);
- term: a SIGTERM while the cluster founds: the stop ends its admission, which is logged as the stop, not as a
  failure, and the process exits as a stop does: 0, never 78 (lead, 2026-12-17).
No case may leave the manager alive at exit (the atexit handler says so on stderr), nor may a dump (D2).
Exits 1 when a case fails.
"""

from __future__ import annotations

import argparse
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

LAST = "Removing the pid file."
STOPS = ("Stop 2: the autocommits", "Stop 3: the indexes", "Stop 4: the journal host")
FOUNDED = "founded cluster"
SETUP_FAILED = "The node setup failed: ending the process with status 69"
ADMISSION_STOPPED = "cluster: stopped before admission"
ADMISSION_FAILED = "stopped while waiting for admission"
ALIVE = "The manager is still alive at exit"


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def run(binary: str, tmp: str, name: str, port: int, case: str, term: bool = False) -> tuple[int | None, str]:
    """Runs a node to its exit; with `term`, sends it a SIGTERM once its log shows the cluster founding."""
    log = os.path.join(tmp, f"{case}.log")
    data = os.path.join(tmp, f"{case}-data" if term else "data")
    argv = [binary, "-vv", "--port", str(port), "--name", name, "--pidfile", os.path.join(tmp, f"{case}.pid")]
    argv += ["--no-multicast", "-D", data]
    with open(log, "w") as out:
        node = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
    deadline = time.monotonic() + 90
    sent = not term
    while node.poll() is None and time.monotonic() < deadline:
        if not sent:
            with open(log, errors="replace") as fh:
                if FOUNDED in fh.read():
                    node.send_signal(signal.SIGTERM)
                    sent = True
        time.sleep(0.005)
    code = node.poll()
    if code is None:
        node.kill()
        node.wait()
    with open(log, errors="replace") as fh:
        return code, fh.read()


def check(
    case: str, expected: int, code: int | None, text: str, needs: str | None = None, never: str | None = None
) -> bool:
    last = text.find(LAST)
    problems = [] if ALIVE not in text else ["the manager is alive at exit"]
    if never is not None and never in text:
        problems.append(f"a {never!r} line")
    if code != expected:
        problems.append(f"exits {code}, not {expected}")
    if last < 0 or text.count(LAST) != 1:
        problems.append("main's last line is missing or repeated")
    if needs is not None and needs not in text:
        problems.append(f"no {needs!r} line")
    at = -1
    for stop in STOPS:
        count = text.count(stop)
        found = text.find(stop)
        if count != 1:
            problems.append(f"{stop!r} logged {count} times")
        elif found < at:
            problems.append(f"{stop!r} out of order")
        elif last >= 0 and found > last:
            problems.append(f"{stop!r} after main's last line")
        at = max(at, found)
    ok = not problems
    print(
        f"{'ok' if ok else 'FAIL'}: {case}: {'; '.join(problems) if problems else f'exits {code}, one stop before main ends'}"
    )
    if not ok:
        print(text[-3000:])
    return ok


def dump(binary: str, tmp: str) -> bool:
    """Dumps an index of the name case's directory: the dump's manager is destroyed before main ends."""
    argv = [
        binary,
        "-vv",
        "--pidfile",
        os.path.join(tmp, "dump.pid"),
        "-D",
        os.path.join(tmp, "data"),
        "--dump",
        "absent",
    ]
    node = subprocess.run(
        argv, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", timeout=90, check=False
    )
    text = node.stdout + node.stderr
    problems = [] if ALIVE not in text else ["the manager is alive at exit"]
    if text.count(LAST) != 1:
        problems.append("main's last line is missing or repeated")
    ok = not problems
    print(
        f"{'ok' if ok else 'FAIL'}: dump: {'; '.join(problems) if problems else f'exits {node.returncode}, the manager destroyed'}"
    )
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
        with socket.socket() as taken:
            taken.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            taken.bind(("0.0.0.0", 0))
            taken.listen()
            port = taken.getsockname()[1]
            # The directory gets its name from a first start, ended by the taken port.
            code, text = run(args.binary, tmp, "exitnode", port, "port")
            ok = check("port", 69, code, text, SETUP_FAILED)
            code, text = run(args.binary, tmp, "termnode", port, "term", term=True)
            ok = check("term", 0, code, text, ADMISSION_STOPPED, ADMISSION_FAILED) and ok
        code, text = run(args.binary, tmp, "othernode", free_port(), "name")
        ok = check("name", 78, code, text) and ok
        ok = dump(args.binary, tmp) and ok
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
