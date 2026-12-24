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

"""A stop beside a root without quorum ends in its own work (docs/mechanisms/stop.md, "Root lookups at the stop").

Three nodes, the root on all three. `kept` and GONE indexes hold a replica on each node; WRITES documents are
written to `kept`. node3 stops; the GONE indexes are deleted, so their tombstones name node3; node2 stops, so node1
runs alone with no root quorum. node3 restarts and is admitted (node1 and node3 make the quorum), and its start's
reconcile leaves the deleted indexes one by one, each a few root lookups. At its first leave node1 is frozen, so the
lookup in flight gets no answer; node3 is stopped while it waits and node1 resumes: node1 alone again, node2 down,
node3 stopping. The stop exits 0 within STOP_OWN_WORK. Then nodes 2 and 3 start again and every acknowledged write
reads back at node3.

CASE frozen is that stop. CASE ready and admitted stop node3 instead the instant its log shows "is Ready to Rock" or
its own admission, node1 running: the drain resumes reconcile's leaves, whose chores end on the join thread.

    test_stop_quorum.py BINARY [CASE] [ROUNDS [HOGS]]
"""

from __future__ import annotations

import os
import signal
import sys
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))
import test_cluster_process as tcp

GONE = 12
WRITES = 20
# A root lookup in flight at the stop ends within one ask of the root leader (ShardMap's ask bound, 2 s), and the
# rest of the stop has nothing in flight: SHUTDOWN_GRACE (5 s) bounds it, past which the HTTP stop cuts its peers.
ASK_BOUND = 2.0
SHUTDOWN_GRACE = 5.0
STOP_OWN_WORK = ASK_BOUND + SHUTDOWN_GRACE  # well under D16's 35 s (DB_TIMEOUT 30 s + SHUTDOWN_RESERVE 5 s)
# Cap on a restart's wait for its admission, Ready or first leave: twice Process.ready()'s 30 s, the slack TSan takes.
START_BOUND = 60.0
SETTINGS = '{"_settings":{"number_of_shards":1,"number_of_replicas":2}}'
LEFT = "Left the deleted index"
# A node's log names its own admission by its cluster id, which the join order gives: not always 3 for node3.
CASES = {"frozen": None, "ready": "is Ready to Rock", "admitted": "cluster: admitted node "}


def test(binary: str, root: Path, case: str) -> None:
    ports = {f"node{i}": tcp.free_port() for i in range(1, 4)}
    nodes: list[tcp.Process] = []

    def start(name: str, token: str | None = None, http: int | None = None) -> tcp.Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast", "-vv"]  # -vv: the leaves are info lines
        args += [a for n in ports if n != name for a in ("--seed", f"127.0.0.1:{ports[n]}")]
        p = tcp.Process(binary, root, name, args, token=token, http=http)
        nodes.append(p)
        return p

    frozen: tcp.Process | None = None
    try:
        one = start("node1")
        tcp.check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--ttl", "never")
        two, three = start("node2", token), start("node3", token)
        for p in (two, three):
            tcp.check(p.ready(), f"{p.name} joins")
        tcp.check(tcp.root_grown([one, two, three], 3, 60.0), "the root grows to three voters")

        for index in ["kept", *(f"gone{i}" for i in range(GONE))]:
            status, body = tcp.landed(lambda index=index: tcp.http_put(one.http, f"/{index}/", SETTINGS), 30.0)
            tcp.check(status in (200, 201, 204), f"PUT /{index}/ answers {status} ({body[:200]})")
        acked = []
        for i in range(WRITES):
            status, body = tcp.landed(lambda i=i: tcp.http_put(one.http, f"/kept/d{i}", f'{{"n": {i}}}'), 30.0)
            if 200 <= status < 300:
                acked.append(i)
        tcp.check(len(acked) == WRITES, f"every write to kept is acknowledged ({len(acked)} of {WRITES})")

        tcp.check(three.stop() == 0, "node3 stops: its replicas miss the deletes")
        for i in range(GONE):
            status, body = tcp.landed(lambda i=i: tcp.http_put(one.http, f"/gone{i}/", "", method="DELETE"), 30.0)
            tcp.check(200 <= status < 300, f"DELETE /gone{i}/ lands with node3 down ({status} {body[:200]})")
        tcp.check(two.stop() == 0, "node2 stops: node1 runs alone, with no root quorum")

        mark = CASES[case]
        before = three.text().count(mark) if mark else 0  # the log appends across node3's lives
        three = start("node3", http=three.http)
        if mark is None:
            seen = tcp.until(lambda: LEFT in three.text(), START_BOUND, 0.005)
            os.kill(one.process.pid, signal.SIGSTOP)
            frozen = one
            left = three.text().count(LEFT)
            tcp.check(
                seen and left < GONE, f"node3's start leaves the deleted indexes, frozen at its leave {left} of {GONE}"
            )
            time.sleep(ASK_BOUND + 1.0)  # past a leave's ask that ends unanswered: a read waits on node1 now
            began = time.monotonic()
            three.process.send_signal(signal.SIGTERM)
            os.kill(one.process.pid, signal.SIGCONT)
            frozen = None
        else:
            seen = tcp.until(lambda: three.text().count(mark) > before, START_BOUND, 0.001)
            three.process.send_signal(signal.SIGTERM)
            began = time.monotonic()
            tcp.check(seen, f"node3's restart logs {mark!r}")
        code = three.exited(60.0)
        took = time.monotonic() - began
        tcp.check(code == 0, f"node3's {case} stop exits 0 ({code})")
        tcp.check(
            took < STOP_OWN_WORK, f"node3's {case} stop ends in its own work: {took:.2f} s, under {STOP_OWN_WORK:g} s"
        )
        tcp.check("tasks of the index registry did not end" not in three.text(), "no registry task outlives the drain")

        two = start("node2", http=two.http)
        three = start("node3", http=three.http)
        for p in (two, three):
            tcp.check(p.ready(30.0), f"{p.name} starts again beside node1 within 30 s")

        def read(i: int) -> tuple[int, str, str]:
            status, body = tcp.http_get(three.http, f"/kept/d{i}")
            return status, "1" if status == 503 else "", body

        missing = []
        for i in acked:
            status, body = tcp.landed(partial(read, i), 30.0)
            if not (200 <= status < 300 and f'"n":{i}' in body.replace(" ", "")):
                missing.append(i)
                # node1's answer tells a write lost from a node3 that has not caught up.
                at_one = tcp.http_get(one.http, f"/kept/d{i}", timeout=10.0)
                print(
                    f"  d{i}: node3 last answered {status} {body[:300]!r}; node1 answers {at_one[0]} {at_one[1][:300]!r}"
                )
        if missing:
            for p in (one, three):
                lines = [line for line in p.text().splitlines() if "kept" in line]
                print(f"--- {p.name}.log, lines naming kept (last 60 of {len(lines)})", *lines[-60:], sep="\n    ")
        tcp.check(not missing, f"every acknowledged write reads back at node3 after the restart (missing {missing})")
    finally:
        if frozen is not None:
            os.kill(frozen.process.pid, signal.SIGCONT)
        for node in nodes:
            node.stop()


def main() -> int:
    binary, extra = sys.argv[1], sys.argv[2:]
    cases = [extra.pop(0)] if extra and extra[0] in CASES else list(CASES)

    def once() -> int:
        import shutil
        import tempfile

        for case in cases:
            root = Path(tempfile.mkdtemp(prefix=f"stop_quorum_{case}.", dir=os.getcwd()))
            try:
                run = partial(tcp.run_case, partial(test, case=case), binary, f"stop_quorum_{case}", root)
                code = tcp.spawn_user.as_node_user(root, run)
            finally:
                if "CLUSTER_PROCESS_KEEP" not in os.environ:
                    shutil.rmtree(root, ignore_errors=True)
            if code != 0:
                return code
        return 0

    return tcp.rounds(once, extra)


if __name__ == "__main__":
    sys.exit(main())
