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

"""A deposed leader's index turn is released (cluster-gate F5, docs/mechanisms/pool-shutdown.md).

Three nodes; index `dt` has a replica on each. Writers PUT to every node and readers GET by id at `prefix` on every
node. Each round SIGSTOPs the node that leads `dt` while its turns are in use, for longer than an election, then
resumes it, deposed. The round passes when the deposed node answers a GET of `dt` (200, 404, or a 503 that is not
"its turn did not come in time") within SERVE_BOUND of its resume. At the end every node stops within STOP_BOUND.

    test_deposed_turn.py BINARY [ROUNDS [HOGS]]
"""

from __future__ import annotations

import os
import random
import re
import signal
import sys
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))
import test_cluster_process as tcp

STOPS = 6
KEYS = 8
SETTINGS = '{"_settings":{"number_of_shards":1,"number_of_replicas":2}}'
BUSY = "its turn did not come in time"
# A request's bound is 8 s (request_budget); twice that covers a request in flight at the resume and one after it.
SERVE_BOUND = 16.0
STOP_BOUND = 40.0  # DB_TIMEOUT 30 s + SHUTDOWN_RESERVE 5 s, and the process's exit
LEADS = re.compile(r"The index 'xapiand://(node\d)/dt' leads its group in term (\d+)")


def leader(nodes: dict[str, tcp.Process]) -> str | None:
    """The node of the highest term any log names as `dt`'s leader."""
    best: tuple[int, str] | None = None
    for p in nodes.values():
        for name, term in LEADS.findall(p.text()):
            if best is None or int(term) > best[0]:
                best = (int(term), name)
    return best[1] if best else None


def test(binary: str, root: Path) -> None:
    ports = {f"node{i}": tcp.free_port() for i in range(1, 4)}
    nodes: dict[str, tcp.Process] = {}
    stopped: tcp.Process | None = None
    done = threading.Event()

    def start(name: str, token: str | None = None) -> tcp.Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast", "-vv"]
        args += [a for n in ports if n != name for a in ("--seed", f"127.0.0.1:{ports[n]}")]
        p = tcp.Process(binary, root, name, args, token=token)
        nodes[name] = p
        return p

    def load(seed: int, write: bool) -> None:
        rng = random.Random(seed)
        n = 0
        while not done.is_set():
            p = nodes[rng.choice(sorted(nodes))]
            if p is stopped:
                continue
            key = f"/dt/k{rng.randrange(KEYS)}"
            try:
                if write:
                    n += 1
                    tcp.http_put(p.http, key, f'{{"v": "{seed}-{n}"}}', timeout=10.0)
                else:
                    tcp.http_get(p.http, key, timeout=10.0)
            except OSError:
                time.sleep(0.05)

    workers: list[threading.Thread] = []
    try:
        one = start("node1")
        tcp.check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--ttl", "never")
        two, three = start("node2", token), start("node3", token)
        for p in (two, three):
            tcp.check(p.ready(), f"{p.name} joins")
        tcp.check(tcp.root_grown(list(nodes.values()), 3, 60.0), "the root grows to three voters")
        status, body = tcp.landed(lambda: tcp.http_put(one.http, "/dt/", SETTINGS), 30.0)
        tcp.check(status in (200, 201, 204), f"PUT /dt/ answers {status} ({body[:200]})")
        status, body = tcp.landed(lambda: tcp.http_put(one.http, "/dt/k0", '{"v": "first"}'), 30.0)
        tcp.check(200 <= status < 300, f"the first write lands ({status} {body[:200]})")

        workers = [threading.Thread(target=load, args=(i, i < 3), daemon=True) for i in range(6)]
        for w in workers:
            w.start()
        rng = random.Random(int(os.environ.get("DEPOSED_TURN_SEED", "1")))
        for k in range(1, STOPS + 1):
            time.sleep(rng.uniform(2.0, 4.0))
            name = leader(nodes)
            if not tcp.check(name is not None, f"round {k}: some node logs that it leads dt"):
                return
            assert name is not None
            p = nodes[name]
            os.kill(p.process.pid, signal.SIGSTOP)
            stopped = p
            time.sleep(rng.uniform(5.0, 8.0))  # past an election: another node leads dt
            os.kill(p.process.pid, signal.SIGCONT)
            stopped = None
            resumed = time.monotonic()
            last = (0, "")

            def served(p: tcp.Process = p) -> bool:
                nonlocal last
                try:
                    last = tcp.http_get(p.http, f"/dt/k{rng.randrange(KEYS)}", timeout=10.0)
                except OSError as e:
                    last = (0, str(e))
                return last[0] in (200, 404) or (last[0] == 503 and BUSY not in last[1])

            ok = tcp.until(served, SERVE_BOUND, 0.2)
            took = time.monotonic() - resumed
            tcp.check(ok, f"round {k}: deposed {name} serves dt within {SERVE_BOUND:g} s ({took:.1f} s, last {last[0]} {last[1][:160]!r})")
            if not ok:
                tcp.hung(p, f"round {k}: deposed {name} does not serve dt")
                return
    finally:
        done.set()
        for w in workers:
            w.join(15.0)
        if stopped is not None:
            os.kill(stopped.process.pid, signal.SIGCONT)
        for p in nodes.values():
            began = time.monotonic()
            code = p.stop()
            took = time.monotonic() - began
            tcp.check(took < STOP_BOUND, f"{p.name} stops within {STOP_BOUND:g} s ({took:.1f} s, exit {code})")


def main() -> int:
    binary, extra = sys.argv[1], sys.argv[2:]

    def once() -> int:
        import shutil
        import tempfile

        root = Path(tempfile.mkdtemp(prefix="deposed_turn.", dir=os.getcwd()))
        try:
            run = partial(tcp.run_case, test, binary, "deposed_turn", root)
            code = tcp.spawn_user.as_node_user(root, run)
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:
                shutil.rmtree(root, ignore_errors=True)
        return code

    return tcp.rounds(once, extra)


if __name__ == "__main__":
    sys.exit(main())
