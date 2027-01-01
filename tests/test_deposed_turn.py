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

Three nodes; index `dt` has a replica on each. CASE random: writers PUT to every node and readers GET by id at
`prefix` on every node. Each round SIGSTOPs the node that leads `dt` while its turns are in use, for longer than an
election, then resumes it, deposed. The round passes when the deposed node answers a GET of `dt` (200, 404, or a 503
that is not "its turn did not come in time") within SERVE_BOUND of its resume. CASE install and CASE lost_quorum hold
a write in the leader's turn (XAPIAND_TURN_HOLD) and take its quorum away: the write answers its unknown outcome, a
504 with no Retry-After, and the node serves again. At the end every node stops within STOP_BOUND.

    test_deposed_turn.py BINARY [CASE] [ROUNDS [HOGS]]
"""

from __future__ import annotations

import os
import random
import re
import signal
import sys
import threading
import time
from collections.abc import Callable
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))
import test_cluster_process as tcp

STOPS = 6
COMMITS = 4
TURN_HOLD = 0.3  # XAPIAND_TURN_HOLD_MS: below the election timeout (1 s), so the write places while it leads
CASES = ("install", "lost_quorum", "random")
KEYS = 8
SETTINGS = '{"_settings":{"number_of_shards":1,"number_of_replicas":2}}'
BUSY = "its turn did not come in time"
# A request's bound is 8 s (request_budget); twice that covers a request in flight at the resume and one after it.
SERVE_BOUND = 16.0
REQUEST_BOUND = 8.0  # request_budget (src/cluster/deadline.h)
UNKNOWN = "The write's outcome is unknown: "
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


def serves(p: tcp.Process, what: str, value: str | None = None) -> bool:
    """`p` answers a GET of `dt/k0` within SERVE_BOUND: 200, 404, or a 503 that is not a turn's busy refusal; with
    `value`, a 200 that reads it."""
    began = time.monotonic()
    last = (0, "")

    def served() -> bool:
        nonlocal last
        try:
            last = tcp.http_get(p.http, "/dt/k0", timeout=10.0)
        except OSError as e:
            last = (0, str(e))
        if value is not None:
            return last[0] == 200 and f'"{value}"' in last[1]
        return last[0] in (200, 404) or (last[0] == 503 and BUSY not in last[1])

    ok = tcp.until(served, SERVE_BOUND, 0.2)
    took = time.monotonic() - began
    reads = f"reads {value} " if value else ""
    tcp.check(ok, f"{what}: {p.name} {reads}within {SERVE_BOUND:g} s ({took:.1f} s, last {last[0]} {last[1][:160]!r})")
    if not ok:
        tcp.hung(p, what)
    return ok


def deposed_while_placed(nodes: dict[str, tcp.Process], start: Callable[[str], tcp.Process]) -> None:
    """CASE install: the leader holds its turn on a write past its schema record read (shard.cc, write_document)
    while both followers are killed, so the write places in its log alone; it stops, the restarted followers elect a
    leader, commit past the placement and restart again, each closing at a checkpoint that cuts its log (a follower
    that kept its log could lead and append the write's index instead), and it resumes behind the cut, so an install
    covers the write's placement.
    The write's deadline (strata e848381a), or the install first (strata 3fc4fb58), answers its waiter with the
    unknown outcome, so its turn passes on and the deposed node serves."""
    name = leader(nodes)
    if not tcp.check(name is not None, "some node logs that it leads dt"):
        return
    assert name is not None
    old = nodes[name]
    writer, answered = held_write(old)
    # Killed, not stopped: a stopped follower's socket would buffer the append and take it at its resume.
    followers = [n for n in nodes if n != name]
    for n in followers:
        nodes[n].process.kill()
        nodes[n].process.wait()
    try:
        time.sleep(TURN_HOLD + 0.4)  # placed in the leader's log alone: the turn waits for its apply
        os.kill(old.process.pid, signal.SIGSTOP)
        others = [start(n) for n in followers]
        for p in others:
            tcp.check(p.ready(), f"{p.name} restarts")
    except BaseException:
        os.kill(old.process.pid, signal.SIGCONT)
        raise
    try:
        # A leader logs its lead at its first write's ready point: a write through a follower elects and finds it.
        status, body = tcp.landed(
            lambda: tcp.http_put(others[0].http, "/dt/c?commit=true", '{"v": "c"}', timeout=10.0), 30.0
        )
        new_name = leader({n: p for n, p in nodes.items() if p is not old})
        tcp.check(
            200 <= status < 300 and new_name is not None,
            f"another node leads dt while {old.name} is stopped ({status} {body[:160]})",
        )
        if new_name is None:
            return
        new = nodes[new_name]
        committed = 0
        for i in range(COMMITS):
            status, _ = tcp.landed(
                lambda i=i: tcp.http_put(new.http, f"/dt/c{i}?commit=true", f'{{"v": "c{i}"}}', timeout=10.0), 30.0
            )
            committed += 200 <= status < 300
        tcp.check(committed == COMMITS, f"{new.name} commits {COMMITS} writes, each a checkpoint ({committed} landed)")
        # Each replica's stop closes dt at a checkpoint that cuts its log past the stopped leader's placement, so
        # whichever leads after the restart catches it up only by an install.
        for p in others:
            code = p.stop()
            tcp.check(code == 0, f"{p.name} stops behind its checkpoint (exit {code})")
        others = [start(n) for n in followers]
        for p in others:
            tcp.check(p.ready(), f"{p.name} restarts behind its checkpoint")
        new = others[0]
    finally:
        os.kill(old.process.pid, signal.SIGCONT)
    # Writes through the new leader apply at the deposed one, so each of its reads refreshes in its turn.
    for i in range(3):
        tcp.landed(lambda i=i: tcp.http_put(new.http, "/dt/k0", f'{{"v": "after{i}"}}', timeout=10.0), 30.0)
        if not serves(old, f"the deposed leader, after write {i}", f"after{i}"):
            break
    writer.join(SERVE_BOUND)
    # Its deadline passed while the node was stopped, or the install covered its placement first: either way the
    # write's outcome is unknown there.
    unknown_outcome(answered, ("its deadline passed", "an install covered its placement"))


def held_write(old: tcp.Process) -> tuple[threading.Thread, list[tuple[int, str, str, float]]]:
    """A PUT to `old` that holds its turn TURN_HOLD past its schema record read, before it proposes; returned once it
    took the turn, with the list its answer goes to: status, Retry-After, body, seconds from its send."""
    answered: list[tuple[int, str, str, float]] = []
    began = time.monotonic()

    def held() -> None:
        try:
            status, retry, body = tcp.http_put(old.http, "/dt/held", '{"v": "held"}', timeout=60.0)
            answered.append((status, retry, body, time.monotonic() - began))
        except OSError as e:
            answered.append((0, "", str(e), time.monotonic() - began))

    marker = Path(os.environ["XAPIAND_TURN_HOLD"])
    marker.touch()
    writer = threading.Thread(target=held, daemon=True)
    writer.start()
    # The write removes the marker past its schema record read, then holds its turn TURN_HOLD before it proposes.
    tcp.check(tcp.until(lambda: not marker.exists(), 30.0, 0.01), f"the held write takes {old.name}'s turn")
    return writer, answered


def unknown_outcome(answered: list[tuple[int, str, str, float]], reasons: tuple[str, ...]) -> None:
    """The held write answered 504 with no Retry-After (never sent again: docs/mechanisms/shard-rpc.md), its text the
    unknown outcome for one of `reasons`."""
    status, retry, body, took = answered[0] if answered else (0, "", "unanswered", 0.0)
    why = next((r for r in reasons if UNKNOWN + r in body), None)
    tcp.check(
        status == 504 and retry == "" and why is not None,
        f"the held write answers 504, no Retry-After, {UNKNOWN!r} + one of {reasons} "
        f"({status}, Retry-After {retry!r}, {took:.1f} s, {body[:200]!r})",
    )


def lost_quorum(nodes: dict[str, tcp.Process], killed: set[str]) -> None:
    """CASE lost_quorum (the correctness review's F2 probe): the leader holds its turn on a write while both followers
    are killed for good, so the write places in its log alone and no new leader ever truncates or installs it. Its
    quorum wait ends at the request's deadline (strata e848381a): the write answers its unknown outcome within its
    bound, its turn passes on, the stranded node answers a GET, and it stops within STOP_BOUND (test()'s end)."""
    name = leader(nodes)
    if not tcp.check(name is not None, "some node logs that it leads dt"):
        return
    assert name is not None
    old = nodes[name]
    writer, answered = held_write(old)
    for n in [n for n in nodes if n != name]:
        nodes[n].process.kill()
        nodes[n].process.wait()
        killed.add(n)
    # The request's bound, and the slack of a loaded host's answer.
    writer.join(REQUEST_BOUND + 4.0)
    unknown_outcome(answered, ("its deadline passed",))
    if answered:
        took = answered[0][3]
        tcp.check(took < REQUEST_BOUND + 4.0, f"the held write answers within its bound ({took:.1f} s)")
    serves(old, f"the stranded leader {old.name}, its followers down")


def test(binary: str, root: Path, case: str) -> None:
    ports = {f"node{i}": tcp.free_port() for i in range(1, 4)}
    nodes: dict[str, tcp.Process] = {}
    killed: set[str] = set()
    stopped: tcp.Process | None = None
    done = threading.Event()

    os.environ["XAPIAND_TURN_HOLD"] = str(root / "turn.hold")
    os.environ["XAPIAND_TURN_HOLD_MS"] = str(int(TURN_HOLD * 1000))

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
                    tcp.http_put(
                        p.http, key + ("?commit=true" if seed == 0 else ""), f'{{"v": "{seed}-{n}"}}', timeout=10.0
                    )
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

        if case == "install":
            deposed_while_placed(nodes, start)
            return
        if case == "lost_quorum":
            lost_quorum(nodes, killed)
            return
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
            tcp.check(
                ok,
                f"round {k}: deposed {name} serves dt within {SERVE_BOUND:g} s ({took:.1f} s, last {last[0]} {last[1][:160]!r})",
            )
            if not ok:
                tcp.hung(p, f"round {k}: deposed {name} does not serve dt")
                return
    finally:
        done.set()
        for w in workers:
            w.join(15.0)
        if stopped is not None:
            os.kill(stopped.process.pid, signal.SIGCONT)
        for p in (p for name, p in nodes.items() if name not in killed):
            began = time.monotonic()
            code = p.stop()
            took = time.monotonic() - began
            tcp.check(
                took < STOP_BOUND and code == 0,
                f"{p.name} stops within {STOP_BOUND:g} s, exit 0 ({took:.1f} s, exit {code})",
            )
        # A sanitizer report in any node's log fails the case (run_case prints them only beside a failed check).
        for log in sorted(root.glob("*.log")):
            reports = tcp.sanitizer_reports(log.read_text(errors="replace"))
            tcp.check(not reports, f"{log.name}: no sanitizer report ({len(reports)})")


def main() -> int:
    binary, extra = sys.argv[1], sys.argv[2:]
    cases = [extra.pop(0)] if extra and extra[0] in CASES else list(CASES)

    def once() -> int:
        import shutil
        import tempfile

        for case in cases:
            root = Path(tempfile.mkdtemp(prefix=f"deposed_turn_{case}.", dir=os.getcwd()))
            try:
                run = partial(tcp.run_case, partial(test, case=case), binary, f"deposed_turn_{case}", root)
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
