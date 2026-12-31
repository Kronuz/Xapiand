#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""`xapiand --dump` and `--restore` of a stopped node's index, end to end.

- dumped: a node indexes N documents through HTTP and stops; `--dump` of the index exits 0 and writes a file;
  `--restore` of that file into an empty data directory exits 0; a node started there answers every document
  with the same value, and its search counts N;
- empty: `--dump` of an index whose one document was deleted exits 0 and writes an empty file;
- absent: `--dump` of an index the data directory does not hold keeps its answer: exit 70 (EX_SOFTWARE), the
  missing shard named, and an empty file.

Each CLI call is bounded (CLI_WITHIN): one that outlives it is a hang, killed and reported.
Prints an `ok` or `FAIL` line per check and exits 1 when one fails.

  test_dump_cli_http.py BINARY [--docs N]
"""

from __future__ import annotations

import argparse
import http.client
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cluster"))
from test_cluster_process import free_port  # below the ephemeral range

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spawn_user  # xapiand refuses root without --uid

CLI_WITHIN = 30.0
READY_WITHIN = 120.0
STOP_WITHIN = 60.0
INDEX = "dumped"
EMPTY = "emptied"
ABSENT = "No such database: absent/.__1"  # the absent index's answer: EX_SOFTWARE and the shard it misses
ABSENT_EXIT = 70

failures = 0


def check(label: str, ok: bool, got: object) -> bool:
    global failures
    failures += not ok
    print(f"{'ok' if ok else 'FAIL':<4} {label:<70} -> {got}")
    return ok


class Node:
    def __init__(self, binary: str, work: str, name: str, data: str) -> None:
        self.port = free_port()
        self.log = os.path.join(work, f"{name}.log")
        argv = [binary, "--port", str(self.port), "--name", name, "--no-multicast", "-D", data]
        with open(self.log, "w") as out:
            self.process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)

    def send(self, method: str, path: str, body: str | None = None) -> tuple[int, bytes]:
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            headers = {"Content-Type": "application/json", "Accept": "application/json"}
            conn.request(method, path, body=body, headers=headers)
            resp = conn.getresponse()
            return resp.status, resp.read()
        finally:
            conn.close()

    def ready(self) -> bool:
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


def cli(binary: str, args: list[str]) -> tuple[int | None, str]:
    """One CLI call bounded by CLI_WITHIN: its exit code (None when it hung and was killed) and its output."""
    proc = subprocess.Popen([binary, *args], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        out, _ = proc.communicate(timeout=CLI_WITHIN)
        code: int | None = proc.returncode
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
        code = None
    return code, out.decode(errors="replace")


def document(i: int) -> dict[str, object]:
    return {"n": i, "name": f"doc {i}", "even": i % 2 == 0, "tags": [f"t{i % 3}", f"t{i % 5}"], "ratio": i / 4}


def body_of(raw: bytes) -> dict[str, object]:
    """A GET's document without the fields the engine writes itself (`#`-prefixed and `_`-prefixed)."""
    obj = json.loads(raw)
    return {k: v for k, v in obj.items() if not k.startswith(("#", "_"))}


def total_of(raw: bytes) -> object:
    obj = json.loads(raw)
    return obj.get("total") if isinstance(obj, dict) else None


def dump(binary: str, data: str, out: str, index: str, case: str, expected: int = 0) -> tuple[bool, str]:
    code, text = cli(binary, ["-D", data, "--out", out, "--dump", index])
    label = f"{case}: --dump {index} exits {expected} within {CLI_WITHIN:.0f} s"
    ok = check(label, code == expected, "hung" if code is None else code)
    if not ok:
        print(text[-3000:])
    return ok, text


def dumped(binary: str, work: str, docs: int) -> None:
    source, target = os.path.join(work, "source"), os.path.join(work, "target")
    out = os.path.join(work, f"{INDEX}.dump")
    node = Node(binary, work, "source", source)
    expected: dict[str, dict[str, object]] = {}
    ok = True
    try:
        ok = check("source: the node starts", node.ready(), node.process.poll())
        for i in range(1, docs + 1) if ok else ():
            status, _ = node.placed("PUT", f"/{INDEX}/{i}?commit", json.dumps(document(i)))
            if not 200 <= status < 300:
                ok = check(f"source: PUT /{INDEX}/{i}", False, status)
                break
            expected[str(i)] = document(i)
        if ok:
            status, _ = node.placed("PUT", f"/{EMPTY}/1?commit", json.dumps({"gone": True}))
            ok = check(f"source: PUT /{EMPTY}/1", 200 <= status < 300, status)
            status, _ = node.placed("DELETE", f"/{EMPTY}/1?commit")
            ok = check(f"source: DELETE /{EMPTY}/1", 200 <= status < 300, status) and ok
    finally:
        code = node.stop()
    ok = check("source: a SIGTERM stops it with exit 0", code == 0, code) and ok
    if not ok:
        print(node.text()[-3000:])
        return

    if dump(binary, source, out, INDEX, "dumped")[0]:
        size = os.path.getsize(out)
        check(f"dumped: the dump of {docs} documents is not empty", size > 0, f"{size} bytes")
        code, text = cli(binary, ["-D", target, "--in", out, "--restore", INDEX])
        if not check(
            "dumped: --restore into an empty data directory exits 0", code == 0, "hung" if code is None else code
        ):
            print(text[-3000:])
        else:
            node = Node(binary, work, "target", target)
            try:
                if check("target: the node starts on the restored directory", node.ready(), node.process.poll()):
                    differ = []
                    for did, want in expected.items():
                        status, raw = node.placed("GET", f"/{INDEX}/{did}")
                        got = body_of(raw) if status == 200 else status
                        if got != want:
                            differ.append(f"{did}: {got!r} != {want!r}")
                    check(f"target: every one of {docs} documents is back by value", not differ, differ[:3] or "all")
                    status, raw = node.placed("SEARCH", f"/{INDEX}/", "{}")
                    total = total_of(raw) if status == 200 else status
                    check(f"target: a search counts {docs} documents", total == docs, total)
            finally:
                code = node.stop()
            check("target: a SIGTERM stops it with exit 0", code == 0, code)

    out = os.path.join(work, f"{EMPTY}.dump")
    if dump(binary, source, out, EMPTY, "empty")[0]:
        size = os.path.getsize(out)
        check("empty: the dump of an index with zero documents is empty", size == 0, f"{size} bytes")

    out = os.path.join(work, "absent.dump")
    ok, text = dump(binary, source, out, "absent", "absent", ABSENT_EXIT)
    if ok:
        check(f"absent: it says {ABSENT!r}", ABSENT in text, text.strip().splitlines()[-1:] or "nothing")
        size = os.path.getsize(out) if os.path.exists(out) else None
        check("absent: the dump of an absent index is empty", size == 0, f"{size} bytes")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--docs", type=int, default=40)
    args = ap.parse_args()
    binary = os.path.abspath(args.binary)
    work = tempfile.mkdtemp(prefix="dump-cli-", dir=os.environ.get("JOB_OUT"))

    def run() -> int:
        dumped(binary, work, args.docs)
        print(f"failures: {failures}")
        return 1 if failures else 0

    try:
        return spawn_user.as_node_user(Path(work), run)  # xapiand refuses root (FreeBSD CI)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
