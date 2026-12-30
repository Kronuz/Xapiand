#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A node starts under any umask, and what it creates is private (docs/mechanisms/state-directories.md).

- started: under umask 002 and 000 a node creates its data directory, serves a PUT and a GET, and a SIGTERM stops
  it with exit 0 (the journal's PosixIO refuses a group-writable directory, so without the fix it exits 78);
- private: every directory and file it created under its data directory, that directory included, has no group or
  other write bit after the start, the PUT and the stop;
- refused: a journal directory the user made 0775 before the first start (`.xapiand/root`, in a data directory
  also made 0775) is still refused with the library's message, the node exits 78, and both keep the user's mode.
  The journal refuses its own directories only: a 0775 data directory alone starts, as it did before the fix.

Prints an `ok` or `FAIL` line per check and exits 1 when one fails.

  test_umask_http.py BINARY [--only started,private,refused]

As root the node runs as nobody, in a data directory the test makes 0755 for it.
"""

from __future__ import annotations

import argparse
import http.client
import json
import os
import pwd
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cluster"))
from test_cluster_process import free_port  # below the ephemeral range

REFUSAL = "journal directory requires exclusive ownership"
READY_WITHIN = 120.0
STOP_WITHIN = 60.0

failures = 0


def check(label: str, ok: bool, got: object) -> bool:
    global failures
    failures += not ok
    print(f"{'ok' if ok else 'FAIL':<4} {label:<66} -> {got}")
    return ok


class Node:
    def __init__(self, binary: str, work: str, case: str, umask: int, data: str) -> None:
        self.port = free_port()
        self.log = os.path.join(work, f"{case}.log")
        argv = [binary, "--port", str(self.port), "--name", f"umask{case}", "--no-multicast", "-D", data]
        if os.geteuid() == 0:
            nobody = pwd.getpwnam("nobody")
            argv += ["--uid", str(nobody.pw_uid), "--gid", str(nobody.pw_gid)]
        with open(self.log, "w") as out:
            self.process = subprocess.Popen(
                argv, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, umask=umask
            )

    def send(self, method: str, path: str, body: str | None = None) -> tuple[int, bytes]:
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            conn.request(method, path, body=body, headers={"Content-Type": "application/json"})
            resp = conn.getresponse()
            return resp.status, resp.read()
        finally:
            conn.close()

    def ready(self) -> bool:
        """True once GET / answers 200; False when the node exits first or the bound passes."""
        deadline = time.monotonic() + READY_WITHIN
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                return False
            try:
                if self.send("GET", "/")[0] == 200:
                    return True
            except OSError:
                pass
            time.sleep(0.25)
        return False

    def placed(self, method: str, path: str, body: str | None = None) -> tuple[int, bytes]:
        """A call retried while it answers 503 (the root or the index not open yet)."""
        status, data = 0, b""
        for _ in range(20):
            status, data = self.send(method, path, body)
            if status != 503:
                break
            time.sleep(0.5)
        return status, data

    def stop(self) -> int | None:
        """SIGTERM, then the exit code; None when it outlives STOP_WITHIN (it is killed)."""
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
        try:
            return self.process.wait(STOP_WITHIN)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            return None

    def text(self) -> str:
        with open(self.log, errors="replace") as fh:
            return fh.read()


def user_directory(path: str, mode: int) -> None:
    """A directory the user makes before the first start: `mode` exactly, owned by whoever the node runs as."""
    os.mkdir(path)
    os.chmod(path, mode)
    if os.geteuid() == 0:
        nobody = pwd.getpwnam("nobody")
        os.chown(path, nobody.pw_uid, nobody.pw_gid)


# Paths every node makes by its first PUT's end: the walk below must have reached them.
EXPECTED = (".xapiand", ".xapiand/root", ".xapiand/groups", "umask")


def shared_writable(data: str, include_root: bool) -> tuple[list[str], int]:
    """Every path under `data` (and `data` itself with `include_root`) with a group or other write bit, and how many
    paths were checked; an expected path that is missing counts as found."""
    paths = [data] if include_root else []
    for root, dirs, files in os.walk(data):
        paths += [os.path.join(root, n) for n in dirs + files]
    found = [f"{name} missing" for name in EXPECTED if os.path.join(data, name) not in paths]
    for path in paths:
        st = os.lstat(path)
        if not stat.S_ISLNK(st.st_mode) and st.st_mode & 0o022:
            found.append(f"{os.path.relpath(path, data)} {stat.S_IMODE(st.st_mode):04o}")
    return found, len(paths)


def started_and_private(binary: str, work: str, umask: int, private: bool) -> None:
    case = f"{umask:03o}"
    data = os.path.join(work, f"data-{case}")
    node_made = os.geteuid() != 0  # as root the test makes the data directory for nobody
    if not node_made:
        user_directory(data, 0o755)
    node = Node(binary, work, case, umask, data)
    ok = True
    try:
        ok = check(f"umask {case}: the node starts and answers GET /", node.ready(), node.process.poll())
        if ok:
            put = node.placed("PUT", "/umask/1?commit", json.dumps({"kept": case}))
            ok = check(f"umask {case}: PUT /umask/1 is stored", 200 <= put[0] < 300, put[0])
            got = node.placed("GET", "/umask/1")
            ok = (
                check(f"umask {case}: GET /umask/1 reads it back", got[0] == 200 and case.encode() in got[1], got[0])
                and ok
            )
    finally:
        code = node.stop()
    ok = check(f"umask {case}: a SIGTERM stops it with exit 0", code == 0, code) and ok
    text = node.text()
    ok = check(f"umask {case}: no journal directory is refused", REFUSAL not in text, REFUSAL in text) and ok
    if private:
        found, walked = shared_writable(data, node_made) if os.path.isdir(data) else (["no data directory"], 0)
        label = f"umask {case}: nothing created has a group or other write bit"
        ok = check(label, not found, found or f"none of {walked} paths") and ok
    if not ok:
        print(text[-3000:])


def refused(binary: str, work: str) -> None:
    data = os.path.join(work, "data-user-0775")
    root = os.path.join(data, ".xapiand", "root")
    user_directory(data, 0o775)
    user_directory(os.path.dirname(root), 0o755)
    user_directory(root, 0o775)
    node = Node(binary, work, "user0775", 0o022, data)
    try:
        if node.ready():
            node.placed("PUT", "/umask/1?commit", json.dumps({"kept": "no"}))
    finally:
        code = node.stop()
    text = node.text()
    ok = check("a user-made 0775 journal directory is refused with the library's message", REFUSAL in text, code)
    ok = check("the refused node exits 78", code == 78, code) and ok
    for path in (data, root):
        mode = stat.S_IMODE(os.stat(path).st_mode)
        name = os.path.relpath(path, work)
        ok = check(f"the user-made {name} keeps its mode 0775", mode == 0o775, f"{mode:04o}") and ok
    if not ok:
        print(text[-3000:])


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--only", default="started,private,refused")
    args = ap.parse_args()
    binary = os.path.abspath(args.binary)
    only = set(args.only.split(","))
    work = tempfile.mkdtemp(prefix="umask-")
    if os.geteuid() == 0:
        os.chmod(work, 0o755)  # nobody reaches its data directories
    try:
        if only & {"started", "private"}:
            for umask in (0o002, 0o000):
                started_and_private(binary, work, umask, "private" in only)
        if "refused" in only:
            refused(binary, work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print(f"failures: {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
