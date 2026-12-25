#!/usr/bin/env python3
"""latclient against the driver's own client (D224; README.md): the same request bytes, the same responses.

  idcheck.py HARNESS SF CLIENT CORPUS QUERIES RUNS OUT NAME=BIN:WORKDIR...

1. Bytes: a capture server on loopback records every request of the latency phase's plan (floor_c.latency_plan) as
   the harness's `Client` sends it and as latclient sends it; the two byte streams must be equal, request by request.
2. Responses: each BIN serves its WORKDIR's data (a driver load left it) and answers the plan twice, through the
   harness's `Client` and through latclient; status and body must agree per request once timing keys are dropped.
Exit 1 on any difference; OUT gets the counts.
"""

from __future__ import annotations

import json
import socket
import sys
import tempfile
import threading
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
import floor_c  # pyrefly: ignore[missing-import]  # beside this script

VOLATILE = {"took", "time", "elapsed", "#took", "#time", "took_ms"}
PORT = 18995


def norm(v: object) -> object:
    if isinstance(v, dict):
        return {k: norm(x) for k, x in v.items() if k not in VOLATILE}
    if isinstance(v, list):
        return [norm(x) for x in v]
    return v


def parsed(status: int, body: bytes) -> tuple[int, object]:
    try:
        return status, norm(json.loads(body))
    except ValueError:
        return status, body.decode(errors="replace")


class Capture:
    """Answers every request with an empty JSON object and keeps its bytes, over keep-alive connections."""

    def __init__(self) -> None:
        self.sock = socket.create_server(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.seen: list[bytes] = []
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self) -> None:
        while True:
            conn, _ = self.sock.accept()
            threading.Thread(target=self.handle, args=(conn,), daemon=True).start()

    def handle(self, conn: socket.socket) -> None:
        data = b""
        with conn:
            while True:
                while b"\r\n\r\n" not in data:
                    more = conn.recv(65536)
                    if not more:
                        return
                    data += more
                head, _, rest = data.partition(b"\r\n\r\n")
                n = 0
                for line in head.split(b"\r\n")[1:]:
                    name, _, value = line.partition(b":")
                    if name.strip().lower() == b"content-length":
                        n = int(value)
                while len(rest) < n:
                    rest += conn.recv(65536)
                self.seen.append(head + b"\r\n\r\n" + rest[:n])
                data = rest[n:]
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}")

    def take(self) -> list[bytes]:
        out: list[bytes] = self.seen
        self.seen = []
        return out


def bodies_of(path: str) -> list[tuple[int, bytes]]:
    out: list[tuple[int, bytes]] = []
    with open(path, "rb") as fh:
        while line := fh.readline():
            status, n = (int(x) for x in line.split())
            out.append((status, fh.read(n)))
            fh.read(1)
    return out


def main() -> int:
    harness, sf, client, corpus, qpath, runs, out, *arms = sys.argv[1:]
    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    schema = sy.Schema.load(corpus)
    queries = sy.load_queries(qpath)
    report: dict[str, Any] = {"requests": 0, "bytes_differ": 0, "arms": {}}
    bad = 0

    cap = Capture()
    system = sy.make("xapiand", f"127.0.0.1:{cap.port}")
    plan, _, _ = floor_c.latency_plan(system, corpus, schema, queries, int(runs), 7)
    reqs = [r for kind, r in plan if kind != "P"]
    py = sy.Client(f"127.0.0.1:{cap.port}")
    for r in reqs:
        py.call(r)
    py.close()
    by_py = cap.take()
    floor_c.replay(client, cap.port, plan)
    by_c = cap.take()
    differ = [i for i, (a, b) in enumerate(zip(by_py, by_c)) if a != b]
    if len(by_py) != len(reqs) or len(by_c) != len(reqs):
        differ.append(-1)
    report["requests"], report["bytes_differ"] = len(reqs), len(differ)
    print(f"bytes: {len(reqs)} requests, harness client {len(by_py)}, latclient {len(by_c)}, {len(differ)} differ")
    if differ:
        i = differ[0]
        print(f"  first at {i}: {by_py[i][:300]!r}\n           {by_c[i][:300]!r}" if i >= 0 else "  count differs")
    bad += len(differ)

    for arm in arms:
        name, _, rest = arm.partition("=")
        binary, _, workdir = rest.partition(":")
        system = sy.make("xapiand", f"127.0.0.1:{PORT}")
        system.start(sy.Launch(binary, workdir, PORT, cpus=4, shards=1, keep=True))
        try:
            plan, _, _ = floor_c.latency_plan(system, corpus, schema, queries, int(runs), 7)
            timed = [r for kind, r in plan if kind == "T"]
            py = sy.Client(f"127.0.0.1:{PORT}")
            for kind, r in plan:
                if kind == "W":
                    py.call(r)
            a = [parsed(*py.call(r)) for r in timed]
            py.close()
            with tempfile.TemporaryDirectory(prefix="idcheck-") as tmp:
                path = str(Path(tmp) / "bodies")
                floor_c.replay(client, PORT, plan, bodies=path)
                b = [parsed(s, body) for s, body in bodies_of(path)]
        finally:
            system.stop()
        diffs = [i for i, (x, y) in enumerate(zip(a, b)) if x != y] + ([-1] if len(a) != len(b) else [])
        ok2xx = sum(1 for s, _ in a if s < 300)
        report["arms"][name] = {"responses": len(a), "2xx": ok2xx, "differ": len(diffs), "first": diffs[:5]}
        print(
            f"{name}: {len(a)} responses ({ok2xx} 2xx), {len(diffs)} differ" + (f", first {diffs[:3]}" if diffs else "")
        )
        if not ok2xx:
            print(f"{name}: no 2xx answer, nothing compared")
            bad += 1
        bad += len(diffs)
    Path(out).write_text(json.dumps(report, indent=1) + "\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
