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

"""clean-close's A3 stop: t10's node shape without t10's workload.

Starts the node, writes and commits one document into each of --indexes indexes (5 shards each, so one shard
written and four never), then sends a PUT whose 25-byte body goes a byte a second and SIGTERMs the node 1 s into
it. Prints the stop's phases from the node's log, in seconds: Stop 1 -> Stop 2 -> Stop 3 -> Stop 4 (absent before
clean-close) -> the log's last line. Exits 1 unless the node exits 0 inside D16's bound (45 s for requests in
flight + 35 s) with every phase found.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

STOPS = ("Stop 1", "Stop 2", "Stop 3", "Stop 4")
# Timestamps are compact (YYYYMMDDHHMMSS.mmm) by default, HH:MM:SS.mmm under iso8601.
STAMP = re.compile(r"(\d\d):?(\d\d):?(\d\d)\.(\d{3})")


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def request(port: int, method: str, path: str, body: bytes = b"", timeout: float = 60) -> int:
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as c:
        head = f"{method} {path} HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n"
        c.sendall(head.encode() + body)
        return int(c.recv(64).split(b" ", 2)[1])


def phases(log: str) -> dict[str, float]:
    """The seconds of day of each Stop line and of the log's last stamped line after Stop 1."""
    marks: dict[str, float] = {}
    with open(log, errors="replace") as fh:
        lines = fh.readlines()
    for line in lines:
        m = STAMP.search(line)
        if not m:
            continue
        t = (int(m[1]) * 60 + int(m[2])) * 60 + int(m[3]) + int(m[4]) / 1000
        for name in STOPS:
            if name in line:
                marks[name] = t
        if "Stop 1" in marks:
            marks["last"] = t
    return marks


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--indexes", type=int, default=70)
    ap.add_argument("--port", type=int, default=0)
    args = ap.parse_args()
    port = args.port or free_port()
    scratch = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), ".scratch")
    os.makedirs(scratch, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="clean_close_stop_", dir=scratch)
    log = os.path.join(tmp, "node.log")
    with open(log, "w") as out:  # the node keeps its own descriptor
        node = subprocess.Popen(
            [
                args.binary,
                "--port",
                str(port),
                "--name",
                "stopnode",
                "--log",
                "milliseconds",
                "-D",
                os.path.join(tmp, "data"),
            ],
            stdout=out,
            stderr=subprocess.STDOUT,
        )
    try:
        for _ in range(240):
            if node.poll() is not None:
                with open(log, errors="replace") as fh:
                    print("node exited early:", fh.read()[-2000:])
                return 2
            try:
                if request(port, "GET", "/", timeout=2) == 200:
                    break
            except OSError:
                time.sleep(0.25)
        else:
            print("node did not come up")
            return 2

        began = time.perf_counter()
        for i in range(args.indexes):
            status = request(port, "PUT", f"/clean_close_{i}/doc?commit", b'{"x": 1}')
            if not 200 <= status < 300:
                print(f"PUT into index {i} answered {status}")
                return 2
        print(f"A3 {args.indexes} indexes written and committed in {time.perf_counter() - began:.2f} s")

        answered: list[float] = []

        def slow_put() -> None:  # one PUT in flight for 25 s, its body sent a byte a second
            body = b'{"x": 1}' + b" " * 17
            with socket.create_connection(("127.0.0.1", port)) as c:
                c.sendall(
                    b"PUT /clean_close_inflight/doc?commit HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n"
                    % len(body)
                )
                for b in body:
                    c.sendall(bytes([b]))
                    time.sleep(1.0)
                c.settimeout(120)
                status = c.recv(64).split(b"\r\n")[0]
                answered.append(time.perf_counter())
                print(f"A3 the in-flight PUT answered {answered[0] - sigterm:.1f} s after SIGTERM", status, flush=True)

        sigterm = time.perf_counter() + 1.0
        threading.Thread(target=slow_put, daemon=True).start()
        time.sleep(1.0)
        node.send_signal(signal.SIGTERM)
        try:
            node.wait(timeout=45 + 35)
        except subprocess.TimeoutExpired:
            print("FAIL the node did not stop within D16's 80 s of SIGTERM")
            return 1
        exited = time.perf_counter()
        time.sleep(0.2)  # the PUT's thread prints its answer
        after = (
            f", {exited - answered[0]:.2f} s after the in-flight PUT answered"
            if answered
            else ", the in-flight PUT unanswered"
        )
        print(f"graceful stop: the node exited {node.returncode} in {exited - sigterm:.1f} s{after}")
        marks = phases(log)
        if not {"Stop 1", "Stop 2", "Stop 3"} <= marks.keys():
            print("FAIL A3 stop phases: not found in the node log", sorted(marks))
            return 1
        s4 = marks.get("Stop 4", marks["last"])
        row = {
            "stop1": round(marks["Stop 2"] - marks["Stop 1"], 3),
            "stop2": round(marks["Stop 3"] - marks["Stop 2"], 3),
            "stop3": round(s4 - marks["Stop 3"], 3),
            "stop4": round(marks["last"] - s4, 3),
            "put_to_exit": round(exited - answered[0], 3) if answered else None,
            "exit": node.returncode,
        }
        print(
            f"A3 stop phases: stop1 {row['stop1']:.3f} s, stop2 {row['stop2']:.3f} s, stop3 {row['stop3']:.3f} s, stop4 to the last line {row['stop4']:.3f} s"
        )
        print("A3 row:", json.dumps(row))
        if node.returncode != 0:
            print(f"FAIL the node's stop exited {node.returncode}")
            return 1
        return 0
    finally:
        if node.poll() is None:
            node.kill()
            node.wait()
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
