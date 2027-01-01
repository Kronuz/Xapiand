#!/usr/bin/env python3
#
# Copyright © 2027 Germán Méndez Bravo (Kronuz)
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

"""A default read at a replica awaiting its install sees every acknowledged write (D248).

Three nodes; `kept` holds a replica on each. node3 stops; WRITES documents are written and committed with node3
down, so the leader's log starts past node3's and node3 catches up only by an install. node3 restarts with
XAPIAND_INSTALL_FETCH_DELAY_MS (src/cluster/groups.cc), which holds its install fetches for HOLD seconds: its
replica stays empty that long, as `read=prefix` (the explicit stale read) shows with a 404. Meanwhile every default
read at node3 (get by id, exists, count) answers the write, served by the replica or by the leader, within the
request's bound; with node1 and node2 frozen (no leader to ask) a default read answers a bounded 503, never 404.

    test_replica_prefix.py BINARY [ROUNDS [HOGS]]
"""

from __future__ import annotations

import json
import os
import signal
import sys
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))
import test_cluster_process as tcp

WRITES = 4
HOLD = 40.0  # node3's install waits this long from its start: past every read below
BOUND = 8.0  # cluster::request_budget, a request's deadline (src/cluster/deadline.h)
SLACK = 4.0  # a loaded host's answer past its deadline (sanitizer builds, busy loops)
SETTINGS = '{"_settings":{"number_of_shards":1,"number_of_replicas":2}}'


def timed(call: partial[tuple[int, str, str]]) -> tuple[int, str, float]:
    began = time.monotonic()
    status, _, body = call()
    return status, body, time.monotonic() - began


def get(port: int, path: str) -> tuple[int, str, str]:
    status, body = tcp.http_get(port, path, timeout=BOUND + 30.0)
    return status, "", body


def test(binary: str, root: Path) -> None:
    ports = {f"node{i}": tcp.free_port() for i in range(1, 4)}
    nodes: list[tcp.Process] = []

    def start(name: str, token: str | None = None, http: int | None = None) -> tcp.Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast", "-vv"]
        args += [a for n in ports if n != name for a in ("--seed", f"127.0.0.1:{ports[n]}")]
        p = tcp.Process(binary, root, name, args, token=token, http=http)
        nodes.append(p)
        return p

    frozen: list[tcp.Process] = []
    try:
        one = start("node1")
        tcp.check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--ttl", "never")
        two, three = start("node2", token), start("node3", token)
        for p in (two, three):
            tcp.check(p.ready(), f"{p.name} joins")
        tcp.check(tcp.root_grown([one, two, three], 3, 60.0), "the root grows to three voters")

        status, body = tcp.landed(lambda: tcp.http_put(one.http, "/kept/", SETTINGS), 30.0)
        tcp.check(status in (200, 201, 204), f"PUT /kept/ answers {status} ({body[:200]})")
        status, body = tcp.landed(lambda: tcp.http_put(one.http, "/kept/seed", '{"n": -1}'), 30.0)
        tcp.check(200 <= status < 300, f"a first write reaches every replica ({status} {body[:200]})")
        tcp.check(
            tcp.until(lambda: tcp.http_get(three.http, "/kept/seed?read=prefix")[0] == 200, 30.0),
            "node3's replica holds the first write: it is a member before it stops",
        )

        tcp.check(three.stop() == 0, "node3 stops: its replica misses the writes")
        acked = []
        for i in range(WRITES):
            status, body = tcp.landed(
                lambda i=i: tcp.http_put(one.http, f"/kept/d{i}?commit=true", f'{{"n": {i}}}'), 30.0
            )
            if 200 <= status < 300:
                acked.append(i)
        tcp.check(len(acked) == WRITES, f"every write with node3 down is acknowledged ({len(acked)} of {WRITES})")
        status, body = tcp.landed(lambda: tcp.http_put(one.http, "/kept/:commit", "", method="POST"), 30.0)
        tcp.check(200 <= status < 300, f"the leader commits, cutting its log past node3's ({status} {body[:200]})")

        os.environ["XAPIAND_INSTALL_FETCH_DELAY_MS"] = str(int(HOLD * 1000))
        try:
            three = start("node3", http=three.http)
        finally:
            del os.environ["XAPIAND_INSTALL_FETCH_DELAY_MS"]
        held_until = time.monotonic() + HOLD
        tcp.check(three.ready(30.0), "node3 starts again beside node1 and node2")

        # The control: the replica itself is empty while the install is held, so a default read that answers the
        # write below answers it past the replica's own state.
        status, _ = tcp.http_get(three.http, "/kept/d0?read=prefix")
        tcp.check(status == 404, f"read=prefix at node3 reads its held replica: 404 for d0 ({status})")

        reads = {f"GET d{i}": partial(get, three.http, f"/kept/d{i}") for i in acked}
        reads |= {
            f"HEAD d{i}": partial(tcp.http_status, three.http, "HEAD", f"/kept/d{i}", BOUND + 30.0) for i in acked
        }
        reads["count"] = partial(get, three.http, "/kept/:count")
        answers: dict[str, tuple[int, str, float]] = {}

        def run(name: str) -> None:
            answers[name] = timed(reads[name])

        threads = [threading.Thread(target=run, args=(name,)) for name in reads]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        tcp.check(time.monotonic() < held_until, "every read ran while node3's install was held")
        for name, (status, body, took) in sorted(answers.items()):
            flat = body.replace(" ", "")
            if name.startswith("GET d"):
                i = int(name[5:])
                right = status == 200 and f'"n":{i}' in flat
            elif name == "count":
                try:
                    right = status == 200 and json.loads(body).get("total") == WRITES + 1
                except ValueError:
                    right = False
            else:
                right = status == 200
            tcp.check(
                right, f"{name} at node3 answers the acknowledged write: {status} in {took:.2f} s ({body[:200]!r})"
            )
            tcp.check(took < BOUND + SLACK, f"{name} at node3 answers within its bound: {took:.2f} s")

        for p in (one, two):
            os.kill(p.process.pid, signal.SIGSTOP)
            frozen.append(p)
        status, body, took = timed(partial(get, three.http, "/kept/d0"))
        tcp.check(
            status == 503, f"with node1 and node2 frozen, d0 at node3 answers 503, never 404 ({status} {body[:200]!r})"
        )
        tcp.check(took < BOUND + SLACK, f"that 503 is bounded by the request's deadline: {took:.2f} s")
        tcp.check(time.monotonic() < held_until, "the frozen read ran while node3's install was held")
    finally:
        for p in frozen:
            os.kill(p.process.pid, signal.SIGCONT)
        for node in nodes:
            node.stop()


def main() -> int:
    binary, extra = sys.argv[1], sys.argv[2:]

    def once() -> int:
        import shutil
        import tempfile

        root = Path(tempfile.mkdtemp(prefix="replica_prefix.", dir=os.getcwd()))
        try:
            run = partial(tcp.run_case, test, binary, "replica_prefix", root)
            code = tcp.spawn_user.as_node_user(root, run)
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:
                shutil.rmtree(root, ignore_errors=True)
        return code

    return tcp.rounds(once, extra)


if __name__ == "__main__":
    sys.exit(main())
