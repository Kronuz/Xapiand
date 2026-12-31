#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The server's startup running the cluster side (src/manager.cc start_cluster, src/cluster/server.h).

single         an empty directory founds a cluster of one: HTTP port alone, no UDP socket for 10 s,
               a 0700 state directory and a 0600 local socket, membership routes 404 on HTTP (A7); first, with no
               node, `resent` against a local stub: one resend after a 503 with Retry-After, never a second
tokens         token create opens the cluster port, prints the run command and deletes ca.key; list and revoke
               manage tokens; refusals exit 1 naming them; no output or log holds a secret (A7)
three          XAPIAND_TOKEN joins two nodes; a member ignores a token; revoked, malformed, expired,
               used and another cluster's member exit nonzero naming it; a joiner waits naming the
               cluster until a member answers; a killed node is logged down within 2 s (A9)
multicast_two  two foundings on one multicast group stay two clusters (A8)
leave          node leave on the founder, the root's leader, once the root grew to three: it retires,
               holding only the retired marker, and a new node joins through another with its token
               (A10); a member's leave retires it, and a restart with the token or without exits
               naming `retired`; node remove refuses an up node, retires a killed one, and its
               restarted directory is never admitted; the last node's leave is refused `root` (A12)
founder_emptied five nodes restart with the founder's directory emptied: four serve from their state,
               it joins as node 6; the CA key is on root members alone (A10)
name_recovery  a wiped member and a wiped founder started under their old `--name` are refused (exit 78); `node remove`
               of the old record frees the name and the wiped directory joins under it (R68)
leader_changes 20 rounds each killing the root leader's host: a hot copy started at once exits
               `duplicate` within 3 s and is never admitted; the killed host is admitted again (A11;
               red, not registered: B29)
leader_restart three rounds each killing the root leader's host, which restarts from its state and
               is admitted again (A10, A11)
removed        a removed node's certificate is refused by every member (M5): the ones up at the removal, one
               down then that restarts and applies the directory, and one restarted alone from its state
saved_removed  a member's saved `removed` naming a live member is never served on (S7): a node fetching from
               it keeps that member linked; the file is rewritten without the member; a damaged file stops
               the start naming it
routing        a write at a node holding no replica of its single-shard index lands at the shard's leader and
               reads back from every node, a node joined after the create included; with the leader stopped, a write lands after 503s with Retry-After
               or 504s of a forward timed out after it was sent (D8, R-P1)
schema_deadline  an index PUT with `_schema` at the holder of a 1-shard rf-1 index, a root follower, the other two
               nodes stopped: it answers within the request budget, its save bounded by the request's deadline
restore_deadline  schema_deadline's setup, a RESTORE adding a field: the part the holder serves itself answers
               within the budget it was relayed with, its save bounded by it
restore_twice  restore_deadline with two documents adding two fields: the serving node waits twice, both waits
               within the part's one deadline
grown_schema   an index created and its schema changed on a cluster of one, then two nodes join: every node reads
               the changed schema, which moved into the root's record at the first token (R-P2b, growing from one)
ready_term     a shard leader stopped (SIGSTOP) and resumed until a node leads again: its ready point reruns, so
               auto ids stay unique and increasing across the terms (journal-durability.md, the ready point per term)
free_ports     two harness processes at once never hand out one port: free_port's reservation holds across
               processes for each one's life, and ends with it
cold_lagging   a cold start checks root voters against their own copies: a backup of a voter older
               than its last admission exits `stale` and the root never elects with it; a voter whose
               copy missed another's admission and the others start, and every voter is admitted (A10, A11)

  test_cluster_process.py XAPIAND_BINARY CASE [ROUNDS [HOGS]]

ROUNDS runs the case that many times in a row, beside HOGS busy processes, to its first failure.
"""

from __future__ import annotations

import errno
import fcntl
import http.server
import json
import mmap
import os
import random
import re
import secrets
import select
import shutil
import signal
import socket
import ssl
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import urllib.error
import urllib.request
from collections.abc import Callable
from functools import partial
from pathlib import Path
from typing import TypeVar

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))  # tests/, for spawn_user
import spawn_user

FAILURES: list[str] = []
HUNG: list[str] = []  # a live process's threads, taken when it misses a deadline (printed on failure)
LOGS: list[Path] = []  # every node log a case started, scanned for deadline lines (run_case)
SYSCALLS = {0: "read", 1: "write", 7: "poll", 23: "select", 35: "nanosleep", 202: "futex", 232: "epoll_wait",
            270: "pselect6", 271: "ppoll", 281: "epoll_pwait", 441: "epoll_pwait2"}  # x86_64 Linux


def proc_file(task: Path, name: str) -> str:
    try:
        return (task / name).read_text().strip()
    except OSError as e:
        return f"<{e.strerror}>"


def threads_of(pid: int, why: str, where: Path) -> str:
    """Each thread of a live process: on Linux its name, state, CPU ticks over 0.5 s and the syscall it blocks in,
    with the futex address, so a hang reads as a deadlock (threads parked on one futex) or a spin (ticks grow);
    on macOS every thread's stack (`sample`)."""
    tasks = Path(f"/proc/{pid}/task")

    def ticks() -> dict[str, int]:
        out: dict[str, int] = {}
        for t in tasks.iterdir():
            try:
                fields = (t / "stat").read_text().rsplit(")", 1)[1].split()
                out[t.name] = int(fields[11]) + int(fields[12])
            except (OSError, IndexError, ValueError):
                pass
        return out

    if not tasks.is_dir():
        if shutil.which("sample") is None:
            return f"pid {pid} ({why}): no /proc threads and no `sample` here"
        report = where / f"sample.{pid}.{time.monotonic_ns()}.txt"  # macOS; stdout is empty if the process ends mid-sample
        try:
            r = subprocess.run(["sample", str(pid), "1", "-file", str(report)], capture_output=True, text=True, timeout=60, check=False)
        except subprocess.TimeoutExpired:  # a loaded host: the stop goes on (kill, logs) without the stacks
            return f"pid {pid} ({why}): `sample` did not end in 60 s"
        text = report.read_text(errors="replace") if report.exists() else f"(no report: {r.stderr.strip()})"
        return f"pid {pid} ({why}): `sample`, {report}\n{text}"
    before = ticks()
    time.sleep(0.5)
    after = ticks()
    lines = [f"pid {pid} ({why}): {len(after)} threads"]
    for tid in sorted(after, key=int):
        read = partial(proc_file, tasks / tid)
        state = read("stat").rsplit(")", 1)[-1].split()[:1]
        call = read("syscall").split()
        name = SYSCALLS.get(int(call[0]), call[0]) if call and call[0].isdigit() else " ".join(call[:1])
        arg = f" {call[1]}" if name == "futex" and len(call) > 1 else ""
        lines.append(
            f"  {tid:>7} {read('comm'):<16} {''.join(state)} +{after[tid] - before.get(tid, after[tid])} ticks"
            f"  {name}{arg}  wchan {read('wchan')}"
        )
    return "\n".join(lines)


def hung(proc: Process, why: str) -> None:
    if proc.process.poll() is None:
        HUNG.append(f"{proc.name}: {threads_of(proc.process.pid, why, proc.log.parent)}")


REPORT = re.compile(r"^(WARNING: ThreadSanitizer|==\d+==ERROR: (Address|Leak|UndefinedBehavior)Sanitizer)")


SNAPSHOT = "traceback: cannot take a snapshot of callbacks"  # callstacks_snapshot's line when it does not settle


def tsan_build(binary: str) -> bool:
    """Whether `binary` is a TSan build: it calls __tsan_init."""
    with open(binary, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        return m.find(b"__tsan_init") != -1


def sanitizer_reports(text: str) -> list[str]:
    """Every sanitizer report in a log, whole: from its WARNING/ERROR line to its SUMMARY (200 lines at most)."""
    reports: list[str] = []
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if REPORT.match(line):
            end = next((j for j in range(i, min(i + 200, len(lines))) if lines[j].startswith("SUMMARY: ")), i + 199)
            reports.append("\n".join(lines[i : end + 1]))
    return reports


def check(ok: bool, what: str) -> bool:
    print(("  ok:   " if ok else "  FAIL: ") + what, flush=True)
    if not ok:
        FAILURES.append(what)
    return ok


def ephemeral_first() -> int:
    """The lowest port the kernel gives a bind to port 0 or a connect (Linux, then macOS and FreeBSD)."""
    try:
        return int(Path("/proc/sys/net/ipv4/ip_local_port_range").read_text().split()[0])
    except (OSError, ValueError, IndexError):
        pass
    try:
        r = subprocess.run(["sysctl", "-n", "net.inet.ip.portrange.first"], capture_output=True, text=True, timeout=10, check=False)
        return int(r.stdout.strip())
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return 32768


PORTS_FROM, PORTS_TO = 20000, ephemeral_first()
PORTS_HANDED: set[int] = set()
PORTS_KEPT = {18762, 18763}  # other services' fixed ports on the shared host
# One byte per port, locked by the harness process that handed it out: the host's ports are one space, so the file is
# the system temp directory's, never $TMPDIR's.
PORTS_LOCK = Path("/tmp/xapiand-test-ports.lock")
PORTS_FD: list[int] = []  # PORTS_LOCK opened, at the first reservation


def ports_lock() -> int:
    """PORTS_LOCK's descriptor, read-write: created mode 0666, so a harness of another user (root's `nobody`) locks it
    too, and opened without O_CREAT when it exists (Linux's protected_regular refuses that on another user's file)."""
    while not PORTS_FD:
        try:
            PORTS_FD.append(os.open(PORTS_LOCK, os.O_RDWR))
        except FileNotFoundError:
            try:
                fd = os.open(PORTS_LOCK, os.O_RDWR | os.O_CREAT | os.O_EXCL, 0o666)
            except FileExistsError:
                continue
            os.fchmod(fd, 0o666)  # past the umask
            PORTS_FD.append(fd)
    return PORTS_FD[0]


def reserve(port: int) -> bool:
    """Whether this process now holds `port` against every other harness process on the host: PORTS_LOCK's byte at
    offset `port`, locked until the process ends (a POSIX record lock ends with its process, however it ends)."""
    try:
        fcntl.lockf(ports_lock(), fcntl.LOCK_EX | fcntl.LOCK_NB, 1, port, os.SEEK_SET)
    except OSError as e:
        if e.errno in (errno.EACCES, errno.EAGAIN):
            return False
        raise
    return True


def free_port() -> int:
    """A port below the kernel's ephemeral range, unused now and never handed out by any harness process on the host
    while the one holding it lives: a node's own bind to port 0, or any connect, takes ports from that range only, and
    a port free while its node is down (a restart, a wiped rejoin) stays reserved to the process that runs it."""
    if PORTS_TO - PORTS_FROM < 1000:  # an ephemeral range reaching this low: the kernel's pick, as before
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            return int(s.getsockname()[1])
    while True:
        port = random.randrange(PORTS_FROM, PORTS_TO)
        if port in PORTS_HANDED or port in PORTS_KEPT:
            continue
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", port))
            except OSError:
                continue
        if not reserve(port):
            continue
        PORTS_HANDED.add(port)
        return port


# A killed node's down, by the leader's line stamp: silent for down_after (3) keepalive intervals (500 ms,
# src/cluster/membership_liveness.h), judged at the leader's next sweep (250 ms, src/cluster/membership_node.h).
# On a loaded host two of the leader's wakes run late: the one that hears the last keepalive (silence counts from
# then) and the sweep that judges it, so a check allows twice the slack SLACK measures over the same span.
DOWN_WITHIN = 3 * 0.5 + 0.25
DOWN_LATE_WAKES = 2
# A root leader change after the kill: CheckQuorum steps a leader down once fewer than a quorum of its voters answered
# within election_max (500 ms: the root's cs::Timing{50, 150, 250, 500}, src/cluster/membership_root.cc; consensus
# core.h's CheckQuorum). A follower's election timer fires at most election_max past the old leader's last heartbeat,
# a pre-vote and a vote round take an rpc_timeout (150 ms) each, and the new leader starts its liveness table at its
# next membership tick (500 ms, Membership::tick), counting silence from then. Two more wakes run late: the
# follower's election timer and that tick.
CHECK_QUORUM = 0.5
ELECTION_WITHIN = 0.5 + 2 * 0.15 + 0.5
ELECTION_LATE_WAKES = 2
# A leader's own standing is up while it leads; its first judge after it stops leading logs `up -> suspect`
# (Membership::judge, src/cluster/membership_node.cc), against an answer time from before it led.
STEPPED_DOWN = re.compile(r"^[^\d\s]* ?(\d{14}\.\d{6}) cluster: this node \(\d+\) up -> suspect$", re.MULTILINE)
# A cap on the down's wait, past CHECK_QUORUM + ELECTION_WITHIN + DOWN_WITHIN (3.55 s) and its slack: a later down
# prints its time instead of inf. The check is the bound (down_bound), never this wait.
DOWN_WAIT = 10.0
# A node's stop ends its work by its one bound from the signal (D16, src/manager.cc default_shutdown_write_bound):
# the longer of DB_TIMEOUT (30 s, src/database/pool.h) and SHUTDOWN_GRACE (5 s), and SHUTDOWN_RESERVE (5 s). A drain
# that meets a task which does not end (an index registry task under load) waits to it, then exits abandoning it.
STOP_WITHIN = max(30.0, 5.0) + 5.0
# After the bound the exit flushes the log: Logging::finish(10) waits 2 x 10 x 100 ms for the LOG thread
# (logger.cc Logging::finish, src/manager.cc's abandoned exit and src/main.cc's).
EXIT_TAIL = 2 * 10 * 0.1


class Slack:
    """The host's scheduling slack, measured while the harness runs: a thread asks for TICK-long sleeps and keeps
    each wake's lateness. The nodes' timers share the host and its niceness, so a deadline derived from a node's
    timer adds the worst lateness seen over the span it waits (docs/dev/cluster-tests.md)."""

    TICK = 0.05
    KEPT = 20000  # wakes kept, about 17 minutes of them

    def __init__(self) -> None:
        self.late: list[tuple[float, float]] = []  # (woke at, by how much past its tick), oldest first
        self.stalls: list[tuple[str, float, float]] = []  # (node, stopped at, seconds): injected, unseen here
        self.lock = threading.Lock()
        threading.Thread(target=self.run, name="slack", daemon=True).start()

    def run(self) -> None:
        while True:
            asked = time.monotonic()
            time.sleep(self.TICK)
            woke = time.monotonic()
            with self.lock:
                self.late.append((woke, max(0.0, woke - asked - self.TICK)))
                if len(self.late) > self.KEPT:
                    del self.late[: self.KEPT // 2]

    def worst(self, since: float, until: float) -> float:
        """The worst lateness of a sleep that overlaps [since, until] (time.monotonic seconds)."""
        with self.lock:
            overlapping = (late for woke, late in self.late if woke >= since and woke - late - self.TICK <= until)
            return max(overlapping, default=0.0)

    def stall(self, node: str, at: float, seconds: float) -> None:
        """Records a stall a probe injects (harness_stall.py): node `node` stopped `seconds` from `at`
        (time.monotonic), a lateness of its timers alone, which this thread's wakes do not see."""
        with self.lock:
            self.stalls.append((node, at, seconds))

    def stalled(self, node: str, since: float, until: float) -> float:
        """The seconds of node `node`'s injected stalls inside [since, until]: every timer of it ran that much late."""
        with self.lock:
            return sum(max(0.0, min(at + s, until) - max(at, since)) for n, at, s in self.stalls if n == node)


SLACK = Slack()


def stamp_of(text: str) -> float:
    """A log line's `YYYYMMDDHHMMSS.uuuuuu` stamp (local time, taken when the line is logged) as epoch seconds."""
    whole, _, fraction = text.partition(".")
    return time.mktime(time.strptime(whole, "%Y%m%d%H%M%S")) + float(f"0.{fraction or 0}")


def down_bound(
    leader: str, by_leader: bool, killed: float, down: float, stalled: float = 0.0
) -> tuple[float, int, str]:
    """A killed node's down bound from its kill, by line stamps, before slack: (seconds, late wakes, why). `leader` is
    the log, from just before the kill, of the node root_leader() named; `by_leader`, whether the down is its line;
    `down`, the down line's stamp; `stalled`, that node's injected stall over the wait (Slack.stalled). With no leader
    change before the down, DOWN_WITHIN, plus the stall: the leader's sweep runs that late. Across one (the leader
    logged its step-down before the down, or another node logged the down), the new leader takes office
    ELECTION_WITHIN after the old one stopped leading (its step-down line, which a stall already delays; else
    CHECK_QUORUM past the kill) and logs the down DOWN_WITHIN later."""
    steps = [stamp_of(m.group(1)) for m in STEPPED_DOWN.finditer(leader)]
    stepped = next((at for at in steps if at < down), None)
    if stepped is None and by_leader:
        why = f"no leader change, the leader's {stalled * 1000:.0f} ms stall" if stalled else "no leader change"
        return DOWN_WITHIN + stalled, DOWN_LATE_WAKES, why
    left = max(stepped, killed) - killed if stepped is not None else CHECK_QUORUM
    why = f"the leader's step-down line {left * 1000:.0f} ms" if stepped is not None else "CheckQuorum's window"
    return left + ELECTION_WITHIN + DOWN_WITHIN, DOWN_LATE_WAKES + ELECTION_LATE_WAKES, f"a leader change: {why}"


def down_line(vid: int) -> re.Pattern[str]:
    """Node VID's down line in a leader's log: a sweep that finds the silence past both thresholds at once (a late
    sweep, a stalled leader) logs `up -> down`, else `suspect -> down` (LivenessTable::sweep,
    src/cluster/membership_liveness.cc)."""
    return re.compile(rf"^[^\d\s]* ?(\d{{14}}\.\d{{6}}) cluster: node {vid} (?:up|suspect) -> down$", re.MULTILINE)


def logs_down(vid: int, text: str) -> bool:
    """Whether `text` holds node VID's down line (down_line)."""
    return down_line(vid).search(text) is not None


def first_down(vid: int, logs: dict[str, str]) -> tuple[float, str] | None:
    """The earliest down line (down_line) of node VID over `logs` (name: text): its stamp and the node logging it."""
    down = down_line(vid)
    found = [(stamp_of(m.group(1)), name) for name, text in logs.items() for m in [down.search(text)] if m]
    return min(found) if found else None


def check_down(vid: int, logs: dict[str, str], leader: str, killed: float, since: float) -> bool:
    """A8's down check: node VID's down, logged by any node in `logs` (each from just before the kill at `killed`,
    epoch seconds; `since`, its time.monotonic), within down_bound and its late wakes of the slack measured since."""
    found = first_down(vid, logs)
    took = found[0] - killed if found else float("inf")
    by = found[1] if found else "none"
    until = since + min(took, DOWN_WAIT)
    down = found[0] if found else float("inf")
    stalled = SLACK.stalled(leader, since, until)
    bound, wakes, why = down_bound(logs.get(leader, ""), by == leader, killed, down, stalled)
    late = wakes * SLACK.worst(since, until)
    return check(
        took <= bound + late,
        f"the root leader logs node {vid} down {took * 1000:.0f} ms after its kill, by the line's stamp ({by}; at most"
        f" {bound * 1000:.0f} ms, {why}, and {wakes} wakes of the host's measured slack, {late * 1000:.0f} ms)",
    )


# A stop that met its deadline (src/manager.cc): a drain's or the root close's report that its work did not end
# (drain_control, the cluster's root close), the index chores still running, the control loop's tasks left running, and
# every abandoned exit. A stop that exits 0 after one still left work unfinished: every case fails on them.
DEADLINE_LINE = re.compile(
    r"tasks of the index registry did not end|did not end by the stop's deadline|at the shutdown deadline"
    r"|unfinished tasks are left running|Shutdown abandoned|unfinished writes abandoned"
)
TERMED = "Signal received: term"


def deadline_lines(text: str) -> list[str]:
    """A node log's deadline lines from its first SIGTERM on."""
    at = text.find(TERMED)
    return [] if at < 0 else [line for line in text[at:].splitlines() if DEADLINE_LINE.search(line)]


def until(probe: Callable[[], bool], seconds: float, step: float = 0.05) -> bool:
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if probe():
            return True
        time.sleep(step)
    return probe()


class Process:
    def __init__(
        self,
        binary: str,
        root: Path,
        name: str,
        args: list[str],
        token: str | None = None,
        http: int | None = None,
        node_name: str | None = None,
    ) -> None:
        self.binary = binary
        self.name = name
        self.http = http or free_port()
        self.data = root / name
        self.data.mkdir(parents=True, exist_ok=True)
        self.log = root / f"{name}.log"
        LOGS.append(self.log)
        argv = [
            binary,
            "--name",
            node_name or name,
            "--port",
            str(self.http),
            "--bind-address",
            "127.0.0.1",
            "-D",
            str(self.data),
            "--log",
            "microseconds",  # each line stamped when logged, to the microsecond (stamp_of)
            *args,
            *os.environ.get("CLUSTER_PROCESS_ARGS", "").split(),  # a probe's extra flags (-vvv)
        ]
        env = {k: v for k, v in os.environ.items() if k != "XAPIAND_TOKEN"}
        if token is not None:
            env["XAPIAND_TOKEN"] = token
        with self.log.open("ab") as out:
            self.process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=out, env=env)

    def text(self) -> str:
        return self.log.read_text(errors="replace")

    def ready(self, seconds: float = 30.0) -> bool:
        def answered() -> bool:
            if self.process.poll() is not None:
                return True
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{self.http}/", timeout=2) as r:
                    return r.status == 200
            except OSError:
                return False

        if until(answered, seconds, 0.25):
            return self.process.poll() is None
        hung(self, f"no answer to GET / in {seconds:g} s")
        return False

    def exited(self, seconds: float = 30.0) -> int | None:
        try:
            return self.process.wait(seconds)
        except subprocess.TimeoutExpired:
            return None

    def stop(self) -> int | None:
        """SIGTERM, then the node's own stop bound (STOP_WITHIN), its exit's log flush (EXIT_TAIL) and the host's
        slack measured over them."""
        if self.process.poll() is None:
            asked = time.monotonic()
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(STOP_WITHIN + EXIT_TAIL)
            except subprocess.TimeoutExpired:
                late = SLACK.worst(asked, time.monotonic())
                try:
                    self.process.wait(late)
                except subprocess.TimeoutExpired:
                    bound = STOP_WITHIN + EXIT_TAIL
                    hung(self, f"still running {bound:g} s and {late:.1f} s of measured slack after SIGTERM")
                    self.process.kill()
                    self.process.wait()
                    return None
        return self.process.returncode

    def token(self, *args: str) -> subprocess.CompletedProcess[str]:
        """`xapiand token ARGS -D DATA`: its exit code, stdout and stderr."""
        return self.call("token", *args)

    def call(self, *args: str) -> subprocess.CompletedProcess[str]:
        """`xapiand ARGS -D DATA`, a call to this node's local socket."""
        env = {k: v for k, v in os.environ.items() if k != "XAPIAND_TOKEN"}
        return subprocess.run(
            [self.binary, *args, "-D", str(self.data)],
            capture_output=True,
            text=True,
            env=env,
            timeout=60,
            check=False,
        )

    def create(self, *args: str) -> str:
        r = self.token("create", *args)
        m = TOKEN.search(r.stdout)
        check(
            r.returncode == 0 and m is not None,
            f"{self.name}: token create {' '.join(args)} prints a token (exit {r.returncode}: {r.stderr.strip()})",
        )
        return m.group(0) if m else ""


def at_leader(nodes: list[Process], *args: str, seconds: float = 10.0) -> subprocess.CompletedProcess[str]:
    """`xapiand token ARGS` at whichever running node leads the root, which may move (A10)."""
    deadline = time.monotonic() + seconds
    while True:
        r: subprocess.CompletedProcess[str] | None = None
        for p in nodes:
            if p.process.poll() is not None:
                continue
            r = p.token(*args)
            if "leads the root group" not in r.stderr and "no root leader" not in r.stderr:
                return r
        if r is None or time.monotonic() >= deadline:
            return r if r is not None else subprocess.CompletedProcess(args, 1, "", "no node runs")
        time.sleep(0.2)


def revoke_at_leader(nodes: list[Process], token: str, seconds: float = 15.0) -> tuple[bool, list[str]]:
    """Revokes `token` at the root leader, resent while refused: a revoke whose commit fails while the root's leader
    changes answers 404 `no token` (src/cluster/server.cc, the DELETE route), and a resend is safe (`revoke_token`,
    src/cluster/tokens.cc, answers true for a revoked token). True once one answers 0; every answer, in order."""
    deadline = time.monotonic() + seconds
    answers: list[str] = []
    while True:
        r = at_leader(nodes, "revoke", token)
        answers.append(f"exit {r.returncode}: {(r.stderr or r.stdout).strip()}")
        if r.returncode == 0 or time.monotonic() >= deadline:
            return r.returncode == 0, answers
        time.sleep(0.5)


def create_at_leader(nodes: list[Process], *args: str) -> str:
    r = at_leader(nodes, "create", *args)
    m = TOKEN.search(r.stdout)
    check(
        r.returncode == 0 and m is not None,
        f"token create {' '.join(args)} at the root leader prints a token (exit {r.returncode}: {r.stderr.strip()})",
    )
    return m.group(0) if m else ""


TOKEN = re.compile(r"DTJT0002[0-9a-f]{160}")
CLUSTER_ID = re.compile(r"founded cluster ([0-9a-f]{32})")


SOCKSTAT_SAMPLE = """\
USER     COMMAND    PID   FD  PROTO  LOCAL ADDRESS         FOREIGN ADDRESS
nobody   xapiand    4242  5   tcp4   *:8880                *:*
nobody   xapiand    4242  6   tcp6   *:8880                *:*
nobody   xapiand    4242  7   tcp6   ::1:8881              *:*
nobody   xapiand    4242  8   tcp4   127.0.0.1:8882        *:*
nobody   xapiand    4242  9   udp4   *:58870               *:*
nobody   xapiand    4242  10  udp4   224.0.0.1:58871       *:*
nobody   xapiand    4242  11  udp6   *:58872               *:*
nobody   other      4243  5   tcp4   *:9000                *:*
?        ?          ?     ?   tcp4   *:9001                *:*
"""


def sockstat_rows(out: str, pid: int) -> list[list[str]]:
    """`sockstat` rows of `pid` (USER COMMAND PID FD PROTO LOCAL FOREIGN), the header and other processes dropped."""
    return [f for line in out.splitlines() if len(f := line.split()) >= 6 and f[2] == str(pid)]


def sockstat_ports(out: str, pid: int) -> set[int]:
    """The local ports of `pid`'s rows in `sockstat -l` output (`host:port`, the host holding colons when IPv6)."""
    return {int(f[5].rsplit(":", 1)[1]) for f in sockstat_rows(out, pid) if f[5].rsplit(":", 1)[1].isdigit()}


def check_sockstat_parse() -> None:
    """The FreeBSD branch of sockets() reads a captured `sockstat -46` listing: one pid's ports and UDP sockets."""
    lines = SOCKSTAT_SAMPLE.splitlines()
    tcp = "\n".join(line for line in lines if " tcp" in line or "USER" in line)
    udp = "\n".join(line for line in lines if " udp" in line or "USER" in line)
    ports = sockstat_ports(tcp, 4242)
    check(ports == {8880, 8881, 8882}, f"sockstat: pid 4242 listens on 8880-8882 ({ports})")
    check(sockstat_ports(tcp, 4243) == {9000}, "sockstat: another pid's port is its own")
    check(sockstat_ports(tcp, 1) == set(), "sockstat: a pid without rows listens on nothing")
    check(len(sockstat_rows(udp, 4242)) == 3, "sockstat: pid 4242 holds 3 UDP sockets")


def sockets(pid: int) -> tuple[set[int], int]:
    """The TCP ports `pid` listens on, and how many UDP sockets it holds."""
    if sys.platform.startswith("linux"):
        inodes = set()
        for fd in Path(f"/proc/{pid}/fd").iterdir():
            try:
                target = os.readlink(fd)
            except OSError:
                continue
            if target.startswith("socket:["):
                inodes.add(target[8:-1])
        listening: set[int] = set()
        udp = 0
        for table in ("tcp", "tcp6", "udp", "udp6"):
            path = Path(f"/proc/{pid}/net/{table}")
            if not path.exists():
                continue
            for line in path.read_text().splitlines()[1:]:
                fields = line.split()
                if fields[9] not in inodes:
                    continue
                if table.startswith("udp"):
                    udp += 1
                elif fields[3] == "0A":  # LISTEN
                    listening.add(int(fields[1].rsplit(":", 1)[1], 16))
        return listening, udp
    if sys.platform.startswith("freebsd"):
        # sockstat is base system; lsof is a package the FreeBSD row does not install (its PATH search fails EACCES).
        def rows(*args: str) -> str:
            return subprocess.run(["sockstat", "-46", *args], capture_output=True, text=True, check=False).stdout

        return sockstat_ports(rows("-l", "-P", "tcp"), pid), len(sockstat_rows(rows("-P", "udp"), pid))
    out = subprocess.run(
        ["lsof", "-nP", "-a", "-p", str(pid), "-i"], capture_output=True, text=True, check=False
    ).stdout
    listening = {int(m.group(1)) for m in re.finditer(r"TCP \S*:(\d+) \(LISTEN\)", out)}
    udp = sum(1 for line in out.splitlines() if " UDP " in line)
    return listening, udp


def secret_free(text: str, tokens: list[str], what: str) -> None:
    """Neither a token nor its secret (its last 64 hex digits) appears in `text`."""
    leaked = [t for t in tokens if t and (t in text or t[-64:] in text)]
    check(not leaked, f"{what} holds no token secret")


def http_status(port: int, method: str, path: str, timeout: float = 5.0) -> tuple[int, str, str]:
    """`method` `path` with no body: the status, the Retry-After header ("" for none) and the body."""
    request = urllib.request.Request(f"http://127.0.0.1:{port}{path}", method=method)
    try:
        with urllib.request.urlopen(request, timeout=timeout) as r:
            return r.status, r.headers.get("Retry-After") or "", r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get("Retry-After") or "", e.read().decode(errors="replace")


def nodes_view(port: int) -> tuple[set[str], list[str]] | None:
    """`GET /`'s `nodes`: the names it lists and those it marks leader; None without the list."""
    request = urllib.request.Request(f"http://127.0.0.1:{port}/", headers={"Accept": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=5) as r:
            nodes = json.loads(r.read()).get("nodes")
    except (OSError, ValueError):
        return None
    if not isinstance(nodes, list):
        return None
    return {str(n.get("name")) for n in nodes}, [str(n.get("name")) for n in nodes if n.get("leader")]


def root_roles(port: int) -> dict[str, str] | None:
    """`GET /`'s `nodes`: each root member's name and role (voter, learner or witness)."""
    request = urllib.request.Request(f"http://127.0.0.1:{port}/", headers={"Accept": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=5) as r:
            nodes = json.loads(r.read()).get("nodes")
    except (OSError, ValueError):
        return None
    if not isinstance(nodes, list):
        return None
    return {str(n.get("name")): str(n["root"]) for n in nodes if n.get("root")}


def root_grown(procs: list[Process], voters: int, seconds: float) -> bool:
    """Every process's root list names the same `voters` voters and no learner: each learner installed and
    was promoted. Slow while a learner's first install flight fails (consensus:4cd5f91, B45)."""

    def grown() -> bool:
        views = [root_roles(p.http) for p in procs]
        if any(v is None for v in views):
            return False
        sets = {frozenset(n for n, role in v.items() if role == "voter") for v in views if v is not None}
        learners = any(role == "learner" for v in views if v is not None for role in v.values())
        return len(sets) == 1 and len(next(iter(sets))) == voters and not learners

    return until(grown, seconds, 0.25)


def test_single(binary: str, root: Path) -> None:
    """A7: an empty directory founds a cluster of one on its HTTP port alone, and stays closed. First, with no node,
    `resent`'s rule against a local stub (check_resent), since the token loop below uses it."""
    check_sockstat_parse()
    check_resent()
    started = time.monotonic()
    node = Process(binary, root, "solo", [])
    try:
        check(node.ready(), "a server on an empty directory answers GET /")
        state = node.data / ".xapiand" / "cluster"
        check(
            (state / "node.pem").is_file() and (state / "ca.pem").is_file(),
            "it founds: its state directory holds node 1's certificate and the CA",
        )
        check(bool(CLUSTER_ID.search(node.text())), "it logs the founding, naming the cluster id")
        check(
            stat.S_IMODE(state.stat().st_mode) == 0o700,
            f"the state directory is 0700 ({oct(stat.S_IMODE(state.stat().st_mode))})",
        )
        sock = state / "control.sock"
        check(
            sock.is_socket() and stat.S_IMODE(sock.stat().st_mode) == 0o600, "the local socket is a socket of mode 0600"
        )
        while True:
            listening, udp = sockets(node.process.pid)
            check(
                listening == {node.http}, f"it listens on its HTTP port alone ({sorted(listening)}, HTTP {node.http})"
            )
            check(udp == 0, f"it holds no UDP socket, so sends no datagram ({udp})")
            if time.monotonic() - started >= 10.0:
                break
            time.sleep(min(2.5, max(0.1, 10.0 - (time.monotonic() - started))))
        check(
            (node.data / ".xapiand" / "root" / "incarnation").exists(),
            "it holds the root records as their lone voter, its cluster port closed (B35)",
        )
        view = nodes_view(node.http)
        check(view == ({"solo"}, ["solo"]), f"GET / lists the node alone, leading ({view})")
        for method, path in (
            ("GET", "/:cluster/tokens"),
            ("POST", "/:cluster/tokens"),
            ("DELETE", "/:cluster/tokens/1"),
        ):
            # A document DELETE creates the index it names (DB_CREATE_OR_OPEN): here it founds `:cluster/tokens`'
            # shards. The server answers by its request budget (8 s, cluster/deadline.h); the client waits past it,
            # and resends once on the open-deadline's 503 with Retry-After.
            status, body, note = resent(partial(http_status, node.http, method, path, timeout=12.0))
            check(
                status in (404, 405) and not TOKEN.search(body),
                f"HTTP {method} {path} from loopback is not served: 404 or 405 ({status}{note})",
            )
        r = node.token("list")
        check(
            r.returncode == 0 and r.stdout.splitlines() == ["id\tstate\texpires\tuses"],
            f"token list on a closed cluster lists none ({r.returncode}: {r.stdout!r})",
        )
        listening, udp = sockets(node.process.pid)
        check(listening == {node.http} and udp == 0, "token list opens nothing")
        h = subprocess.run([binary, "--help"], capture_output=True, text=True, check=False).stdout.lower()
        check(
            "--token" in h and not re.search(r"insecure|plaintext|no-tls|no-auth|cluster-cert", h),
            "--help offers --token and no flag that disables authentication",
        )
    finally:
        check(node.stop() == 0, "it exits 0 on SIGTERM")
    check(not (node.data / ".xapiand" / "cluster" / "control.sock").exists(), "the local socket is gone after the stop")


def test_http_port_taken(binary: str, root: Path) -> None:
    """B31: a second node on a taken HTTP port exits naming it; the first keeps the port alone."""
    first = Process(binary, root, "first", [])
    second: Process | None = None
    try:
        check(first.ready(), "the first node answers GET /")
        second = Process(binary, root, "second", [], http=first.http)
        code = second.exited(30.0)
        check(code is not None and code != 0, f"the second node exits nonzero ({code})")
        check(
            f"The HTTP port 127.0.0.1:{first.http} cannot be bound" in second.text(),
            "its log names the taken port",
        )
        names = set()
        for _ in range(20):
            view = nodes_view(first.http)
            names |= view[0] if view else {"?"}
        check(names == {"first"}, f"every GET / reaches the first node ({names})")
    finally:
        if second is not None:
            second.stop()
        check(first.stop() == 0, "the first node exits 0 on SIGTERM")


def test_tokens(binary: str, root: Path) -> None:
    """A7: token create opens the cluster port; list and revoke manage tokens; no secret leaks."""
    port = free_port()
    node = Process(binary, root, "founder", ["--cluster-port", str(port), "--no-multicast"])
    made: list[str] = []
    outputs: list[str] = []
    try:
        check(node.ready(), "the founder answers GET /")
        r = node.token("create", "--ttl", "1h", "--uses", "2")
        outputs.append(r.stderr)
        m = TOKEN.search(r.stdout)
        check(r.returncode == 0 and m is not None, f"token create prints a token ({r.returncode}: {r.stderr.strip()})")
        made.append(m.group(0) if m else "")
        check(
            f"XAPIAND_TOKEN={made[0]} xapiand --seed 127.0.0.1:{port}" in r.stdout,
            "it prints the run command seeded at this node",
        )
        check(
            re.search(r"^token 1, expires \S+Z, 2 uses$", r.stdout, re.MULTILINE) is not None,
            f"it names the token's id, expiry and uses ({r.stdout.splitlines()[:1]})",
        )
        check(until(lambda: port in sockets(node.process.pid)[0], 5.0), "the cluster port is open after it")
        key = node.data / ".xapiand" / "cluster" / "ca.key"
        check(
            until(lambda: not key.exists(), 5.0), "ca.key leaves the state directory once the root holds the CA (A10)"
        )
        made.append(node.create("--ttl", "never"))
        made.append(node.create())
        r = node.token("list")
        outputs += [r.stdout, r.stderr]
        rows = [line.split("\t") for line in r.stdout.splitlines()[1:]]
        check(
            r.returncode == 0 and [row[0] for row in rows] == ["1", "2", "3"],
            f"token list lists the three ({r.stdout!r})",
        )
        check(
            rows[0][1:] == ["live", rows[0][2], "2"] and rows[1][2] == "never" and rows[1][3] == "unlimited",
            f"with their state, expiry and uses ({rows})",
        )
        r = node.token("revoke", "1")
        outputs += [r.stdout, r.stderr]
        check(
            r.returncode == 0 and r.stdout == "token 1 revoked\n",
            f"token revoke 1 revokes it ({r.returncode}: {r.stdout!r})",
        )
        r = node.token("list")
        outputs.append(r.stdout)
        check(r.stdout.splitlines()[1].split("\t")[1] == "revoked", "token list shows it revoked")
        r = node.token("revoke", "99")
        outputs += [r.stdout, r.stderr]
        check(
            r.returncode == 1 and r.stderr == "refused: no token 99\n" and not r.stdout,
            f"revoking no token exits 1 naming it ({r.returncode}: {r.stderr!r})",
        )
        r = node.token("create", "--ttl", "5x")
        outputs += [r.stdout, r.stderr]
        check(
            r.returncode == 1 and "ttl 5x" in r.stderr and not TOKEN.search(r.stdout + r.stderr),
            f"a bad ttl exits 1 naming it ({r.stderr!r})",
        )
        r = node.token("create", "--uses", "two")
        outputs += [r.stdout, r.stderr]
        check(r.returncode == 1 and "uses two" in r.stderr, f"a bad count exits 1 naming it ({r.stderr!r})")
        check(node.stop() == 0, "the founder exits 0 on SIGTERM")
        node = Process(binary, root, "founder", ["--cluster-port", str(port), "--no-multicast"], http=node.http)
        check(node.ready(), "the founder restarts")
        check(
            until(lambda: port in sockets(node.process.pid)[0], 5.0),
            "its cluster port opens at the restart, a token once made",
        )
        r = node.token("list")
        outputs.append(r.stdout)
        check(len(r.stdout.splitlines()) == 4, "its tokens survive the restart")
    finally:
        node.stop()
        for text in outputs:
            secret_free(text, made, "token list and refusal output")
        secret_free(node.text(), made, "the founder's log")


def test_three(binary: str, root: Path) -> None:
    """A9: --token joins, waits naming the cluster, ignores the token as a member; refusals exit nonzero."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    made: list[str] = []
    try:
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster_id = m.group(1) if m else "?"
        token = one.create()
        made.append(token)

        def joiner(name: str, text: str | None, seed: int = port1) -> Process:
            return Process(
                binary,
                root,
                name,
                ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{seed}", "--no-multicast"],
                token=text,
            )

        nodes += [joiner("node2", token), joiner("node3", token)]
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins with XAPIAND_TOKEN and answers GET /")
        three = re.compile(r"cluster: directory version \d+, 3 members")
        for node in nodes:
            check(
                until(lambda node=node: bool(three.search(node.text())), 10.0),
                f"{node.name} applies a directory of three",
            )
        # B8: every node's GET / lists the directory by name, with one root leader they agree on.
        names = {"node1", "node2", "node3"}
        views: list[tuple[set[str], list[str]] | None] = []

        def agreed() -> bool:
            views[:] = [nodes_view(node.http) for node in nodes]
            leaders = {tuple(v[1]) for v in views if v is not None}
            return all(v is not None and v[0] == names and len(v[1]) == 1 for v in views) and len(leaders) == 1

        check(until(agreed, 10.0), f"each GET / lists node1-3 and the same one leader ({views})")
        check(
            re.search(rf"joined cluster {cluster_id} as node [23]\b", nodes[1].text()) is not None,
            "node2 logs its join, naming the cluster",
        )
        check(root_grown(nodes, 3, 60.0), "the root grows to three voters: every node names three, no learner")

        # A member restarted with a token ignores it, even a revoked one.
        revoked = create_at_leader(nodes)
        made.append(revoked)
        r = at_leader(nodes, "list")
        ids = [line.split("\t")[0] for line in r.stdout.splitlines()[1:]]
        check(r.returncode == 0 and len(ids) == 2, f"token list at the root leader names two tokens (exit {r.returncode}: {r.stderr.strip()}; {ids})")
        ok, answers = revoke_at_leader(nodes, ids[-1] if ids else "0")
        check(ok, f"the second token is revoked ({'; then '.join(answers)})")
        check(nodes[1].stop() == 0, "node2 stops")
        nodes[1] = Process(
            binary,
            root,
            "node2",
            ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
            token=revoked,
            http=nodes[1].http,
        )
        check(nodes[1].ready(), "node2 restarts with a revoked token: a member ignores it")
        check(until(lambda: len(three.findall(nodes[1].text())) >= 2, 10.0), "node2 is a member of three again")

        # Refusals of an empty directory: each exits nonzero naming it, never founding.
        def refused(name: str, text: str, word: str, seed: int = port1) -> None:
            p = joiner(name, text, seed)
            code = p.exited(30.0)
            if code is None:
                p.stop()
            founded = (p.data / ".xapiand" / "cluster" / "node.pem").exists()
            check(
                code not in (None, 0) and f"the token is refused: {word}" in p.text() and not founded,
                f"{name}: exits {code} naming `{word}`, never founding",
            )

        refused("revoked", revoked, "revoked")
        refused("malformed", "DTJT0002" + "zz" * 80, "malformed")
        brief = create_at_leader(nodes, "--ttl", "1s")
        made.append(brief)
        time.sleep(1.5)
        refused("expired", brief, "expired")
        once = create_at_leader(nodes, "--uses", "1")
        made.append(once)
        used = joiner("used1", once)
        check(used.ready(), "a one-use token joins one node")
        nodes.append(used)
        refused("used2", once, "used")

        # Another cluster's member, given this cluster's token: refused naming both ids.
        other = Process(binary, root, "other", ["--no-multicast"])
        check(other.ready(), "another founder runs")
        m = CLUSTER_ID.search(other.text())
        other_id = m.group(1) if m else "?"
        # Stopped at once: its start's leaves (a cluster of one has none) never hold the stop.
        asked = time.monotonic()
        code = other.stop()
        took = time.monotonic() - asked
        check(code == 0 and took < 15.0, f"it stops, exit 0 within 15 s ({code}, {took:.1f} s)")
        other = Process(
            binary, root, "other", ["--no-multicast", "--seed", f"127.0.0.1:{port1}"], token=token, http=other.http
        )
        code = other.exited(30.0)
        text = other.text()
        check(
            code not in (None, 0) and "refused: cluster" in text and cluster_id in text and other_id in text,
            f"a member of another cluster exits {code} naming both ids",
        )

        # A joiner waits with backoff naming the cluster id until a member answers, then joins.
        check(one.stop() == 0, "node1 stops")
        waiter = joiner("waiter", token)
        nodes.append(waiter)
        waiting = re.compile(rf"waiting on cluster {cluster_id}")
        check(
            until(lambda: len(waiting.findall(waiter.text())) >= 2, 15.0),
            "the joiner waits, naming the cluster id, more than once",
        )
        check(
            waiter.process.poll() is None and not (waiter.data / ".xapiand" / "cluster" / "node.pem").exists(),
            "it never founds while it waits",
        )
        one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"], http=one.http)
        nodes[0] = one
        check(one.ready(), "node1 restarts")
        check(waiter.ready(40.0), "the waiting joiner joins once node1 answers")

        # A killed node other than the root leader is logged down by the leader at its first sweep past
        # DOWN_WITHIN's silence; across a leader change, by the new leader DOWN_WITHIN after it takes office
        # (down_bound: its table counts silence from then).
        def node_of(p: Process) -> int:
            found = re.search(rf"joined cluster {cluster_id} as node (\d+)", p.text())
            return int(found.group(1)) if found else 1 if p is one else 0

        lead = root_leader(nodes)
        leader = node_of(lead) if lead is not None else 0
        check(leader != 0, f"the root leader is known (node {leader}, the one whose `token list` answers)")
        victim = next(p for p in nodes[1:3] if node_of(p) != leader)
        vid = node_of(victim)
        alive = [p for p in nodes if p is not victim and p.process.poll() is None]
        marks = [len(p.text()) for p in alive]
        killed, since = time.time(), time.monotonic()
        victim.process.kill()
        victim.process.wait()

        def logs() -> dict[str, str]:
            return {p.name: p.text()[m:] for p, m in zip(alive, marks)}

        until(lambda: first_down(vid, logs()) is not None, DOWN_WAIT, 0.05)
        check_down(vid, logs(), lead.name if lead is not None else "", killed, since)
    finally:
        for node in nodes:
            killed_here = node.process.poll() == -signal.SIGKILL
            code = node.stop()
            if not killed_here:
                check(code == 0, f"{node.name} exits 0 on SIGTERM (got {code})")
        for log in root.glob("*.log"):
            secret_free(log.read_text(errors="replace"), made, f"{log.name}")


def test_multicast_two(binary: str, root: Path) -> None:
    """A8: two foundings on one multicast group are two clusters; neither seeds from the other."""
    a = Process(binary, root, "a", ["--cluster-port", str(free_port())])
    b = Process(binary, root, "b", ["--cluster-port", str(free_port())])
    try:
        check(a.ready() and b.ready(), "two empty directories found and answer GET /")
        ids = [CLUSTER_ID.search(n.text()) for n in (a, b)]
        check(all(ids) and ids[0].group(1) != ids[1].group(1), "with two cluster ids")  # type: ignore[union-attr]
        cas = [(n.data / ".xapiand" / "cluster" / "ca.pem").read_bytes() for n in (a, b)]
        check(cas[0] != cas[1], "and two CAs")
        ta, tb = a.create(), b.create()
        check(ta != tb and ta[8:40] != tb[8:40], "their tokens name their own clusters")
        time.sleep(5.0)
        for n in (a, b):
            check(
                re.search(r"directory version \d+, [2-9] members", n.text()) is None,
                f"{n.name} never lists the other's node",
            )
    finally:
        check(a.stop() == 0 and b.stop() == 0, "both exit 0 on SIGTERM")


def test_rejoin(binary: str, root: Path) -> None:
    """A14: a joiner killed after the root commits its join comes back as the same node, the use kept.

    A kill between the root's commit and the joiner's save leaves its state directory holding the
    join key alone (saved before its request; the certificate and CA saved after the answer). The
    joiner is killed once it runs, and its directory cut back to that state: deterministic, where a
    kill timed against the commit would race the answer.
    """
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    made: list[str] = []
    try:
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster_id = m.group(1) if m else "?"
        once = one.create("--uses", "1")
        made.append(once)
        args = ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]
        two = Process(binary, root, "node2", args, token=once)
        nodes.append(two)
        check(two.ready(), "node2 joins with a one-use token")
        joined = re.compile(rf"joined cluster {cluster_id} as node (\d+)")
        first = joined.findall(two.text())
        check(first == ["2"], f"node2 joined once, as node 2 (logged {first})")
        state = two.data / ".xapiand" / "cluster"
        two.process.kill()
        two.process.wait()
        for name in ("node.pem", "ca.pem"):
            (state / name).unlink(missing_ok=True)
        check(
            (state / "node.key").exists() and not (state / "node.pem").exists(),
            "its directory holds the join key alone, as a kill after the root's commit leaves it",
        )
        two = Process(binary, root, "node2", args, token=once, http=two.http)
        nodes[1] = two
        check(two.ready(), "node2 restarts with the same one-use token and runs")
        again = joined.findall(two.text())
        check(again == ["2", "2"], f"it comes back as node 2, the id the root committed (logged {again})")
        two_members = re.compile(r"cluster: directory version \d+, 2 members")
        check(until(lambda: len(two_members.findall(two.text())) >= 2, 10.0), "node2 is a member of two again")
        check(re.search(r"directory version \d+, [3-9] members", one.text()) is None, "node1 never lists a third node")
        late = Process(
            binary,
            root,
            "node3",
            ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
            token=once,
        )
        nodes.append(late)
        code = late.exited(30.0)
        check(
            code not in (None, 0) and "the token is refused: used" in late.text(),
            f"the token's one use stays spent: a new directory exits {code} naming `used`",
        )
    finally:
        for node in nodes:
            code = node.stop()
            if node.name != "node3":
                check(code == 0, f"{node.name} exits 0 on SIGTERM (got {code})")
        for log in root.glob("*.log"):
            secret_free(log.read_text(errors="replace"), made, f"{log.name}")


def test_peers(binary: str, root: Path) -> None:
    """A10: members find each other from their state. Three nodes form from node1's seed, the root
    on all three; all stop; nodes 2 and 3 restart with `--seed` naming node1 alone, which stays
    down: they dial the peers their last directory saved, elect the root (2 of 3), admit each other
    and serve."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create()
        ports = {"node2": free_port(), "node3": free_port()}

        def start(name: str, text: str | None = None, http: int | None = None) -> Process:
            p = Process(
                binary,
                root,
                name,
                ["--cluster-port", str(ports[name]), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                token=text,
                http=http,
            )
            nodes.append(p)
            return p

        two, three = start("node2", token), start("node3", token)
        for p in (two, three):
            check(p.ready(), f"{p.name} joins")

        def peers(p: Process) -> str:
            try:
                return (p.data / ".xapiand" / "cluster" / "peers").read_text()
            except OSError:
                return ""

        check(root_grown([one, two, three], 3, 60.0), "the root grows to three voters: nodes 2 and 3 promoted")
        check(
            until(lambda: peers(two).count("\n") == 2 and peers(three).count("\n") == 2, 10.0),
            f"each saved the other two members' addresses ({peers(two)!r}, {peers(three)!r})",
        )
        check(
            str(ports["node3"]) in peers(two) and str(ports["node2"]) in peers(three),
            "naming each other's cluster port",
        )
        for p in (one, two, three):
            check(p.stop() == 0, f"{p.name} stops")
        admitted = re.compile(r"cluster: admitted node \d+")
        two = start("node2", http=two.http)
        three = start("node3", http=three.http)
        for p in (two, three):
            check(p.ready(30.0), f"{p.name} restarts with node1 down and answers GET /")
            check(until(lambda p=p: len(admitted.findall(p.text())) >= 2, 30.0), f"{p.name} is admitted again")
    finally:
        for node in nodes:
            node.stop()


PEM_KEY = re.compile(rb"-----BEGIN PRIVATE KEY-----\n[A-Za-z0-9+/=\n]+-----END PRIVATE KEY-----\n")


def root_ca_key(p: Process, timeout: float = 10.0) -> bytes:
    """The CA key a founder's root holds: its root opens at the founding (B35), which moves the key
    out of `ca.key`; read from the root's files (the node's own key in `cluster/` aside) once no
    `ca.key` is left, b"" if none shows."""
    state = p.data / ".xapiand"

    def found() -> bytes:
        if any(p.data.rglob("ca.key")):
            return b""
        for f in state.rglob("*"):
            try:
                m = None if (state / "cluster") in f.parents or not f.is_file() else PEM_KEY.search(f.read_bytes())
            except OSError:
                m = None
            if m:
                return m.group(0)
        return b""

    until(lambda: bool(found()), timeout)
    return found()


def ca_key_scan(nodes: list[Process], key: bytes) -> tuple[list[str], list[str], set[str]]:
    """The nodes whose data directory holds a `ca.key` file; the files holding the CA key's PEM
    body (its bytes) in a node that holds no root replica; the root members holding it."""
    lines = [line for line in key.splitlines() if line and not line.startswith(b"-----")]
    body = max(lines, key=len) if lines else b""  # a full base64 line: 64 bytes no other file holds
    files, strays, holders = [], [], set()
    for p in nodes:
        if any(p.data.rglob("ca.key")):
            files.append(p.name)
        member = (p.data / ".xapiand" / "root").exists()
        for f in p.data.rglob("*"):
            try:
                held = bool(body) and f.is_file() and body in f.read_bytes()
            except OSError:
                held = False
            if held and member:
                holders.add(p.name)
            elif held:
                strays.append(f"{p.name}:{f.relative_to(p.data)}")
    return files, strays, holders


def test_founder_emptied(binary: str, root: Path) -> None:
    """A10 (D151): the founder is not special. Five nodes form from node1's seed, the root on all
    five; no node keeps a `ca.key`; all stop; node1's directory is emptied; all five start with
    the one live token. Nodes 2 to 5 reopen the root from their state, elect (4 of 5), are
    admitted and serve; node1's empty directory joins through a surviving member as node 6, and a
    root write (a token) commits. The CA key's bytes are on root members alone."""
    ports = {f"node{i}": free_port() for i in range(1, 6)}
    seed1 = f"127.0.0.1:{ports['node1']}"
    nodes: list[Process] = []
    made: list[str] = []

    def start(name: str, token: str | None, seeds: list[str], http: int | None = None) -> Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"]
        for s in seeds:
            args += ["--seed", s]
        p = Process(binary, root, name, args, token=token, http=http)
        nodes.append(p)
        return p

    try:
        one = start("node1", None, [])
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster_id = m.group(1) if m else "?"
        key = root_ca_key(one)
        check(b"PRIVATE KEY" in key, "the founding put the CA key in node1's root records, its ca.key gone")
        token = one.create("--ttl", "never")
        made.append(token)
        rest = [start(f"node{i}", token, [seed1]) for i in range(2, 6)]
        for p in rest:
            check(p.ready(), f"{p.name} joins")

        check(root_grown([one, *rest], 5, 120.0), "the root grows to five voters: nodes 2 to 5 promoted")
        files, strays, holders = ca_key_scan(nodes, key)
        check(not files, f"no node keeps a ca.key file once the root holds the CA ({files})")
        check(not strays, f"only root members hold the CA key's bytes ({strays})")
        check(len(holders) == 5, f"every root member holds them ({sorted(holders)})")

        old = list(nodes)
        for p in old:
            check(p.stop() == 0, f"{p.name} stops")
        shutil.rmtree(one.data)
        nodes.clear()
        others = [f"127.0.0.1:{ports[f'node{i}']}" for i in range(2, 6)]
        rest = [start(p.name, token, [seed1], http=p.http) for p in old[1:]]
        ports["node1b"] = ports["node1"]  # the root still holds node 1 and its name: same address, new name
        one = start("node1b", token, others, http=old[0].http)
        admitted = re.compile(r"cluster: admitted node (\d+)")
        for p in rest:
            check(p.ready(30.0), f"{p.name} restarts from its state and answers GET /")
            check(
                until(lambda p=p: len(admitted.findall(p.text())) >= 2, 30.0),
                f"{p.name} is admitted again ({admitted.findall(p.text())})",
            )
        check(one.ready(60.0), "node1's emptied directory joins and answers GET /")
        joined = re.compile(rf"joined cluster {cluster_id} as node (\d+)")
        check(joined.findall(one.text()) == ["6"], f"it joined as node 6, a new node ({joined.findall(one.text())})")
        made.append(create_at_leader(nodes))
        files, strays, holders = ca_key_scan(nodes, key)
        check(
            not files and not strays and holders,
            f"the CA key is on root members alone after ({files}, {strays}, {sorted(holders)})",
        )
    finally:
        for node in nodes:
            node.stop()
        for log in root.glob("*.log"):
            secret_free(log.read_text(errors="replace"), made, f"{log.name}")


def test_name_recovery(binary: str, root: Path) -> None:
    """R68: a name stays taken while its node is not retired. A wiped member (node3), then the wiped
    founder (node1), started under their old `--name` exit 78 naming `node remove`; `node remove ID`
    at a live node retires the old record, and the wiped directory joins under the same name."""
    ports = {n: free_port() for n in ("node1", "node2", "node3")}
    nodes: list[Process] = []

    def start(name: str, token: str | None, seeds: list[str], http: int | None = None) -> Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"]
        for s in seeds:
            args += ["--seed", s]
        p = Process(binary, root, name, args, token=token, http=http)
        nodes.append(p)
        return p

    def joined_as(p: Process) -> int:
        found = re.findall(r"joined cluster [0-9a-f]{32} as node (\d+)", p.text())
        return int(found[-1]) if found else 0

    def refused(p: Process, what: str) -> None:
        code = p.exited(60.0)
        if code is None:
            p.stop()
        nodes.remove(p)
        check(code == 78, f"{what} under its own name is refused, exit 78 ({code})")
        check("xapiand node remove" in p.text(), f"{what}: the refusal names `xapiand node remove`")

    def remove(at: Process, node: int, what: str) -> None:
        r = at.call("node", "remove", str(node))
        for _ in range(60):
            if r.returncode == 0:
                break
            time.sleep(0.5)
            r = at.call("node", "remove", str(node))
        check(r.returncode == 0 and f"node {node} retired" in r.stdout + r.stderr, f"node remove {node} retires {what}: {(r.stdout + r.stderr).strip()}")

    def wipe(dead: Process, number: int) -> None:
        others = [n for n in nodes if n is not dead]
        at = {n.name: len(n.text()) for n in others}
        dead.process.kill()
        dead.process.wait()
        # One member logs the down (the one whose probe finds it), not each.
        check(
            until(lambda: any(logs_down(number, n.text()[at[n.name]:]) for n in others), 30.0),
            f"a member sees node {number} down",
        )
        shutil.rmtree(dead.data)
        nodes.remove(dead)

    seed1 = f"127.0.0.1:{ports['node1']}"
    try:
        one = start("node1", None, [])
        check(one.ready(), "node1 founds")
        token = one.create("--ttl", "never")
        two = start("node2", token, [seed1])
        three = start("node3", token, [seed1])
        check(two.ready() and three.ready(), "node2 and node3 join")
        id3 = joined_as(three)
        check(id3 > 1, f"node3 joined as a member ({id3})")
        check(root_grown([one, two, three], 3, 120.0), "the root grows to three voters before a member dies")

        wipe(three, id3)
        refused(start("node3", token, [seed1], http=three.http), "the wiped member node3")
        remove(one, id3, "the dead node3")
        back = start("node3", token, [seed1], http=three.http)
        check(back.ready(60.0), "after node remove, the wiped node3 joins under its own name")
        check(joined_as(back) not in (0, id3), f"it joined as a new node ({joined_as(back)}, not {id3})")

        check(root_grown([one, two, back], 3, 120.0), "the root grows to three voters")
        seeds = [f"127.0.0.1:{ports['node2']}"]
        wipe(one, 1)
        refused(start("node1", token, seeds, http=one.http), "the wiped founder node1")
        remove(two, 1, "the dead founder")
        founder = start("node1", token, seeds, http=one.http)
        check(founder.ready(60.0), "after node remove 1, the wiped founder joins under its own name")
        check(joined_as(founder) not in (0, 1), f"it joined as a new node ({joined_as(founder)}, not 1)")
    finally:
        for node in nodes:
            node.stop()


def root_leader(nodes: list[Process], seconds: float = 15.0) -> Process | None:
    """The running node that leads the root: the one whose `token list` answers."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        for p in nodes:
            if p.process.poll() is None and p.token("list").returncode == 0:
                return p
        time.sleep(0.1)
    return None


def test_leader_changes(binary: str, root: Path, rounds: int = 20, copies_too: bool = True) -> None:
    """A11 (M7, B15) across root leader changes: six nodes, the root on five; 20 rounds, each
    killing the root leader's host and starting at once a hot copy of the node holding no root
    replica. The new leader counts every admitted boot heard at its election, so each copy exits
    `duplicate` within 3 s of its first admission request, is never admitted and opens no group;
    the killed host restarts from its state and is admitted again."""
    names = [f"node{i}" for i in range(1, 7)]
    ports = {name: free_port() for name in names}
    seeds = [arg for name in names for arg in ("--seed", f"127.0.0.1:{ports[name]}")]
    skip = shutil.ignore_patterns("control.sock")
    nodes: dict[str, Process] = {}
    copies: list[Process] = []

    def start(name: str, token: str | None = None) -> Process:
        old = nodes.get(name)
        p = Process(
            binary,
            root,
            name,
            ["--cluster-port", str(ports[name]), "--no-multicast", *seeds],
            token=token,
            http=old.http if old else None,
        )
        nodes[name] = p
        return p

    def admitted(p: Process) -> list[str]:
        return re.findall(r"cluster: admitted node \d+ \(admission (\d+)\)", p.text())

    try:
        one = start("node1")
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create()
        for name in names[1:]:
            check(start(name, token).ready(), f"{name} joins")
        live = list(nodes.values())

        def members() -> int:
            return sum((p.data / ".xapiand" / "root").exists() for p in live)

        check(root_grown(live, 5, 120.0), "the root grows to five voters, no learner")
        check(until(lambda: members() == 5, 10.0), "five nodes hold root replicas")
        plain = [p for p in live if not (p.data / ".xapiand" / "root").exists()]
        check(len(plain) == 1, f"one node holds no root replica ({[p.name for p in plain]})")
        if not plain:
            return
        original = plain[0]
        shutil.copytree(original.data, root / "copy", ignore=skip)
        took: list[float] = []
        for r in range(rounds):
            leader = root_leader(list(nodes.values()))
            if not check(leader is not None and leader is not original, f"round {r + 1}: a root leader answers"):
                break
            assert leader is not None
            leader.process.kill()
            leader.process.wait()
            if not copies_too:
                time.sleep(2.5)  # the new leader's window for the killed boot (M7) closes
                before = len(admitted(leader))
                back = start(leader.name)
                check(
                    back.ready(30.0) and until(lambda b=back, n=before: len(admitted(b)) > n, 30.0),
                    f"round {r + 1}: {leader.name}, killed as the leader, restarts and is admitted again",
                )
                continue
            name = f"copy{r}"
            shutil.copytree(root / "copy", root / name)
            copy = Process(
                binary,
                root,
                name,
                ["--cluster-port", str(free_port()), "--no-multicast", *seeds],
                node_name=original.name,
            )
            copies.append(copy)
            began = None
            if until(lambda c=copy: "admitting" in c.text() or c.process.poll() is not None, 15.0, 0.01):
                began = time.monotonic()
            code = copy.exited(15.0)
            took.append(time.monotonic() - began if began else -1.0)
            check(
                code not in (None, 0) and "refused: duplicate" in copy.text() and 0 <= took[-1] <= 3.0,
                f"round {r + 1}: the hot copy exits {code} naming `duplicate` {took[-1]:.2f} s after it began admitting",
            )
            check(not admitted(copy), f"round {r + 1}: the copy is never admitted")
            groups = copy.data / ".xapiand" / "groups"  # the pool's empty directory; the host's open fills it
            check(not groups.exists() or not any(groups.iterdir()), f"round {r + 1}: the copy opens no group")
            check(original.process.poll() is None, f"round {r + 1}: the original runs on")
            before = len(admitted(leader))
            back = start(leader.name)
            check(
                back.ready(30.0) and until(lambda b=back, n=before: len(admitted(b)) > n, 30.0),
                f"round {r + 1}: {leader.name}, killed as the leader, restarts and is admitted again",
            )
            shutil.rmtree(copy.data, ignore_errors=True)
        if copies_too:
            print(f"  copies' exits: max {max(took, default=0):.2f} s over {len(took)} rounds", flush=True)
        check(
            len(admitted(original)) == 1 and original.process.poll() is None,
            "the original was admitted once and runs on",
        )
    finally:
        for node in [*nodes.values(), *copies]:
            node.stop()


# A hot copy's refusal (M7): a `duplicate` answer before admission is asked again for duplicate_retry (2.5 s,
# src/cluster/membership_node.h) from the first; the first needs the seed's dial and a keepalive's answer, the last
# one more answer (DUPLICATE_REACH). Two of the copy's wakes run late: its first hello and its recheck timer.
DUPLICATE_RETRY = 2.5
DUPLICATE_REACH = 0.5
ADMIT_LATE_WAKES = 2
ADMITTING = re.compile(r"^[^\d\s]* ?(\d{14}\.\d{6}) .*?cluster: node \d+ admitting at the root leader$", re.MULTILINE)
REFUSED_DUPLICATE = re.compile(r"^[^\d\s]* ?(\d{14}\.\d{6}) .*?cluster: refused: duplicate", re.MULTILINE)


def test_admission(binary: str, root: Path) -> None:
    """A11 (M7) on one root: a hot copy exits `duplicate` and is never admitted; a backup older
    than one admission exits `stale` on every restart; kills at each step, each restarted at once,
    end admitted; an original replaced while cut off exits `duplicate` once it heals (C1). The
    timing bounds are the unit cases' (cluster_membership_retry, _duplicate, _hello): this test
    orders events and never sleeps against a window."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    admitted2 = re.compile(r"cluster: admitted node 2 \(admission (\d+)\)")
    skip = shutil.ignore_patterns("control.sock")

    def args() -> list[str]:
        return ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]

    def start(name: str, token: str | None = None, http: int | None = None) -> Process:
        p = Process(binary, root, name, args(), token=token, http=http, node_name="node2" if name != "node1" else None)
        nodes.append(p)
        return p

    def admitted(p: Process, times: int = 1) -> bool:
        return until(lambda: len(admitted2.findall(p.text())) >= times or p.process.poll() is not None, 30.0) and (
            len(admitted2.findall(p.text())) >= times
        )

    def saved(p: Process) -> str:
        try:
            return (p.data / ".xapiand" / "cluster" / "admission").read_text()
        except OSError:
            return ""

    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create()
        check(until(lambda: "cluster: admitted node 1" in one.text(), 10.0), "node1 admits itself at the root")
        two = start("node2", token)
        check(two.ready() and admitted(two), "node2 joins and is admitted")

        # A hot copy beside the running original, without the journal host node2 opened once admitted.
        shutil.copytree(two.data, root / "copy", ignore=shutil.ignore_patterns("control.sock", "groups"))
        began = time.monotonic()
        copy = start("copy")
        code = copy.exited(15.0)
        ended = time.monotonic()
        check(
            code not in (None, 0) and "refused: duplicate" in copy.text(),
            f"the hot copy exits {code} naming `duplicate`",
        )
        # Its first hello goes as the seed answers; the refusal comes 2.5 s after the first `duplicate` (the `retry`
        # unit case) and the process exits at once, nothing opened. Measured by the copy's own line stamps.
        admitting, refused = ADMITTING.search(copy.text()), REFUSED_DUPLICATE.search(copy.text())
        took = stamp_of(refused.group(1)) - stamp_of(admitting.group(1)) if admitting and refused else float("inf")
        late = ADMIT_LATE_WAKES * SLACK.worst(began, ended)
        check(
            0 <= took <= DUPLICATE_RETRY + DUPLICATE_REACH + late,
            f"the hot copy is refused {took:.2f} s after it began admitting, by its line stamps (at most "
            f"{DUPLICATE_RETRY + DUPLICATE_REACH:.1f} s and {ADMIT_LATE_WAKES} wakes of the host's slack, {late:.2f} s)",
        )
        check(admitted2.search(copy.text()) is None, "the copy is never admitted")
        # It opens no group: not even the journal host, whose open would delay its first hello. The
        # pool makes the host's directory at start (its identity, for J1b's refusal); the host's open
        # is what fills it.
        groups = copy.data / ".xapiand" / "groups"
        check(not groups.exists() or not any(groups.iterdir()), "the copy opens no journal host")
        check(
            two.process.poll() is None and len(admitted2.findall(two.text())) == 1,
            "the original runs on, admitted once",
        )

        # A backup older than one admission: `stale` on every restart.
        shutil.copytree(two.data, root / "backup", ignore=skip)
        first = int(admitted2.findall(two.text())[0])
        check(two.stop() == 0, "node2 stops")
        two = start("node2", http=two.http)
        check(two.ready() and admitted(two, 2), "node2 restarts and is admitted again")
        numbers = [int(n) for n in admitted2.findall(two.text())]
        check(numbers[-1] > first, f"with a number above its last ({numbers})")
        check(two.stop() == 0, "node2 stops")
        for attempt in range(3):
            backup = start("backup")
            code = backup.exited(20.0)
            check(
                code not in (None, 0) and "refused: stale" in backup.text(),
                f"the backup's start {attempt + 1} exits {code} naming `stale`",
            )
            check(admitted2.search(backup.text()) is None, f"the backup's start {attempt + 1} is never admitted")
            backup.log.unlink()

        # Kills at each step, each restarted at once: before any answer, once the offer is saved,
        # once admitted. The last start is admitted.
        points = {
            "admitting": lambda p, before: "admitting at the root leader" in p.text(),
            "offer saved": lambda p, before: saved(p) != before,
            "admitted": lambda p, before: admitted2.search(p.text()) is not None,
        }
        for point, reached in points.items():
            before = saved(two)
            two = start("node2", http=two.http)
            check(
                until(lambda r=reached, p=two, b=before: r(p, b) or p.process.poll() is not None, 30.0, 0.005),
                f"node2 reaches `{point}`",
            )
            two.process.kill()
            two.process.wait()
        two = start("node2", http=two.http)
        check(two.ready(30.0) and admitted(two), "after kills at each step, an immediate restart is admitted")

        # C1: the original cut off (stopped), a copy started at once is admitted once the
        # original's window closes, then the cut heals: the original exits `duplicate`.
        shutil.copytree(two.data, root / "copy2", ignore=skip)
        before = len(admitted2.findall(two.text()))  # node2.log holds every node2 start's lines
        two.process.send_signal(signal.SIGSTOP)
        copy2 = start("copy2")
        check(copy2.ready(30.0) and admitted(copy2), "a copy started at once beside the cut-off original is admitted")
        two.process.send_signal(signal.SIGCONT)
        code = two.exited(15.0)
        check(
            code not in (None, 0) and "refused: duplicate" in two.text(),
            f"the original, healed, exits {code} naming `duplicate`",
        )
        check(len(admitted2.findall(two.text())) == before, "the original is never admitted again")
        check(copy2.process.poll() is None and copy2.ready(5.0), "the admitted copy runs on and answers GET /")
    finally:
        for node in nodes:
            node.process.send_signal(signal.SIGCONT)
            node.stop()


def test_leave(binary: str, root: Path) -> None:
    """A12 (M6), A10: node leave and node remove over the local socket, the founder leaving first."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    made: list[str] = []
    try:
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster_id = m.group(1) if m else "?"
        token = one.create()
        made.append(token)

        def start(name: str, seed: int, text: str | None = token, http: int | None = None) -> Process:
            args = ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{seed}", "--no-multicast"]
            return Process(binary, root, name, args, token=text, http=http)

        def node_id(p: Process) -> int:
            found = re.search(rf"joined cluster {cluster_id} as node (\d+)", p.text())
            return int(found.group(1)) if found else 0

        def cluster_port(p: Process) -> int:
            found = re.search(r"listening on TCP 127\.0\.0\.1:(\d+) \(TLS\)", p.text())
            return int(found.group(1)) if found else 0

        def members(p: Process, n: int, since: int = 0) -> bool:
            return until(lambda: re.search(rf"directory version \d+, {n} members", p.text()[since:]) is not None, 10.0)

        def retires(p: Process, name: str, nid: int) -> None:
            r = p.call("node", "leave")
            check(
                r.returncode == 0 and f"node {nid} left cluster {cluster_id}" in r.stdout,
                f"node leave on {name} exits {r.returncode}: {(r.stdout + r.stderr).strip()}",
            )
            code = p.exited(30.0)
            check(code == 0, f"{name} stops and exits 0 (got {code})")
            left = sorted(str(f.relative_to(p.data)) for f in p.data.rglob("*") if f.is_file())
            check(
                left == [".xapiand/cluster/retired"], f"{name}'s data directory holds the retired marker alone: {left}"
            )

        two = start("node2", port1)
        nodes.append(two)
        check(two.ready(), "node2 joins")
        three = start("node3", port1)
        nodes.append(three)
        check(three.ready(), "node3 joins")
        id2, id3 = node_id(two), node_id(three)
        check(id2 != 0 and id3 != 0 and id2 != id3, f"nodes 2 and 3 joined as {id2} and {id3}")
        for p in nodes:
            check(members(p, 3), f"{p.name} applies a directory of three")

        # The founder, the root's leader, leaves once the root grew to the others: its root role
        # moves off (leadership first) and the CA key stays in the root's records; it retires.
        # The leave while the root still grows is cluster_server_root_leave_early's.
        check(root_grown(nodes, 3, 60.0), "the root grows to three voters: every node promoted")
        at2, at3 = len(two.text()), len(three.text())
        retires(one, "node1", 1)
        check(members(two, 2, at2), "node2 applies a directory of two")
        check(members(three, 2, at3), "node3 applies a directory of two")
        four = start("node4", cluster_port(two))
        nodes.append(four)
        check(four.ready(), "node4 joins through node2 with the founder's token once the founder left")
        id4 = node_id(four)
        check(id4 not in (0, 1, id2, id3), f"node4 joined as a new node ({id4})")
        check(members(four, 3), "node4 applies a directory of three")

        at2 = len(two.text())
        retires(three, "node3", id3)
        check(members(two, 2, at2), "node2 applies a directory of two again")
        for text in (token, None):
            mark = len(three.text())
            again = start("node3", cluster_port(two), text, three.http)
            code = again.exited(30.0)
            if code is None:
                again.stop()
            tail = three.text()[mark:]
            check(
                code not in (None, 0) and "refused: retired" in tail and "joined cluster" not in tail,
                f"node3 restarted {'with' if text else 'without'} the token exits {code} naming `retired`",
            )

        # Two nodes left, one root voter: the node not holding it is removed.
        def holds(p: Process) -> bool:
            return (p.data / ".xapiand" / "root").is_dir()

        check(until(lambda: holds(two) != holds(four), 10.0), "one of node2 and node4 holds the root")
        keep, gone = (two, four) if holds(two) else (four, two)
        gid = node_id(gone)
        r = keep.call("node", "remove", str(gid))
        check(
            r.returncode == 1 and "refused: up" in r.stderr,
            f"node remove {gid} while it runs exits {r.returncode} naming `up` ({r.stderr.strip()})",
        )
        at = len(keep.text())
        gone.process.kill()
        gone.process.wait()
        check(
            until(lambda: logs_down(gid, keep.text()[at:]), 10.0), f"{keep.name} logs node {gid} down"
        )
        at = len(keep.text())
        r = keep.call("node", "remove", str(gid))
        check(
            r.returncode == 0 and f"node {gid} retired" in r.stdout,
            f"node remove {gid} once down exits {r.returncode}: {(r.stdout + r.stderr).strip()}",
        )
        check(members(keep, 1, at), f"{keep.name} applies a directory of one")
        r = keep.call("node", "leave")
        check(
            r.returncode == 1 and "refused: root" in r.stderr,
            f"node leave on the last node exits {r.returncode} naming the root ({r.stderr.strip()})",
        )
        mark = len(gone.text())
        again = start(gone.name, cluster_port(keep), None, gone.http)
        nodes.append(again)
        check(
            not until(lambda: "cluster: admitted node" in gone.text()[mark:], 6.0),
            f"{gone.name}'s directory, restarted, is never admitted: every member refuses its pin",
        )
        survivor = keep
    finally:
        for node in nodes:
            code = node.stop()
            if node is locals().get("survivor"):
                check(code == 0, f"{node.name} exits 0 on SIGTERM (got {code})")
        for log in root.glob("*.log"):
            secret_free(log.read_text(errors="replace"), made, f"{log.name}")


def peer_hello(node: int, cluster: bytes) -> bytes:
    """A DTHL0003 node hello (consensus types.h) from `node` of `cluster`, with the default limits."""
    limits = [7, 1 << 20, 64 << 20, 65536, 16, 2 << 20, 256, 64, 1024, 64]
    b = b"DTHL0003" + struct.pack("<QII", node, 1, 0) + cluster + secrets.token_bytes(16) + secrets.token_bytes(16)
    b += struct.pack("<QIIIII", 0, 0, 1, 9999, 1, 1)
    b += b"".join(struct.pack("<Q", v) for v in limits)
    return b


def dial_as(port: int, state: Path, node: int, cluster: bytes) -> str:
    """Dials the cluster port with the identity in `state` (ca.pem, node.pem, node.key) and sends its hello:
    `hello` when a DTHL0003 hello comes back (the peer authenticated it), else how the link ended."""
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.load_verify_locations(str(state / "ca.pem"))
    ctx.load_cert_chain(str(state / "node.pem"), str(state / "node.key"))
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=5) as raw, ctx.wrap_socket(raw) as s:
            s.settimeout(5)
            s.sendall(peer_hello(node, cluster))
            got = b""
            while len(got) < 180:
                chunk = s.recv(180 - len(got))
                if not chunk:
                    break
                got += chunk
            return "hello" if got.startswith(b"DTHL0003") and len(got) == 180 else f"closed after {len(got)} bytes"
    except (ssl.SSLError, OSError) as e:
        return f"error {type(e).__name__}: {e}"


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0x82F63B78 & -(crc & 1))
    return crc ^ 0xFFFFFFFF


def sealed(body: str) -> str:
    """A state file's text as the node seals it (identity.cc): `body`, then `crc32c` and its CRC-32C."""
    return body + f"crc32c {crc32c(body.encode()):08x}\n"


def test_removed(binary: str, root: Path) -> None:
    """M5 (security review S1): `node remove` of a down node is refused by every member, whatever added the
    peer: running members drop it (their directory held it), node4, down at the removal, refuses it once it
    applies the directory (the directory's retired list), and node4 restarted alone with no root to ask
    refuses it from its saved state before it serves. Each dial uses node5's own certificate and key."""
    ports = {f"node{i}": free_port() for i in range(1, 6)}
    seed1 = f"127.0.0.1:{ports['node1']}"
    nodes: list[Process] = []

    def start(name: str, token: str | None, http: int | None = None) -> Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"] + (["--seed", seed1] if name != "node1" else [])
        p = Process(binary, root, name, args, token=token, http=http)
        nodes.append(p)
        return p

    def members(p: Process, n: int, since: int = 0) -> bool:
        return until(lambda: re.search(rf"directory version \d+, {n} members", p.text()[since:]) is not None, 15.0)

    r = ""

    def refused(port: int) -> bool:  # node5's dial gets no hello within 3 s of the directory applied
        def dial() -> bool:
            nonlocal r
            r = dial_as(port, state5, id5, cluster)
            return r != "hello"

        return until(dial, 3.0, 0.25)

    try:
        one = start("node1", None)
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else bytes(16)
        token = one.create()
        two, three, four, five = (start(f"node{i}", token) for i in range(2, 6))
        for p in (two, three, four, five):
            check(p.ready(), f"{p.name} joins")
        check(root_grown(nodes, 5, 120.0), "the root grows to five voters")
        found = re.search(r"joined cluster [0-9a-f]{32} as node (\d+)", five.text())
        id5 = int(found.group(1)) if found else 0
        found = re.search(r"joined cluster [0-9a-f]{32} as node (\d+)", three.text())
        id3 = int(found.group(1)) if found else 0
        state5 = five.data / ".xapiand" / "cluster"
        state3 = three.data / ".xapiand" / "cluster"
        r = dial_as(ports["node2"], state5, id5, cluster)
        check(r == "hello", f"control: node5's identity gets a hello from node2 while it is a member ({r})")

        # node5 dies and node4 stops; the root keeps three of five voters and removes node5.
        # Only the root leader's liveness table logs a down, and the leader may have moved from node1 (an election
        # under load): any running node's line counts. The 15 s is a cap past CHECK_QUORUM + ELECTION_WITHIN +
        # DOWN_WITHIN (3.55 s) and its slack: this claim is who logs the down; its time is `three`'s check.
        running = (one, two, three, four)
        at = [len(p.text()) for p in running]
        five.process.kill()
        five.process.wait()
        check(
            until(lambda: any(logs_down(id5, p.text()[m:]) for p, m in zip(running, at)), 15.0),
            f"the root leader logs node {id5} down",
        )
        check(four.stop() == 0, "node4 stops on SIGTERM")
        at = [len(p.text()) for p in (one, two, three)]
        r = one.call("node", "remove", str(id5))
        for _ in range(50):
            if r.returncode == 0:
                break
            time.sleep(0.2)
            r = one.call("node", "remove", str(id5))
        check(
            r.returncode == 0 and f"node {id5} retired" in r.stdout,
            f"node remove {id5} retires it: {(r.stdout + r.stderr).strip()}",
        )
        for p, mark in zip((one, two, three), at):
            check(members(p, 4, mark), f"{p.name} applies a directory of four")
            check(
                refused(ports[p.name]), f"the removed node5 dials {p.name}, up at the removal: refused, no hello ({r})"
            )

        # node4 restarts: its saved state predates the removal; the applied directory's retired list refuses it.
        mark = len(four.text())
        four = start("node4", None, four.http)
        check(four.ready(), "node4 restarts from its state")
        check(members(four, 4, mark), "the restarted node4 applies a directory of four")
        check(
            refused(ports["node4"]),
            f"the removed node5 dials node4, down at the removal and restarted after: refused ({r})",
        )
        saved = four.data / ".xapiand" / "cluster" / "removed"
        check(
            until(lambda: saved.exists() and saved.read_text() == sealed(f"{id5}\n"), 5.0),
            f"node4's state saves the retired node {id5} ({saved.read_text() if saved.exists() else 'absent'!r})",
        )

        # node4 restarts alone: no root answers, so only its saved state can refuse node5.
        for p in (one, two, three, four):
            check(p.stop() == 0, f"{p.name} stops on SIGTERM")
        four = start("node4", None, four.http)
        # Alone it is never admitted, so its log never says "listening" (that follows admission): the socket does.
        check(
            until(lambda: ports["node4"] in sockets(four.process.pid)[0], 30.0),
            "node4 alone listens on its cluster port",
        )
        r = dial_as(ports["node4"], state3, id3, cluster)
        check(r == "hello", f"control: a member's identity (node3's) gets a hello from node4 alone ({r})")
        r = dial_as(ports["node4"], state5, id5, cluster)
        check(r != "hello", f"the removed node5 dials node4 restarted alone: refused before any directory ({r})")
    finally:
        for p in nodes:
            p.stop()


def test_saved_removed(binary: str, root: Path) -> None:
    """S7: the saved `removed` file drops only its own node's pins and is never served on. node2 restarts with a
    sealed `removed` naming the live node3 (a damaged id its seal cannot catch); node1 restarts with node2 as its only
    seed, so its first directory comes from node2, and keeps node3 linked; node2 rewrites the file without node3, a
    member. A line that is not an id, or a wrong seal, stops node2's start (EX_CONFIG) naming the file."""
    ports = {f"node{i}": free_port() for i in range(1, 4)}
    nodes: list[Process] = []

    def start(name: str, token: str | None, seeds: list[int]) -> Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"]
        for port in seeds:
            args += ["--seed", f"127.0.0.1:{port}"]
        p = Process(binary, root, name, args, token=token)
        nodes.append(p)
        return p

    def members(p: Process, n: int, since: int = 0) -> bool:
        return until(lambda: re.search(rf"directory version \d+, {n} members", p.text()[since:]) is not None, 15.0)

    r = ""

    def refused(port: int) -> bool:  # node3's dial gets no hello within 3 s
        def dial() -> bool:
            nonlocal r
            r = dial_as(port, state3, id3, cluster)
            return r != "hello"

        return until(dial, 3.0, 0.25)

    try:
        one = start("node1", None, [])
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else bytes(16)
        token = one.create()
        two, three = (start(f"node{i}", token, [ports["node1"]]) for i in (2, 3))
        for p in (two, three):
            check(p.ready(), f"{p.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root grows to three voters")
        found = re.search(r"joined cluster [0-9a-f]{32} as node (\d+)", three.text())
        id3 = int(found.group(1)) if found else 0
        state3 = three.data / ".xapiand" / "cluster"
        check(not refused(ports["node1"]), f"control: node3's identity gets a hello from node1 ({r})")

        # node2 restarts with `removed` naming node3, sealed: only a damaged id the seal cannot catch.
        check(two.stop() == 0, "node2 stops on SIGTERM")
        saved2 = two.data / ".xapiand" / "cluster" / "removed"
        saved2.write_text(sealed(f"{id3}\n"))
        mark = len(two.text())
        two = start("node2", None, [ports["node1"]])
        check(two.ready(), "node2 restarts from its state")
        check(members(two, 3, mark), "node2 applies a directory of three")
        check(
            until(lambda: saved2.read_text() == sealed(""), 5.0),
            f"node2 saves `removed` again without node3, a member ({saved2.read_text()!r})",
        )

        # node1 restarts knowing only node2: its first directory is node2's answer.
        check(one.stop() == 0, "node1 stops on SIGTERM")
        (one.data / ".xapiand" / "cluster" / "peers").unlink(missing_ok=True)
        mark = len(one.text())
        one = start("node1", None, [ports["node2"]])
        check(one.ready(), "node1 restarts with node2 as its only seed")
        check(members(one, 3, mark), "node1 applies a directory of three")
        for p in (one, two):
            check(not refused(ports[p.name]), f"{p.name} keeps node3 linked: node3's identity gets a hello ({r})")

        # A damaged `removed` stops node2's start, naming the file (as the node names it, from its data
        # directory), before it admits, binds or serves anything (R96).
        check(two.stop() == 0, "node2 stops on SIGTERM")
        named = f"{saved2.relative_to(two.data)} is damaged"
        for what, text in (
            ("a line that is not an id", sealed(f"{id3}x\n")),
            ("a wrong seal", f"{id3}\ncrc32c 00000000\n"),
        ):
            saved2.write_text(text)
            mark = len(two.text())
            two = start("node2", None, [ports["node1"]])
            code = two.exited(30.0)
            said = two.text()[mark:]
            check(
                code == 78 and named in said, f"{what} in `removed` stops node2's start (exit {code}) naming the file"
            )
            early = [w for w in ("admitting", "listening on", "Ready") if w in said]
            check(not early, f"{what}: the start stops before it admits or serves ({early})")
    finally:
        for p in nodes:
            p.stop()


def test_cold_lagging(binary: str, root: Path) -> None:
    """A10, A11 (M7, B15): root voters check each other by their own copies while the root has no
    leader. Three nodes, the root on all three. node2 stops, so its copy misses what follows; node3
    stops, its directory is backed up, and it restarts and is admitted again under a new number
    node1's and node3's copies record; node3 stops. node1 runs alone, admitted, with no root leader.
    node3's backup starts: node1's copy answers it `stale`, so it exits naming that and the root
    never elects with it (node1's `token list`, which waits for a leader, never answers). Then a
    cold start of all three: node2 and node3 first, node2's copy behind node3's admission (it
    answers `wait`, never `stale`), then node1; every voter is admitted."""
    ports = {f"node{i}": free_port() for i in range(1, 4)}
    nodes: list[Process] = []

    def start(name: str, token: str | None = None, http: int | None = None, data: str | None = None) -> Process:
        own = data or name
        args = ["--cluster-port", str(ports[own]), "--no-multicast"]
        args += [a for n in ports if n != own for a in ("--seed", f"127.0.0.1:{ports[n]}")]
        p = Process(binary, root, name, args, token=token, http=http, node_name=own)
        nodes.append(p)
        return p

    admitted = re.compile(r"cluster: admitted node \d+")
    try:
        one = start("node1")
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--ttl", "never")
        two, three = start("node2", token), start("node3", token)
        for p in (two, three):
            check(p.ready(), f"{p.name} joins")
        check(root_grown([one, two, three], 3, 60.0), "the root grows to three voters: nodes 2 and 3 promoted")
        check(two.stop() == 0, "node2 stops: its copy misses what follows")
        check(three.stop() == 0, "node3 stops")
        shutil.copytree(three.data, root / "node3b", ignore=shutil.ignore_patterns("control.sock"))
        three = start("node3", http=three.http)
        check(three.ready(30.0), "node3 restarts beside node1 alone and answers GET /")
        check(
            until(lambda: len(admitted.findall(three.text())) >= 2, 30.0),
            "node3 is admitted again: a new number, past its backup's",
        )
        check(three.stop() == 0, "node3 stops: node1 runs alone, with no root leader")

        stale = start("node3b", data="node3")
        led: list[str] = []
        deadline = time.monotonic() + 30.0
        while stale.process.poll() is None and time.monotonic() < deadline:
            r = one.token("list")  # waits up to 5 s for a root leader
            if r.returncode == 0:
                led.append(r.stdout)
        code = stale.exited(1.0)
        check(
            code not in (None, 0) and "refused: stale" in stale.text(),
            f"node3's backup exits {code} naming `stale`: node1's copy holds node3's newer number",
        )
        check(not led, f"the root never elects with the backup: node1's token list never answers ({len(led)} answered)")
        check(one.stop() == 0, "node1 stops: no node runs")

        two = start("node2", http=two.http)
        three = start("node3", http=three.http)
        time.sleep(4.0)
        check(
            two.process.poll() is None and three.process.poll() is None,
            "nodes 2 and 3 run on the cold start: node2's copy, behind node3's admission, never answers `stale`",
        )
        one = start("node1", http=one.http)
        for p in (one, two, three):
            check(p.ready(30.0), f"{p.name} is admitted on the cold start and answers GET /")
    finally:
        for node in nodes:
            node.stop()


def refused_layout(binary: str, root: Path, name: str, what: str) -> None:
    """A start on a data directory in a layout no release wrote exits 65 naming DUMP and RESTORE."""
    p = Process(binary, root, name, [])
    try:
        code = p.exited(60.0)
        check(code == 65, f"{what}: the start exits 65 ({code})")
        check("DUMP" in p.text() and "RESTORE" in p.text(), f"{what}: its log names DUMP and RESTORE")
    finally:
        p.stop()


def test_journal_layout(binary: str, root: Path) -> None:
    """T7 (shard-group-host, Migration): a data directory holding `.xapiand/journal` is refused with exit 65."""
    (root / "old" / ".xapiand" / "journal").mkdir(parents=True)
    refused_layout(binary, root, "old", "a .xapiand/journal")


def test_root_layout(binary: str, root: Path) -> None:
    """B47 (shard-group-host D2, N2): a data directory holding the root at group 1 is refused with exit 65."""
    maker = os.environ.get("CLUSTER_TEST_SERVER", "")
    if not maker:
        print("skip: CLUSTER_TEST_SERVER names no test server binary")
        sys.exit(77)
    made = subprocess.run(
        [maker, "legacy_layout", str(root / "old")], capture_output=True, text=True, timeout=120, check=False
    )
    check(made.returncode == 0, f"the legacy layout is made ({made.returncode}: {made.stderr.strip()[-200:]})")
    refused_layout(binary, root, "old", "the root at group 1")


def http_put(port: int, path: str, body: str, timeout: float = 30.0, method: str = "PUT") -> tuple[int, str, str]:
    """PUT (or `method`) `body` as JSON: the status, the Retry-After header ("" for none) and the body."""
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data=body.encode(),
        method=method,
        headers={"Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as r:
            return r.status, r.headers.get("Retry-After") or "", r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get("Retry-After") or "", e.read().decode(errors="replace")


# A group marker (src/database/shard_group.cc encode_marker): magic, version, state, role, cluster id, group,
# incarnation, member, the founders' voters, crc32c.
Marker = tuple[bytes, int, int, int, tuple[int, ...]]  # cluster, group, incarnation, member, voters


def read_marker(path: Path) -> Marker | None:
    try:
        b = path.read_bytes()
    except OSError:
        return None
    if len(b) < 52 or b[:4] != b"XGRP":
        return None
    cluster = b[7:23]
    group, incarnation, member = struct.unpack(">QQQ", b[23:47])
    n = b[47]
    voters = struct.unpack(f">{n}Q", b[48 : 48 + 8 * n])
    return cluster, group, incarnation, member, tuple(sorted(voters))


def shard_markers(nodes: list[Process], index: str) -> dict[str, dict[str, Marker]]:
    """Per shard directory of `index` on any node (`.__N`), each node's marker there."""
    out: dict[str, dict[str, Marker]] = {}
    for p in nodes:
        base = p.data / index
        for d in sorted(base.glob(".__*")) if base.is_dir() else []:
            m = read_marker(d / "group")
            if m is not None:
                out.setdefault(d.name, {})[p.name] = m
    return out


def placed_as(markers: dict[str, dict[str, Marker]], shards: int, copies: int, cluster: bytes) -> str:
    """Empty when every shard `.__1`..`.__<shards>` is one root group (no LOCAL bit, the cluster's id) founded on
    exactly `copies` nodes, each naming the same voters, which are those nodes; else what differs."""
    wanted = {f".__{k}" for k in range(1, shards + 1)}
    if set(markers) != wanted:
        return f"shards {sorted(markers)} (wanted {sorted(wanted)})"
    groups: set[int] = set()
    for shard, held in sorted(markers.items()):
        views = {(c, g, i, v) for c, g, i, _, v in held.values()}
        members = tuple(sorted(m for _, _, _, m, _ in held.values()))
        if len(held) != copies or len(views) != 1:
            return f"{shard}: {len(held)} copies, {len(views)} groups ({held})"
        c, g, _, v = next(iter(views))
        if c != cluster or g >> 63 or v != members:
            return f"{shard}: cluster {c.hex()}, group {g:016x}, voters {v}, holders {members}"
        groups.add(g)
    return "" if len(groups) == shards else f"{len(groups)} groups for {shards} shards"


def http_get(port: int, path: str, timeout: float = 30.0) -> tuple[int, str]:
    """GET as JSON: the status and the body."""
    request = urllib.request.Request(f"http://127.0.0.1:{port}{path}", headers={"Accept": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")


def group_holders(nodes: list[Process], index: str) -> dict[str, Marker]:
    """The nodes holding a group marker of single-shard `index` (in the index's directory or its `.__1`)."""
    out: dict[str, Marker] = {}
    for p in nodes:
        for d in (p.data / index, p.data / index / ".__1"):
            m = read_marker(d / "group")
            if m is not None:
                out[p.name] = m
    return out


def reads_back(p: Process, path: str) -> tuple[bool, str]:
    """Whether `p` answers GET `path` 200 with field `x` within 10 s; the last answer."""
    got = (0, "")

    def read() -> bool:
        nonlocal got
        try:
            got = http_get(p.http, path, timeout=10.0)
        except TimeoutError:
            got = (0, "timeout")
            return False
        return got[0] == 200 and '"x"' in got[1]

    ok = until(read, 10.0, 0.25)
    return ok, f"{got[0]}: {got[1][:200]}"


# A write after the shard leader's host stops lands within this many seconds of its SIGTERM (test_routing).
failover_bound = 10.0


def routed_unlanded(status: int, retry: str, body: str) -> bool:
    """Whether a routed write's answer before it lands is one its forward's retry safety gives (rpc.cc,
    Failure::http_status): refused before it was proposed, a 503 with Retry-After; sent and past its share of the
    request's deadline (`timed_out`, shard-groups.md "One request deadline"), its outcome unknown, a 504."""
    return bool(retry) if status == 503 else status == 504 and '"shard rpc: timed_out"' in body


def test_routing(binary: str, root: Path) -> None:
    """D8, R-P1: a single-shard index on 3 of 4 nodes. A write at the fourth, holding no replica, goes to the
    shard's leader (one forward) and reads back from every node; a fifth node joining after the create writes and
    reads through the root's record, not its own metadata; with the leader's host stopped, a write at the
    fourth answers 503 with Retry-After (or 504, a forward timed out after it was sent) until the group elects, then
    lands. A relayed request is never relayed again (src/server/http_relay.h), and forward_write refuses one past
    D8's bound (cluster_route_bounds)."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "4")
        for i in (2, 3, 4):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        # A 503 may come before the create (the root's record unanswered under load): sent again until it lands.
        settings = '{"_settings":{"number_of_shards":1,"number_of_replicas":2}}'
        status, body = landed(lambda: http_put(one.http, "/routed/", settings), 30.0)
        check(status in (200, 201, 204), f"PUT /routed/ answers {status} ({body[:200]})")
        held: dict[str, Marker] = {}

        def three() -> bool:
            held.update(group_holders(nodes, "routed"))
            return len(held) == 3

        check(until(three, 15.0, 0.25), f"the shard is a group on 3 nodes ({sorted(held)})")
        others = [p for p in nodes if p.name not in held]
        if len(others) != 1:
            return
        other = others[0]

        # The create returns once its founders hold their replicas; the group may still be electing, which answers
        # 503 with Retry-After (R-P1), as a client would retry. The first document's write may pass its forward's
        # share of the deadline at the new leader: a 504, its outcome unknown, which a client resends (a PUT by id).
        first: list[str] = []
        unlanded: list[str] = []  # the answers before it lands that its forward's retry safety does not give

        def first_lands() -> bool:
            status, retry, body = http_put(other.http, "/routed/doc1", '{"x": 1}')
            first.append(f"{status}{'+retry' if retry else ''}{'' if status < 300 else ' ' + body[:120]}")
            if status == 503 and retry:
                time.sleep(float(retry))
            elif status >= 300 and not routed_unlanded(status, retry, body):
                unlanded.append(first[-1])
            return status in (200, 201, 204)

        check(until(first_lands, 15.0, 0.0), f"a write at {other.name}, which holds no replica, lands ({first})")
        check(
            not unlanded,
            f"every answer before it is a 503 with Retry-After or a 504 timed_out ({first})",
        )
        status, retry, body = http_put(other.http, "/routed/doc4", '{"x": 4}')
        check(
            status in (200, 201, 204),
            f"the next write at {other.name} lands at once, the leader known ({status} {retry}: {body[:200]})",
        )
        for p in nodes:
            ok, said = reads_back(p, "/routed/doc1")
            check(ok, f"{p.name} reads doc1 back ({said})")

        # A node that joins after the create never saw its settings: the root's record names the shard count, so it
        # routes as the others do instead of resolving the default 5 shards from its own metadata.
        late = Process(
            binary,
            root,
            "node5",
            ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
            token=token,
        )
        nodes.append(late)
        check(late.ready(), "node5 joins after the create")
        status, retry, body = http_put(late.http, "/routed/doc3", '{"x": 3}')
        check(
            status in (200, 201, 204),
            f"a write at node5, which joined after the create, lands ({status} {retry}: {body[:200]})",
        )
        for path in ("/routed/doc1", "/routed/doc3"):
            ok, said = reads_back(late, path)
            check(ok, f"node5 reads {path} back ({said})")
        check(not group_holders([late], "routed"), "node5 holds no replica of the shard")
        # A routed request reads the shard map once where it is received (the route takes the resolve's shards).
        before = shard_reads(late)
        status, retry, body = http_put(late.http, "/routed/doc4", '{"x": 4}')
        after = shard_reads(late)
        check(
            status in (200, 201, 204) and before >= 0 and after - before == 1,
            f"a routed write at node5 reads the shard map once ({before} -> {after}; {status} {retry}: {body[:120]})",
        )
        for p in nodes[:-1]:
            ok, said = reads_back(p, "/routed/doc3")
            check(ok, f"{p.name} reads doc3 back ({said})")

        # The record's first voter is the preferred leader: its host stops, and the group elects another.
        voters = next(iter(held.values()))[4]
        first = next((p for p in nodes if p.name in held and held[p.name][3] == voters[0]), None)
        if first is None:
            check(False, f"the first voter {voters[0]} is a holder ({held})")
            return
        stopped = time.monotonic()
        check(first.stop() == 0, f"{first.name}, the first voter, stops on SIGTERM")
        answers: list[str] = []
        unlanded.clear()

        def lands() -> bool:
            asked = time.monotonic()
            try:
                status, retry, body = http_put(other.http, "/routed/doc2", '{"x": 2}', timeout=10.0)
            except TimeoutError:
                answers.append("timeout")
                return False
            answers.append(
                f"{status}{'+retry' if retry else ''} {time.monotonic() - asked:.2f}s{'' if status < 300 else ' ' + body[:120]}"
            )
            if status == 503 and retry:
                time.sleep(float(retry))
            elif status >= 300 and not routed_unlanded(status, retry, body):
                unlanded.append(answers[-1])
            return status in (200, 201, 204)

        # The failover bound: the stop's own teardown (its Control links end with it, which is the detection), the
        # followers' election within consensus's 2 s maximum, and a 1 s Retry-After per refused try, with margin for
        # a loaded host. No answer may take the client's 10 s: a write with no leader answers 503 at once.
        check(until(lands, failover_bound, 0.0), f"a write at {other.name} lands once the group elects ({answers})")
        took = time.monotonic() - stopped
        check(took <= failover_bound, f"it lands {took:.2f}s after the SIGTERM, within {failover_bound:.0f}s")
        check(
            not unlanded and "timeout" not in answers,
            f"every answer before it is a 503 with Retry-After or a 504 timed_out ({answers})",
        )
        for p in nodes:
            if p is not first:
                ok, said = reads_back(p, "/routed/doc2")
                check(ok, f"{p.name} reads doc2 back ({said})")
    finally:
        for p in nodes:
            p.stop()


def http_post(port: int, path: str, body: str, timeout: float = 30.0) -> tuple[int, str, str, str]:
    """POST `body` as JSON: the status, the Retry-After header ("" for none), the Location header and the body."""
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data=body.encode(),
        method="POST",
        headers={"Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as r:
            return r.status, r.headers.get("Retry-After") or "", r.headers.get("Location") or "", r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get("Retry-After") or "", "", e.read().decode(errors="replace")


def http_text(port: int, path: str, timeout: float = 30.0) -> tuple[int, str]:
    """GET as text (`/:metrics`): the status and the body."""
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", timeout=timeout) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")


def led_terms(nodes: list[Process], index: str) -> dict[str, int]:
    """Each node's highest term its log names it leading `index`'s group in (src/database/shard.cc, the ready point's
    notice at the open and at a write's new term)."""
    leads = re.compile(rf"The index \S*{re.escape(index)}\S* leads its group in term (\d+)")
    out: dict[str, int] = {}
    for p in nodes:
        terms = [int(t) for t in leads.findall(p.text())]
        if terms:
            out[p.name] = max(terms)
    return out


def test_ready_term(binary: str, root: Path) -> None:
    """The ready point per term (docs/mechanisms/journal-durability.md): a replica whose lead moves away and comes
    back, its process running throughout, runs its ready point again before it issues an id. A follower's applies do
    not raise its id counter, so without the rerun it issues ids the other leader already issued (a 409). The lead
    moves by SIGSTOP of its host (its links end after the transport's dead_after, the others elect) and SIGCONT
    after the next leader wrote; never a restart, which reopens the index and runs the ready point at the open."""
    port1 = free_port()
    args = ["--cluster-port", str(port1), "--no-multicast", "-v"]
    one = Process(binary, root, "node1", args)
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast", "-v"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        # Numeric ids (the shard's counter issues them; a UUID id never reaches it): the schema's `_id` is positive.
        # A 503 (the group not yet led) is retried until the schema is saved.
        created: list[str] = []

        def create() -> bool:
            status, retry, body = http_put(
                one.http,
                "/ids/",
                '{"_settings":{"number_of_shards":1,"number_of_replicas":2},'
                '"_schema":{"_type":"object","_id":{"_type":"positive"}}}',
            )
            created.append(f"{status}{'+retry' if retry else ''} {body[:120]}")
            if status == 503 and retry:
                time.sleep(float(retry))
            return status in (200, 201, 204)

        check(until(create, 30.0, 0.0), f"PUT /ids/ with a positive _id answers 2xx ({created})")
        check(until(lambda: len(group_holders(nodes, "ids")) == 3, 15.0, 0.25), "the shard is a group on all 3 nodes")
        by_name = {p.name: p for p in nodes}

        ids: list[int] = []
        answers: list[str] = []  # every answer, in order: a 409 is a reused id
        # Each POST carries its own marker `n`: its outcome as answered, and its document read back by value at the end.
        # A 503 with Retry-After was refused before it was proposed; a 504 `aborted` (the forward's connection ended),
        # a 504 `timed_out` (the forward passed the request's deadline: shard-groups.md, "One request deadline") and a
        # client timeout have an unknown outcome (routed-write.md, "What R knows of an aborted forward").
        issued: dict[int, int] = {}  # marker -> the id its 201 named
        refused: set[int] = set()
        unknown: set[int] = set()

        def post(targets: list[Process]) -> bool:
            for p in targets:
                n = len(answers) + 1
                try:
                    status, retry, location, body = http_post(p.http, "/ids/", f'{{"x": 1, "n": {n}}}', timeout=10.0)
                except TimeoutError:
                    answers.append(f"{p.name} n{n} timeout")
                    unknown.add(n)
                    continue
                except (urllib.error.URLError, ConnectionError) as e:
                    # A node that refuses connections has ended: an answer no case allows, checked below.
                    answers.append(f"{p.name} n{n} unreachable {e}")
                    time.sleep(0.25)
                    continue
                answers.append(
                    f"{p.name} n{n} {status}{'+retry' if retry else ''} {location if status < 300 else body[:80]}"
                )
                if status in (200, 201) and location.rsplit("/", 1)[-1].isdigit():
                    ids.append(int(location.rsplit("/", 1)[-1]))
                    issued[n] = ids[-1]
                    return True
                if status == 503 and retry:
                    refused.add(n)
                    time.sleep(float(retry))
                elif status == 504 and ('"shard rpc: aborted"' in body or '"shard rpc: timed_out"' in body):
                    unknown.add(n)
            return False

        def write(targets: list[Process], seconds: float, n: int = 3) -> bool:
            return all(until(lambda: post(targets), seconds, 0.0) for _ in range(n))

        leaders: list[tuple[str, int]] = []  # (node, term), each lead a write saw, in order

        def lead_moved(term: int) -> bool:
            terms = led_terms(nodes, "ids")
            if not terms:
                return False
            name = max(terms, key=lambda n: terms[n])
            if terms[name] <= term:
                return False
            leaders.append((name, terms[name]))
            return True

        check(write(nodes, 30.0), f"three writes land in the first term ({answers[-6:]})")
        check(until(lambda: lead_moved(0), 5.0, 0.1), "the first leader logs its ready point")
        back: tuple[str, int] | None = None
        # Each round stops the leader and writes at the others; by the third, some node leads again (two of three
        # can elect, never the stopped one). A POST whose issued id exists retries with the next one, up to
        # CONFLICT_RETRIES (10, src/database/handler.cc) times: the writes while a node is away pass that, so a
        # returning leader that skipped its ready point runs out of retries (a 409) instead of skipping ahead.
        away_writes = 15
        for rnd in range(3):
            if not leaders:
                break
            name, term = leaders[-1]
            held = by_name[name]
            held.process.send_signal(signal.SIGSTOP)
            try:
                landed = write([p for p in nodes if p is not held], 60.0, away_writes)
            finally:
                held.process.send_signal(signal.SIGCONT)
            check(landed, f"round {rnd}: {name} stopped, {away_writes} writes land ({answers[-6:]})")
            if not landed or not check(
                until(lambda t=term: lead_moved(t), 5.0, 0.1), f"round {rnd}: the lead left {name}"
            ):
                break
            now = leaders[-1]
            if any(n == now[0] for n, _ in leaders[:-1]):
                back = now
                break
            time.sleep(3.0)  # the resumed node's links come back before the next stop
        check(back is not None, f"a node leads again after another led, its process running throughout ({leaders})")
        ended = [f"{p.name} ({p.process.poll()})" for p in nodes if p.process.poll() is not None]
        check(not ended, f"every node is still running after the rounds ({ended})")
        check(
            all(n in issued or n in refused or n in unknown for n in range(1, len(answers) + 1)),
            f"every answer is a 201, a 503 with Retry-After, a 504 aborted or timed_out, or a client timeout: no id reused ({answers})",
        )
        check(
            len(ids) >= 9 and len(set(ids)) == len(ids) and ids == sorted(ids),
            f"the ids issued across {len(leaders)} terms are unique and increasing ({ids})",
        )
        # By value: the documents as stored. The lead's node reads them once it reads the last 201's document, so every
        # entry committed before it is applied there.
        reader = by_name[leaders[-1][0]] if leaders else one
        stored: dict[int, int] = {}  # id -> marker
        if ids:
            check(
                reads_back(reader, f"/ids/{ids[-1]}")[0], f"{reader.name} reads the last 201's document /ids/{ids[-1]}"
            )
        for i in range(1, (max(ids) if ids else 0) + len(unknown) + 1):
            status, body = http_get(reader.http, f"/ids/{i}", timeout=10.0)
            if status == 200:
                found = re.search(r'"n":\s*(\d+)', body)
                stored[i] = int(found.group(1)) if found else 0
        markers = list(stored.values())
        check(
            len(markers) == len(set(markers)) and 0 not in markers,
            f"no write is applied twice: each stored document holds its own marker ({stored})",
        )
        check(
            all(stored.get(i) == n for n, i in issued.items()),
            f"each 201's id holds that write's document, one id per 201 ({issued}; stored {stored})",
        )
        check(
            all(n in issued or n in unknown for n in markers),
            f"only a 201's or an unknown outcome's write is stored, never a 503's ({stored}; refused {sorted(refused)})",
        )
        # The shard map's whole drops, by reason, on every node's /:metrics (the counts are cluster_server_paths').
        for p in nodes:
            status, text = http_text(p.http, "/:metrics")
            reasons = set(
                re.findall(r'^xapiand_cluster_cache_drops_total\{[^}]*reason="(\w+)"[^}]*\} \d', text, re.MULTILINE)
            )
            check(
                status == 200 and reasons == {"floor", "paths", "back", "lead"},
                f"{p.name}'s /:metrics counts the cache's whole drops by reason ({status}, {sorted(reasons)})",
            )
    finally:
        for p in nodes:
            if p.process.poll() is None:
                p.process.send_signal(signal.SIGCONT)
        for p in nodes:
            p.stop()


def field_type(obj: object, name: str) -> str | None:
    """The `_type` of the first field named `name` in a schema read as JSON, depth first; None when it holds none."""
    if isinstance(obj, dict):
        if isinstance(obj.get(name), dict):
            return str(obj[name].get("_type"))
        for value in obj.values():
            found = field_type(value, name)
            if found is not None:
                return found
    elif isinstance(obj, list):
        for value in obj:
            found = field_type(value, name)
            if found is not None:
                return found
    return None


def shard_reads(p: Process) -> int:
    """The shard map reads `p`'s Server::shards made (`xapiand_cluster_shard_reads_total`); -1 when not exported."""
    _, text = http_text(p.http, "/:metrics")
    m = re.search(r"^xapiand_cluster_shard_reads_total(?:\{[^}]*\})? ([0-9.e+]+)$", text, re.MULTILINE)
    return int(float(m.group(1))) if m else -1


WINDOWS = 3  # schema_record's windows of writes adding no field (row 2)
STOPS = 3  # leaderless_save's stops: each a fresh chance for the holder's cache to outlive a late root change


def root_asks(nodes: list[Process]) -> int:
    """The placement RPCs every node's shard map asked the root's leader (`xapiand_cluster_root_asks_total`)."""
    total = 0
    for p in nodes:
        _, text = http_text(p.http, "/:metrics")
        m = re.search(r"^xapiand_cluster_root_asks_total(?:\{[^}]*\})? ([0-9.e+]+)$", text, re.MULTILINE)
        total += int(float(m.group(1))) if m else -(10**9)
    return total


def cache_drops(p: Process) -> dict[str, int]:
    """The shard map's whole drops at `p` by reason (`xapiand_cluster_cache_drops_total`), the nonzero ones."""
    _, text = http_text(p.http, "/:metrics")
    out: dict[str, int] = {}
    for m in re.finditer(
        r'^xapiand_cluster_cache_drops_total\{[^}]*reason="([^"]+)"[^}]*\} ([0-9.e+]+)$', text, re.MULTILINE
    ):
        if float(m.group(2)):
            out[m.group(1)] = int(float(m.group(2)))
    return out


def test_schema_record(binary: str, root: Path) -> None:
    """R-P2b (docs/design/shard-group-host/schema-record.md): an index's schema is the root's record, so a schema
    change lands at any node (none writes its own shard), every node reads the one schema, a PUT keeps the fields
    it does not name, concurrent field adds both land, a conflicting type's UPDATE loses with the single node's 400,
    and a write adding no field asks the root nothing."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast", "-v"])
    nodes = [one]
    ok = (200, 201, 204)
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast", "-v"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        def put(p: Process, body: str, seconds: float = 30.0, method: str = "PUT") -> tuple[int, list[str]]:
            """PUT (or `method`) /s/ at `p`, a 503 with Retry-After retried: the last status and every answer."""
            answers: list[str] = []
            last = [0]

            def once() -> bool:
                status, retry, text = http_put(p.http, "/s/", body, method=method)
                last[0] = status
                answers.append(f"{status}{'+retry' if retry else ''} {text[:160]}")
                if status == 503 and retry:
                    time.sleep(float(retry))
                    return False
                return True

            until(once, seconds, 0.0)
            return last[0], answers

        def post(p: Process, body: str) -> bool:
            def once() -> bool:
                status, retry, _, _ = http_post(p.http, "/s/", body, timeout=10.0)
                if status == 503 and retry:
                    time.sleep(float(retry))
                return status in ok

            return until(once, 30.0, 0.0)

        def schema_at(p: Process) -> dict | None:
            status, text = http_get(p.http, "/s/")
            if status != 200:
                return None
            try:
                return json.loads(text)
            except ValueError:
                return None

        status, answers = put(
            one,
            '{"_settings":{"number_of_shards":1,"number_of_replicas":2},"_schema":{"_type":"object","a":{"_type":"keyword"}}}',
        )
        check(status in ok, f"PUT /s/ at node1 creates the index with a schema ({answers[-3:]})")
        check(until(lambda: len(group_holders(nodes, "s")) == 3, 15.0, 0.25), "the shard is a group on all 3 nodes")
        check(post(one, '{"a": "x"}'), "a document lands")
        check(until(lambda: bool(led_terms(nodes, "s")), 10.0, 0.1), "the shard's leader logs its ready point")
        terms = led_terms(nodes, "s")
        leader = max(terms, key=lambda n: terms[n]) if terms else ""
        others = [p for p in nodes if p.name != leader]

        # Row: a schema change at each node that does not lead the shard lands (it saved in its own replica: 503).
        for p in others:
            status, answers = put(p, f'{{"_schema":{{"f_{p.name}":{{"_type":"integer"}}}}}}')
            check(
                status in ok, f"a schema PUT at {p.name}, which does not lead {leader}'s shard, lands ({answers[-3:]})"
            )
        # Every node reads the record's one schema.
        for p in nodes:
            got: list[dict | None] = [None]

            def has_all(p: Process = p, got: list[dict | None] = got) -> bool:
                o = got[0] = schema_at(p)
                return (
                    o is not None
                    and all(field_type(o, f"f_{q.name}") == "integer" for q in others)
                    and field_type(o, "a") == "keyword"
                )

            check(until(has_all, 10.0, 0.25), f"{p.name} reads every node's field from the record ({got[0]})")

        # Row 1: concurrent field adds at two nodes both land; a conflicting type for one field: exactly one lands,
        # the other answers the single node's 400.
        def race(bodies: list[tuple[Process, str]], method: str = "PUT") -> list[int]:
            out = [0] * len(bodies)

            def run(i: int) -> None:
                out[i] = put(bodies[i][0], bodies[i][1], method=method)[0]

            threads = [threading.Thread(target=run, args=(i,)) for i in range(len(bodies))]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            return out

        pair = nodes[1:] if len(nodes) == 3 else nodes
        added = race([(p, f'{{"_schema":{{"g_{p.name}":{{"_type":"integer"}}}}}}') for p in pair])
        check(all(s in ok for s in added), f"concurrent field adds at {[p.name for p in pair]} both land ({added})")

        def both_added() -> bool:
            o = schema_at(one)
            return o is not None and all(field_type(o, f"g_{p.name}") == "integer" for p in pair)

        check(until(both_added, 10.0, 0.25), "node1 reads both added fields")
        types = ["integer", "text"]
        # UPDATE merges as a document write does, so a type given first answers 400 (a PUT retypes: 204 on one node).
        raced = race([(p, f'{{"_schema":{{"c":{{"_type":"{t}"}}}}}}') for p, t in zip(pair, types)], "UPDATE")
        won = [t for s, t in zip(raced, types) if s in ok]
        check(
            sorted(raced) == [200, 400] or sorted(raced) == [201, 400] or sorted(raced) == [204, 400],
            f"a conflicting type raced at two nodes: one lands, the other answers 400 ({raced})",
        )
        for p in nodes:
            seen: list[str | None] = [None]

            def winner(p: Process = p, seen: list[str | None] = seen) -> bool:
                o = schema_at(p)
                seen[0] = field_type(o, "c") if o is not None else None
                return len(won) == 1 and seen[0] == won[0]

            check(until(winner, 10.0, 0.25), f"{p.name} reads the winner's type for c ({won}, {seen[0]})")

        # Row 2: a write adding no field asks the root nothing (each node read the record once; the cache answers).
        # A root change the load causes (a root leader moved: drops `lead` and `floor`; a path's record rewritten)
        # empties a cache, and its next write asks once: a window of three writes with no change asks nothing,
        # and one of WINDOWS shows it, where a cache that never answers asks in every window.
        for p in nodes:
            check(post(p, '{"a": "warm"}'), f"a write at {p.name} lands")
        windows: list[str] = []
        for _ in range(WINDOWS):
            time.sleep(1.5)  # past a keepalive: no path named since
            before = root_asks(nodes)
            each = [root_asks([p]) for p in nodes]
            drops = [cache_drops(p) for p in nodes]
            for p in nodes:
                check(post(p, '{"a": "same"}'), f"a write adding no field at {p.name} lands")
            after = root_asks(nodes)
            moved = {p.name: root_asks([p]) - e for p, e in zip(nodes, each) if root_asks([p]) != e}
            dropped = {p.name: cache_drops(p) for p, d in zip(nodes, drops) if cache_drops(p) != d}
            windows.append(f"{before} -> {after}; asks {moved}; drops {dropped}")
            if before >= 0 and after == before:
                break
        check(
            before >= 0 and after == before,
            f"writes adding no field ask the root nothing, in one of {WINDOWS} windows ({'; then '.join(windows)})",
        )
    finally:
        for p in nodes:
            p.stop()


def test_schema_deadline(binary: str, root: Path) -> None:
    """One request deadline (docs/mechanisms/shard-groups.md): an index PUT with `_schema` saves the schema by its
    request's deadline. 1-shard indexes at rf 1 spread over three nodes; one whose holder follows the root is picked,
    and the other two nodes (the root's leader among them) are stopped until the holder sees no leader. A schema PUT
    adding a field at that holder, which serves it from its cached record and shards, answers within the request budget
    (8 s) and the client's 10 s, not by the 30 s bound of work no request waits on."""
    leaderless_save(binary, root, "schema_deadline", "PUT", '{"_schema":{"late":{"_type":"integer"}}}', "a schema PUT")


def test_restore_deadline(binary: str, root: Path) -> None:
    """schema_deadline's setup, the last call a RESTORE adding a field. The holder relays the part to itself (in place,
    no forward deadline), so the client waits on the serving node's schema save: bounded by the budget the part was
    relayed with, not by the 30 s of work no request waits on."""
    leaderless_save(binary, root, "restore_deadline", "RESTORE", '[{"_id":"r1","late":5}]', "a RESTORE adding a field")


def test_restore_twice(binary: str, root: Path) -> None:
    """restore_deadline with a part whose serving node waits twice: two documents, each adding its own field, so the
    second save asks the root after the first one's wait. Both waits share the part's one deadline, so the client
    hears within the budget the part was relayed with, not a budget per wait."""
    leaderless_save(
        binary, root, "restore_twice", "RESTORE", '[{"_id":"r1","late":5},{"_id":"r2","later":6}]', "a RESTORE waiting twice"
    )


def leaderless_save(binary: str, root: Path, label: str, method: str, body: str, what: str) -> None:
    """At the holder of a 1-shard rf-1 index, a root follower, the other nodes stopped until it sees no root leader:
    `method` `body`, which saves a new field in the schema, answers within the request budget and the client's 10 s."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast", "-v"])
    nodes = [one]
    stopped: list[Process] = []
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast", "-v"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        def put(p: Process, index: str, body: str) -> tuple[int, str]:
            return landed(lambda: http_put(p.http, f"/{index}/", body, timeout=10.0))

        holders: dict[str, str] = {}
        for n in range(3):
            index = f"d{n}"
            status, text = put(
                one,
                index,
                '{"_settings":{"number_of_shards":1,"number_of_replicas":0},'
                '"_schema":{"_type":"object","a":{"_type":"keyword"}}}',
            )
            check(200 <= status < 300, f"PUT /{index}/ creates the index at rf 1 ({status} {text[:160]})")
            held: dict[str, Marker] = {}

            def placed(index: str = index, held: dict[str, Marker] = held) -> bool:
                held.update(group_holders(nodes, index))
                return len(held) == 1

            if check(until(placed, 15.0, 0.25), f"{index} is a group on one node ({sorted(held)})"):
                holders[index] = next(iter(held))
        leader = root_leader(nodes)
        check(leader is not None, "the root has a leader")
        picked = next(((i, h) for i, h in holders.items() if leader is None or h != leader.name), None)
        if not check(
            picked is not None, f"an index's holder follows the root ({holders}, leader {leader and leader.name})"
        ):
            return
        index, name = picked
        holder = next(p for p in nodes if p.name == name)
        status, text = put(holder, index, '{"_schema":{"w":{"_type":"integer"}}}')
        check(200 <= status < 300, f"a schema PUT at {name}, {index}'s holder, lands ({status} {text[:160]})")
        # The method reaches the save only through the holder's cached record: with no root leader, a miss answers
        # 503 before it (pass_gates). A root change the holder hears after the warm (the keepalive naming the schema
        # change, a leader moved) empties the cache, so it is checked once the others stop, at most STOPS stops.
        probe: list[str] = [""]

        def cached() -> bool:
            # A PUT with no schema places and reads the record; once the cache keeps both it asks the root nothing.
            before = root_asks([holder])
            status, _, text = http_put(holder.http, f"/{index}/", "{}", timeout=10.0)
            asked = root_asks([holder]) - before
            probe[0] = f"{status}, {asked} asks: {text[:120]}"
            return 200 <= status < 300 and asked == 0

        view: list[object] = [None]

        def leaderless() -> bool:
            view[0] = nodes_view(holder.http)
            return isinstance(view[0], tuple) and not view[0][1]

        stopped = [p for p in nodes if p is not holder]
        stops: list[str] = []
        held = False
        status, text, took = 0, "", 0.0
        for _ in range(STOPS):
            check(until(cached, 20.0, 0.25), f"a PUT with no schema at {name} lands from its cache ({probe[0]})")
            for p in stopped:
                p.process.send_signal(signal.SIGSTOP)
            # Until the holder knows the root has no leader: then the save asks again until its deadline (an ask to
            # a silent leader ends at its 2 s, never asked twice).
            check(until(leaderless, 20.0, 0.25), f"{name} sees no root leader ({view[0]})")
            held = cached()
            drops = cache_drops(holder)
            stops.append(f"{probe[0][:60]}; whole drops {drops}")  # names what emptied the cache
            if held:
                start = time.monotonic()
                try:
                    status, _, text = http_put(holder.http, f"/{index}/", body, timeout=40.0, method=method)
                except OSError as e:
                    status, text = 0, str(e)
                took = time.monotonic() - start
                print(f"{label}: {status} after {took * 1000:.0f} ms: {text[:300]}", flush=True)
                # A whole drop during the call emptied the cache before the save: an unheld stop, so take another.
                held = cache_drops(holder) == drops
                if not held:
                    stops.append(f"dropped during the {method} ({status}): whole drops {cache_drops(holder)}")
            if held:
                break
            for p in stopped:
                p.process.send_signal(signal.SIGCONT)
            root_leader(nodes)
        if not check(
            held,
            f"{name}'s cache keeps {index}'s record with no root leader through the {method}, in one of {STOPS} stops"
            f" ({stops})",
        ):
            return
        check(
            took > 4.0, f"the {method} reached the schema save, which waits for the root ({status} after {took:.1f} s)"
        )
        check(
            took < 10.0,
            f"{what} whose save finds no root leader answers within the request budget ({status} after "
            f"{took:.1f} s: {text[:160]})",
        )
    finally:
        for p in stopped:
            p.process.send_signal(signal.SIGCONT)
        for p in nodes:
            p.stop()


def test_grown_schema(binary: str, root: Path) -> None:
    """Growing from one (docs/design/shard-group-host/schema-record.md): a cluster of one keeps an index's schema in
    its shards' metadata; its first token moves it into the root's record, so nodes that join read the changed
    schema, and a field one of them adds lands beside it."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast", "-v"])
    nodes = [one]
    ok = (200, 201, 204)

    def put(p: Process, path: str, body: str, seconds: float = 30.0) -> tuple[int, list[str]]:
        """PUT at `p`, a 503 with Retry-After retried: the last status and every answer."""
        answers: list[str] = []
        last = [0]

        def once() -> bool:
            status, retry, text = http_put(p.http, path, body)
            last[0] = status
            answers.append(f"{status}{'+retry' if retry else ''} {text[:160]}")
            if status == 503 and retry:
                time.sleep(float(retry))
                return False
            return True

        until(once, seconds, 0.0)
        return last[0], answers

    def schema_at(p: Process) -> dict | None:
        status, text = http_get(p.http, "/g/")
        if status != 200:
            return None
        try:
            return json.loads(text)
        except ValueError:
            return None

    def reads(p: Process, fields: dict[str, str], seconds: float) -> tuple[bool, dict | None]:
        got: list[dict | None] = [None]

        def has() -> bool:
            o = got[0] = schema_at(p)
            return o is not None and all(field_type(o, f) == t for f, t in fields.items())

        return until(has, seconds, 0.25), got[0]

    try:
        check(one.ready(), "node1 founds and answers GET /")
        status, answers = put(
            one, "/g/", '{"_settings":{"number_of_shards":1},"_schema":{"_type":"object","a":{"_type":"keyword"}}}'
        )
        check(status in ok, f"PUT /g/ on a cluster of one creates the index with a schema ({answers[-3:]})")
        status, answers = put(one, "/g/", '{"_schema":{"b":{"_type":"integer"}}}')
        check(status in ok, f"a schema change on the cluster of one lands ({answers[-3:]})")
        status, answers = put(one, "/g/doc1", '{"a":"x","b":1}')
        check(status in ok, f"a document lands ({answers[-3:]})")
        changed = {"a": "keyword", "b": "integer"}
        seen, got = reads(one, changed, 10.0)
        check(seen, f"node1 reads the changed schema before it grows ({got})")

        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast", "-v"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        # The row: every node reads the schema changed on the cluster of one.
        for p in nodes:
            seen, got = reads(p, changed, 15.0)
            check(seen, f"{p.name} reads the schema changed before the cluster grew ({got})")

        # A field added at a joined node lands in the record beside the moved ones.
        status, answers = put(nodes[1], "/g/", '{"_schema":{"c":{"_type":"integer"}}}')
        check(status in ok, f"a schema change at node2 lands ({answers[-3:]})")
        for p in nodes:
            seen, got = reads(p, {**changed, "c": "integer"}, 15.0)
            check(seen, f"{p.name} reads the moved fields and node2's ({got})")
    finally:
        for p in nodes:
            p.stop()


def measure_schema_commit(binary: str, root: Path, rounds: int = 40) -> None:
    """A measurement, not a test (R-P2b row 2's): document writes at each of 3 nodes to a 1-shard index at rf 3, each
    adding a new field (one root replace of the record's attributes) or adding none, timed one at a time; prints each
    node's median and p90 in ms and the root asks each kind made."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")
        settings = '{"_settings":{"number_of_shards":1,"number_of_replicas":2},"_schema":{"a":{"_type":"keyword"}}}'
        check(until(lambda: http_put(one.http, "/m/", settings)[0] in (200, 201, 204), 30.0, 0.5), "PUT /m/ lands")

        def timed(p: Process, body: str) -> float | None:
            start = time.perf_counter()
            status = http_post(p.http, "/m/", body, timeout=10.0)[0]
            took = time.perf_counter() - start
            return took * 1000 if status in (200, 201, 204) else None

        for p in nodes:
            check(until(lambda p=p: timed(p, '{"a": "warm"}') is not None, 30.0, 0.5), f"a write at {p.name} lands")
        time.sleep(1.5)
        for p in nodes:
            for kind in ("adds a field", "adds none"):
                before = root_asks(nodes)
                took: list[float] = []
                failed = 0
                for i in range(rounds):
                    body = f'{{"a": "x", "{p.name}_{i}": {i}}}' if kind == "adds a field" else '{"a": "y"}'
                    ms = timed(p, body)
                    if ms is None:
                        failed += 1
                    else:
                        took.append(ms)
                asks = root_asks(nodes) - before
                took.sort()
                median = took[len(took) // 2] if took else float("nan")
                p90 = took[int(len(took) * 0.9)] if took else float("nan")
                print(
                    f"MEASURE {p.name} {kind}: n={len(took)} failed={failed} median={median:.2f}ms p90={p90:.2f}ms "
                    f"root_asks={asks}",
                    flush=True,
                )
                check(failed == 0, f"every write at {p.name} that {kind} lands")
    finally:
        for p in nodes:
            p.stop()


def landed(call: Callable[[], tuple[int, str, str]], seconds: float = 15.0) -> tuple[int, str]:
    """Calls `call` (status, Retry-After, body) until it answers 2xx, sleeping each 503's Retry-After (a group still
    electing, R-P1); the last status and body."""
    got = (0, "")

    def done() -> bool:
        nonlocal got
        status, retry, body = call()
        got = (status, body)
        if status == 503 and retry:
            time.sleep(float(retry))
        return 200 <= status < 300

    until(done, seconds, 0.0)
    return got


B = TypeVar("B")


def resent(call: Callable[[], tuple[int, str, B]]) -> tuple[int, B, str]:
    """Calls `call` (status, Retry-After, body) once, and once more after sleeping a 503's Retry-After (an index still
    opening at its request's deadline, a group still electing: R-P1). The last status and body, and the resend for
    the check's message ("" for none). A 503 without Retry-After, or a second 503, is the answer the check fails."""
    status, retry, body = call()
    if status != 503 or not retry:
        return status, body, ""
    time.sleep(float(retry))
    status, _, body = call()
    return status, body, f", resent once after a 503 with Retry-After {retry}"


def check_resent() -> None:
    """`resent` against a local stub, no node: a 503 with Retry-After then 200 lands with one resend, after the
    Retry-After; two 503s answer the second, sent twice; a 503 without Retry-After answers at once, sent once."""
    scripts: dict[str, list[tuple[int, str]]] = {
        "/ok/": [(200, "")],
        "/once/": [(503, "1"), (200, "")],
        "/twice/": [(503, "1"), (503, "1"), (200, "")],
        "/bare/": [(503, ""), (200, "")],
    }
    sent = dict.fromkeys(scripts, 0)

    class Stub(http.server.BaseHTTPRequestHandler):
        def do_PUT(self) -> None:
            self.rfile.read(int(self.headers.get("Content-Length") or 0))
            status, retry = scripts[self.path][min(sent[self.path], len(scripts[self.path]) - 1)]
            sent[self.path] += 1
            self.send_response(status)
            if retry:
                self.send_header("Retry-After", retry)
            self.send_header("Content-Length", "0")
            self.end_headers()

        def log_message(self, *_: object) -> None:
            pass

    stub = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Stub)
    threading.Thread(target=stub.serve_forever, name="stub", daemon=True).start()
    port = stub.server_address[1]
    try:
        for path, status_wanted, sends, slept in (
            ("/ok/", 200, 1, False),
            ("/once/", 200, 2, True),
            ("/twice/", 503, 2, True),
            ("/bare/", 503, 1, False),
        ):
            began = time.monotonic()
            status, _, note = resent(partial(http_put, port, path, "{}"))
            took = time.monotonic() - began
            check(
                status == status_wanted and sent[path] == sends and (took >= 1.0) == slept and bool(note) == (sends == 2),
                f"{path}: {status} after {sent[path]} send(s) in {took:.2f} s{note} (wanted {status_wanted}, {sends})",
            )
    finally:
        stub.shutdown()
        stub.server_close()


def reads_value(p: Process, path: str, field: str, value: object, seconds: float = 10.0) -> tuple[bool, str]:
    """Whether `p` answers GET `path` 200 with `field` equal to `value` within `seconds`; the last answer."""
    got = (0, "")

    def read() -> bool:
        nonlocal got
        try:
            got = http_get(p.http, path, timeout=10.0)
        except TimeoutError:
            got = (0, "timeout")
            return False
        if got[0] != 200:
            return False
        try:
            return json.loads(got[1]).get(field) == value
        except ValueError:
            return False

    ok = until(read, seconds, 0.25)
    return ok, f"{got[0]}: {got[1][:160]}"


def post_location(port: int, path: str, body: str, out: list[str]) -> tuple[int, str, str]:
    """POSTs as http_post, keeping the Location in `out[0]`: the status, the Retry-After and the body (for landed)."""
    status, retry, location, answer = http_post(port, path, body)
    out[:] = [location]
    return status, retry, answer


def multishard_index(nodes: list[Process], cluster: bytes, index: str, settings: str | None, copies: int) -> None:
    """test_multishard's rows for one index: created at node1 (by its first write when `settings` is None)."""
    first = nodes[0]
    if settings is None:
        status, body = landed(partial(http_put, first.http, f"/{index}/d0", '{"x": 0}'))
    else:
        status, body = landed(partial(http_put, first.http, f"/{index}/", f'{{"_settings":{settings}}}'))
    if not check(200 <= status < 300, f"{index}: the create at node1 lands ({status} {body[:200]})"):
        return
    markers: dict[str, dict[str, Marker]] = {}

    def placed() -> bool:
        markers.clear()
        markers.update(shard_markers(nodes, index))
        return placed_as(markers, 5, copies, cluster) == ""

    check(
        until(placed, 15.0, 0.25),
        f"{index}: 5 shards, each a root group on {copies} node(s): {placed_as(markers, 5, copies, cluster)}",
    )
    lacks = {p.name: sorted(shard for shard, held in markers.items() if p.name not in held) for p in nodes}
    check(any(lacks.values()), f"{index}: a node holds no replica of some shard ({lacks})")

    # Writes by id from every node: 30 keyword ids fill the 5 shards (a shard missing one has odds 5e-3).
    docs = 30
    for k in range(docs):
        p = nodes[k % 3]
        status, body = landed(partial(http_put, p.http, f"/{index}/d{k}", f'{{"x": {k}}}'))
        if not check(200 <= status < 300, f"{index}: PUT d{k} at {p.name} lands ({status} {body[:200]})"):
            return
    posted: list[tuple[str, int]] = []
    for i, p in enumerate(nodes):
        location: list[str] = [""]
        status, body = landed(partial(post_location, p.http, f"/{index}/", f'{{"x": {100 + i}}}', location))
        check(
            status == 201 and bool(location[0]),
            f"{index}: POST at {p.name} answers 201 with a Location ({status} {location[0]} {body[:200]})",
        )
        if location[0]:
            posted.append((location[0], 100 + i))
    status, body = landed(partial(http_put, nodes[2].http, f"/{index}/d1", '{"y": 1}', method="UPDATE"))
    check(200 <= status < 300, f"{index}: UPDATE d1 at node3 lands ({status} {body[:200]})")
    status, body = landed(partial(http_put, nodes[1].http, f"/{index}/d2", "", method="DELETE"))
    check(200 <= status < 300, f"{index}: DELETE d2 at node2 lands ({status} {body[:200]})")
    restored = [{"_id": f"r{k}", "x": 200 + k} for k in range(10)] + [{"x": 300}, {"x": 301}]
    # Sent once: a retried RESTORE would write its new documents again.
    status, _, body = http_put(first.http, f"/{index}/", json.dumps(restored), method="RESTORE")
    answer = json.loads(body) if status == 200 else {}
    items = answer.get("items") if isinstance(answer, dict) else None
    check(
        status == 200
        and isinstance(items, list)
        and len(items) == len(restored)
        and answer.get("total") == len(restored),
        f"{index}: RESTORE of {len(restored)} at node1 answers 200 with an item each ({status} {body[:300]})",
    )

    for p in nodes:
        misses = []
        wanted = [(f"/{index}/d{k}", k) for k in range(docs) if k != 2]
        wanted += posted + [(f"/{index}/r{k}", 200 + k) for k in range(10)]
        for path, x in wanted:
            ok, said = reads_value(p, path, "x", x)
            if not ok:
                misses.append(f"{path} {said}")
        check(not misses, f"{index}: {p.name} reads every document back by id ({len(misses)} missed: {misses[:3]})")
        ok, said = reads_value(p, f"/{index}/d1", "y", 1)
        check(ok, f"{index}: {p.name} reads d1's update ({said})")
        # A GET is a prefix read (docs/design/cluster-release.md D4) at the hinted leader when up, else at the first
        # replica up: a follower answers d2 until it applies the delete, so the 404 is awaited as every read above.
        seen: list[str] = []

        def gone(p: Process = p, seen: list[str] = seen) -> bool:
            try:
                status, body = http_get(p.http, f"/{index}/d2", timeout=10.0)
            except TimeoutError:
                status, body = 0, "timeout"
            seen.append(f"{status} {body[:60]}" if status != 404 else "404")
            return status == 404

        check(until(gone, 10.0, 0.25), f"{index}: {p.name} answers d2 404 after its delete ({len(seen)} reads: {seen[:2]} .. {seen[-1:]})")


def test_multishard(binary: str, root: Path) -> None:
    """R-P1 (B38 steps 2-3): a 5-shard index on 3 nodes, every node lacking some shard. Each node writes documents
    by id (PUT), new ones (POST), an update, a delete and a RESTORE batch, each going to its document's shard's
    leader; every node reads every document back by id. Two placements: the implicit default (5 shards, one copy
    each) and 5 shards at 1 replica. A search's count needs the fan-out (B38 step 6), not routing."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else b""
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")
        multishard_index(nodes, cluster, "ms_default", None, 1)
        multishard_index(nodes, cluster, "ms_copies", '{"number_of_shards":5,"number_of_replicas":1}', 2)
    finally:
        for p in nodes:
            p.stop()


ADMITTED = re.compile(r"cluster: admitted node \d+ \(admission (\d+)\)")


def leader_away(binary: str, root: Path, paused: bool) -> None:
    """Reachability (routed-write.md): the root leader, holding a shard of a 5-shard index at one copy, goes away and
    comes back: killed and restarted, or `paused` (SIGSTOP, then SIGCONT: its links drop while it runs on, no restart).
    The bystander, which neither leads the root after nor routes to it, marked it gone (its keepalive missed); the
    probe heals the mark, so every node counts every document within the bound, and a DELETE at the bystander drops
    the index (it asks every holder first)."""
    names = ["node1", "node2", "node3"]
    ports = {name: free_port() for name in names}
    seeds = [arg for name in names for arg in ("--seed", f"127.0.0.1:{ports[name]}")]
    nodes: dict[str, Process] = {}

    def start(name: str, token: str | None = None) -> Process:
        old = nodes.get(name)
        args = ["--cluster-port", str(ports[name]), "--no-multicast", *seeds]
        nodes[name] = Process(binary, root, name, args, token=token, http=old.http if old else None)
        return nodes[name]

    try:
        one = start("node1")
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else b""
        token = one.create("--uses", "2")
        for name in names[1:]:
            check(start(name, token).ready(), f"{name} joins")
        live = list(nodes.values())
        check(root_grown(live, 3, 60.0), "the root has three voters")
        index, docs = "rs", 40
        status, said = landed(partial(http_put, one.http, f"/{index}/", '{"_settings":{"number_of_shards":5}}'))
        check(200 <= status < 300, f"the create lands ({status} {said[:200]})")
        markers: dict[str, dict[str, Marker]] = {}

        def placed() -> bool:
            markers.clear()
            markers.update(shard_markers(live, index))
            return placed_as(markers, 5, 1, cluster) == ""

        check(until(placed, 15.0, 0.25), f"5 shards on one node each: {placed_as(markers, 5, 1, cluster)}")
        for k in range(docs):
            status, said = landed(partial(http_put, live[k % 3].http, f"/{index}/d{k}", json.dumps({"k": k})))
            if not check(200 <= status < 300, f"PUT d{k} lands ({status} {said[:200]})"):
                return

        def counts(p: Process) -> object:
            _, answer = fan_answer(p.http, f"/{index}/:count", {"_query": "*"})
            return answer.get("total") if isinstance(answer, dict) else answer

        for p in live:
            check(until(lambda p=p: counts(p) == docs, 15.0, 0.25), f"{p.name} counts {docs} before the kill")
        leader = root_leader(live)
        if not check(leader is not None, "a root leader answers"):
            return
        assert leader is not None
        held = sorted(s for s, at in markers.items() if leader.name in at)
        check(bool(held), f"{leader.name} holds shards {held}")
        if paused:
            leader.process.send_signal(signal.SIGSTOP)
        else:
            leader.process.kill()
            leader.process.wait()
        rest = [p for p in live if p is not leader]
        after = root_leader(rest, 30.0)
        if not check(after is not None, f"the survivors elect a root leader after {leader.name} goes away"):
            if paused:
                leader.process.send_signal(signal.SIGCONT)
            return
        bystander = next(p for p in rest if p is not after)
        time.sleep(2.5)  # the bystander's keepalive to the old leader missed long ago; M7's window for a killed boot
        back = leader
        if paused:
            leader.process.send_signal(signal.SIGCONT)
            check(leader.ready(30.0), f"{leader.name} answers again after SIGCONT")
        else:
            admissions = len(ADMITTED.findall(leader.text()))
            back = start(leader.name)
            check(
                back.ready(30.0) and until(lambda: len(ADMITTED.findall(back.text())) > admissions, 30.0),
                f"{leader.name} restarts and is admitted again",
            )
        began = time.monotonic()
        for p in [back, *rest]:
            got: list[object] = [None]

            def full(p: Process = p, got: list[object] = got) -> bool:
                got[0] = counts(p)
                return got[0] == docs

            role = "the bystander" if p is bystander else "the new root leader" if p is after else "the node back"
            # Two probe intervals (1 s each) past the node's first answer, with room for its groups to open again.
            ok = until(full, 10.0, 0.1)
            took = time.monotonic() - began
            check(ok, f"{p.name} ({role}) counts {docs} within 10 s of the node back (got {got[0]}, {took:.1f} s)")
        # The delete asks every holder first (index-delete.md), refusing one it finds unreachable.
        status, _, said = http_status(bystander.http, "DELETE", f"/{index}/", 60.0)
        check(200 <= status < 300, f"a DELETE at {bystander.name} drops the index ({status} {said[:200]})")
        check(until(lambda: not shard_markers([back, *rest], index), 10.0, 0.25), "no node holds a shard of it after")
    finally:
        for p in nodes.values():
            if p.process.poll() is None:
                p.process.send_signal(signal.SIGCONT)  # a paused node takes its SIGTERM
            p.stop()


def test_restarted(binary: str, root: Path) -> None:
    """leader_away: the root leader holding shards is killed and restarts."""
    leader_away(binary, root, paused=False)


def test_paused(binary: str, root: Path) -> None:
    """leader_away: the root leader holding shards is stopped (SIGSTOP) and resumes, never restarted."""
    leader_away(binary, root, paused=True)


FAN_WORDS = ("alpha", "beta", "gamma", "gamut", "delta")


def fan_doc(k: int) -> dict[str, object]:
    """Document k of test_fanout's corpus: words in varied counts (distinct weights), a category, two numbers."""
    words = [FAN_WORDS[(k * 7 + i * 3) % len(FAN_WORDS)] for i in range(1 + k % 4)]
    return {"x": k, "cat": k % 4, "score": round((k * 37 % 23) / 4.0 - 2.75, 2), "text": " ".join(words)}


def fan_aggs() -> dict[str, object]:
    """Every aggregation kind in one request, several nested (tests/cluster/test_search.cc every_kind, over HTTP)."""
    aggs: dict[str, object] = {}
    for metric in ("_count", "_sum", "_avg", "_min", "_max", "_variance", "_std_deviation", "_median", "_mode",
                   "_stats", "_extended_stats"):
        for field in ("x", "score"):
            aggs[f"{metric[1:]}_{field}"] = {metric: {"_field": field}}
    aggs["values_cat"] = {"_values": {"_field": "cat", "_limit": 1000}}
    aggs["terms_cat"] = {"_terms": {"_field": "cat", "_limit": 1000}, "_aggs": {"s": {"_stats": {"_field": "score"}}}}
    aggs["histogram_score"] = {"_histogram": {"_field": "score", "_interval": 2.5, "_limit": 1000},
                               "_aggs": {"m": {"_median": {"_field": "x"}}}}
    aggs["histogram_x"] = {"_histogram": {"_field": "x", "_interval": 4, "_shift": 1, "_limit": 1000}}
    aggs["range_score"] = {"_range": {"_field": "score", "_ranges": [{"_key": "lo", "_to": -1.0},
                                                                     {"_key": "mid", "_from": -1.0, "_to": 1.5},
                                                                     {"_key": "hi", "_from": 1.5}]},
                           "_aggs": {"t": {"_terms": {"_field": "cat", "_limit": 1000}}}}
    aggs["filter_cat"] = {"_filter": {"_term": {"cat": 3}},
                          "_aggs": {"e": {"_extended_stats": {"_field": "x"}}, "v": {"_values": {"_field": "x", "_limit": 1000}}}}
    return aggs


def fan_diff(a: object, b: object, path: str, out: list[str]) -> None:
    """The paths where two answers differ; floats to one part in 1e9 (the aggregation merge's own parity bound)."""
    if isinstance(a, dict) and isinstance(b, dict):
        if set(a) != set(b):
            out.append(f"{path}: keys {sorted(set(a) ^ set(b))}")
        for key in sorted(set(a) & set(b)):
            fan_diff(a[key], b[key], f"{path}.{key}", out)
    elif isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            out.append(f"{path}: {len(a)} vs {len(b)} items")
        for i, (x, y) in enumerate(zip(a, b)):
            fan_diff(x, y, f"{path}[{i}]", out)
    elif isinstance(a, float) or isinstance(b, float):
        if not isinstance(a, (int, float)) or not isinstance(b, (int, float)) or abs(a - b) > 1e-9 * max(1.0, abs(a), abs(b)):
            out.append(f"{path}: {a!r} vs {b!r}")
    elif a != b:
        out.append(f"{path}: {a!r} vs {b!r}")


def fan_answer(port: int, path: str, body: dict[str, object] | None) -> tuple[int, object]:
    """A search or count's status and decoded answer, its timing removed."""
    if body is None:
        status, text = http_get(port, path)
    else:
        status, _, _, text = http_post(port, path, json.dumps(body))
    try:
        answer = json.loads(text)
    except ValueError:
        return status, text[:200]
    if isinstance(answer, dict):
        answer.pop("#took", None)
        answer.pop("took", None)
    return status, answer


def test_fanout(binary: str, root: Path) -> None:
    """B38 step 6 (A3): a search, a count and every aggregation kind from each node of 3, over a 5-shard index at one
    copy (each node lacking some shard) and at two, answer what one node holding the same 5 shards answers: the same
    hits in the same order with the same weights, ranks and percents, the same totals and aggregations."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    solo = Process(binary, root, "solo", ["--cluster-port", str(free_port()), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        check(solo.ready(), "solo (a closed cluster of one) answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else b""
        token = one.create("--uses", "2")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                    token=token,
                )
            )
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")
        docs = 40
        for index, settings, copies in (("fan1", '{"number_of_shards":5}', 1),
                                         ("fan2", '{"number_of_shards":5,"number_of_replicas":1}', 2)):
            for target, at in (("cluster", one), ("solo", solo)):
                body = settings if target == "cluster" else '{"number_of_shards":5}'
                status, said = landed(partial(http_put, at.http, f"/{index}/", f'{{"_settings":{body}}}'))
                check(200 <= status < 300, f"{index}: the create at {target} lands ({status} {said[:200]})")
            markers: dict[str, dict[str, Marker]] = {}

            def placed() -> bool:
                markers.clear()
                markers.update(shard_markers(nodes, index))
                return placed_as(markers, 5, copies, cluster) == ""

            check(until(placed, 15.0, 0.25), f"{index}: 5 shards on {copies} node(s) each: {placed_as(markers, 5, copies, cluster)}")
            if copies == 1:
                lacks = {p.name: sorted(s for s, held in markers.items() if p.name not in held) for p in nodes}
                check(all(lacks.values()), f"{index}: every node lacks some shard ({lacks})")
            # The same writes in the same order on both sides: each shard holds the same documents at the same ids.
            for k in range(docs):
                doc = json.dumps(fan_doc(k))
                for at in (nodes[k % 3], solo):
                    status, said = landed(partial(http_put, at.http, f"/{index}/d{k}", doc))
                    if not check(200 <= status < 300, f"{index}: PUT d{k} at {at.name} lands ({status} {said[:200]})"):
                        return

            def counted(p: Process) -> bool:
                _, answer = fan_answer(p.http, f"/{index}/:count", {"_query": "*"})
                return isinstance(answer, dict) and answer.get("total") == docs

            for p in [solo, *nodes]:
                check(until(lambda p=p: counted(p), 15.0, 0.25), f"{index}: {p.name} counts {docs} documents")
            asks: list[tuple[str, str, dict[str, object] | None]] = [
                ("sorted", f"/{index}/:search", {"_query": "*", "_limit": 100, "_sort": "x"}),
                ("relevance", f"/{index}/:search?comments", {"_query": {"text": "alpha"}, "_limit": 30}),
                ("window", f"/{index}/:search?comments", {"_query": {"text": "beta gamma"}, "_offset": 5, "_limit": 7}),
                ("partial", f"/{index}/:search?comments", {"_query": {"text": "gam*"}, "_limit": 40}),
                ("descending", f"/{index}/:search", {"_query": {"cat": 2}, "_limit": 100, "_sort": "-score"}),
                ("count", f"/{index}/:count", {"_query": {"cat": 1}}),
                ("count_all", f"/{index}/:count", None),
                ("aggregations", f"/{index}/:search", {"_query": "*", "_limit": 0, "_aggs": fan_aggs()}),
                ("aggregations_text", f"/{index}/:search", {"_query": {"text": "delta"}, "_limit": 3, "_aggs": fan_aggs()}),
            ]
            for name, path, body in asks:
                want_status, want = fan_answer(solo.http, path, body)
                hits = want.get("hits") if isinstance(want, dict) else None
                check(want_status == 200 and (name.startswith("count") or bool(hits) or name == "aggregations"),
                      f"{index} {name}: solo answers 200 with hits ({want_status} {str(want)[:160]})")
                for p in nodes:
                    status, got = fan_answer(p.http, path, body)
                    diff: list[str] = []
                    fan_diff(want, got, "", diff)
                    check(status == 200 and not diff,
                          f"{index} {name}: {p.name} answers as one node ({status}; {len(diff)} differ: {diff[:3]})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_placement(binary: str, root: Path) -> None:
    """The create's coordinator: an index is one root record with its settings' shards and copies (at most one a
    node), each shard a root group founded on its voters; concurrent creates and one whose founder is down record
    it once."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]

    def joiner(name: str, token: str | None, http: int | None = None) -> Process:
        return Process(
            binary,
            root,
            name,
            ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
            token=token,
            http=http,
        )

    try:
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else b""
        token = one.create("--uses", "2")
        nodes += [joiner("node2", token), joiner("node3", token)]
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} joins")
        check(root_grown(nodes, 3, 60.0), "the root has three voters")

        def settled(index: str, shards: int, copies: int) -> str:
            why = [""]

            def done() -> bool:
                why[0] = placed_as(shard_markers(nodes, index), shards, copies, cluster)
                return why[0] == ""

            until(done, 15.0, 0.25)
            return why[0]

        # Explicit settings: 5 shards at 1 replica, each a group on 2 of the 3 nodes. A 503 may come before the
        # create (the root's record unanswered under load), so each PUT is sent again until it lands (landed).
        explicit = '{"_settings":{"number_of_shards":5,"number_of_replicas":1}}'
        status, body = landed(lambda: http_put(one.http, "/explicit/", explicit), 30.0)
        check(status in (200, 201, 204), f"PUT /explicit/ answers {status} ({body[:200]})")
        why = settled("explicit", 5, 2)
        check(why == "", f"explicit: every shard of 5 a root group on 2 nodes, the cluster's id: {why}")
        status, body = landed(lambda: http_put(one.http, "/explicit/doc", '{"x": 1}'), 30.0)
        check(status in (200, 201, 204), f"PUT /explicit/doc answers {status} ({body[:200]})")
        check(settled("explicit", 5, 2) == "", "explicit: a write keeps the settings' placement, not the defaults")

        # Implicit: the first write's defaults, 5 shards at 0 replicas: each shard on one node.
        status, body = landed(lambda: http_put(one.http, "/implicit/doc", '{"x": 1}'), 30.0)
        check(status in (200, 201, 204), f"PUT /implicit/doc answers {status} ({body[:200]})")
        why = settled("implicit", 5, 1)
        check(why == "", f"implicit: the defaults placed, every shard a root group on 1 node: {why}")

        # More copies than nodes: one a node (v0.4.0's clamp), the log naming the asked and placed counts.
        status, _, body = http_put(one.http, "/toomany/", '{"_settings":{"number_of_shards":2,"number_of_replicas":3}}')
        check(status in (200, 201, 204), f"4 copies on 3 nodes: PUT /toomany/ answers {status} ({body[:200]})")
        why = settled("toomany", 2, 3)
        check(why == "", f"4 copies on 3 nodes: every shard of 2 a root group on all 3 nodes: {why}")
        said = "number_of_replicas: index toomany asks 4 copies; 3 placed"
        check(said in one.text(), f"node1 logs {said!r}")

        # Two first writes at once, at two nodes: one record, one group per shard, founded once per voter.
        answers: list[int] = []

        def put(port: int) -> None:
            answers.append(http_put(port, "/together/", explicit)[0])

        threads = [threading.Thread(target=put, args=(p.http,)) for p in nodes[:2]]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        why = settled("together", 5, 2)
        check(why == "", f"concurrent creates: one group per shard on its 2 voters ({answers}): {why}")

        # A founder down past the deadline: 503 with Retry-After, the record stays; the next write founds the rest
        # with the same groups, and the founders already done keep their markers as they were.
        down = nodes[2]
        check(down.stop() == 0, f"{down.name} stops")
        status, retry, body = http_put(one.http, "/partial/", explicit, timeout=60.0)
        before = shard_markers(nodes, "partial")
        if status == 503:
            check(retry != "", "the unfounded create's 503 carries Retry-After")
        else:
            check(
                all(down.name not in held for held in before.values()),
                f"a create placed nowhere on {down.name} answers {status}",
            )
        nodes[2] = joiner(down.name, None, http=down.http)
        check(nodes[2].ready(), f"{down.name} restarts")

        def retried() -> bool:
            http_put(one.http, "/partial/", explicit)  # each write's step 2 founds what is missing
            return placed_as(shard_markers(nodes, "partial"), 5, 2, cluster) == ""

        check(until(retried, 60.0, 1.0), f"a retried create founded the rest: {settled('partial', 5, 2)}")
        after = shard_markers(nodes, "partial")
        kept = all(
            after.get(shard, {}).get(name) == marker for shard, held in before.items() for name, marker in held.items()
        )
        check(kept, "the founders done before the deadline keep their markers: no second record, no second found")
    finally:
        for node in nodes:
            node.stop()


ROUNDS = 12
ROOT_CLOSE_LEFT = "The cluster's root close did not end by the stop's deadline: left to the next root leader"
JOINED = re.compile(r"cluster: joined cluster \w+ as node (\d+)")
ADMITTED = re.compile(r"cluster: admitted node \d+ \(admission")
INSTALLS = re.compile(r"cluster: (?:no root install under way|root install under way to node ([\d, ]+))")


def installing(text: str) -> list[str]:
    """The nodes a leader's latest install report names."""
    last = None
    for last in INSTALLS.finditer(text):
        pass
    return last.group(1).split(", ") if last and last.group(1) else []


def held_install(binary: str, at: Path, case: str, attempt: int) -> tuple[list[Process], int] | None:
    """A root install flight held at a learner. Node1 founds and restarts after its first token: its stop closes the
    root at a checkpoint that cuts the log, so each joiner's root replica installs that checkpoint once the root grows
    to three. The leader starts an install only once the joiner's replica answers an append, an install of a small
    checkpoint ends in milliseconds, and node1 reports installs every 250 ms. So node3 is stopped (SIGSTOP) as soon
    as it is admitted, then runs in slices of a few ms, each followed by 0.3 s stopped, until node1's latest report
    names it, and still does 0.5 s later: its install cannot end while it is stopped. The three processes, node3
    stopped, and node1's cluster port; None, every process stopped, when no flight was held."""
    port1 = free_port()
    one = Process(binary, at, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    nodes = [one]
    try:
        if not check(one.ready(), "node1 founds and answers GET /"):
            return None
        token = one.create("--ttl", "never")
        if not check(one.stop() == 0, "node1 stops after its first token"):  # its checkpoint cuts the root log
            return None
        one = Process(binary, at, "node1", ["--cluster-port", str(port1), "--no-multicast"], http=one.http)
        nodes[0] = one
        if not check(one.ready(), "node1 restarts with its port open"):
            return None
        for name in ("node2", "node3"):
            args = ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]
            nodes.append(Process(binary, at, name, args, token=token))
        last = nodes[-1]

        def stopped_at_admission() -> bool:
            if not ADMITTED.search(last.text()):
                return False
            last.process.send_signal(signal.SIGSTOP)
            return True

        if not until(stopped_at_admission, 60.0, 0.002):
            print(f"{case}: attempt {attempt}: node3 not admitted in 60 s")
            return None
        m = JOINED.search(last.text())
        node3 = m.group(1) if m else ""

        def named() -> bool:
            return node3 != "" and node3 in installing(one.text())

        slices, step, ends = 0, 0.001, time.monotonic() + 60.0
        while not named() and time.monotonic() < ends:
            last.process.send_signal(signal.SIGCONT)
            time.sleep(step)
            last.process.send_signal(signal.SIGSTOP)
            slices += 1
            step = min(step * 1.5, 0.004)
            until(named, 0.3, 0.01)
        if not named():
            seen = [line for line in one.text().splitlines() if "cluster:" in line][-12:]
            print(f"{case}: attempt {attempt}: no install to node {node3 or '?'} in {slices} slices; node1's last cluster lines:")
            for line in seen:
                print(f"    {line[:200]}")
            return None
        time.sleep(0.5)
        if not named():
            print(f"{case}: attempt {attempt}: the install ended: no flight to hold")
            return None
        print(f"{case}: attempt {attempt}: node3 (node {node3}) held after {slices} slices")
        held, nodes = nodes, []
        return held, port1
    finally:
        for n in nodes:  # an attempt that held nothing
            n.process.send_signal(signal.SIGCONT)
            n.stop()



# A harness process for free_ports: argv lock, first port, then `take N` (free_port N times) or `hold P...` (reserve
# each P); it prints what it got and keeps it until its stdin closes.
PORTS_CHILD = """
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import test_cluster_process as t
t.PORTS_LOCK, t.PORTS_FROM, t.PORTS_TO = Path(sys.argv[2]), int(sys.argv[3]), int(sys.argv[3]) + 1000
if sys.argv[4] == "take":
    got = [t.free_port() for _ in range(int(sys.argv[5]))]
else:
    got = [p for p in map(int, sys.argv[5:]) if t.reserve(p)]
print(" ".join(map(str, got)), flush=True)
sys.stdin.read()
"""


def test_free_ports(binary: str, root: Path) -> None:
    """Two harness processes at once never hand out one port: each takes 300 of the same 1000 through free_port, the
    second while the first lives; a third reserves none of the first's ports while it lives, and every one once it ended.
    A lock file of the case's own keeps other harness runs on the host out of the count."""
    lock, first = root / "ports.lock", PORTS_FROM
    children: list[subprocess.Popen[str]] = []

    def run(*args: str) -> list[int]:
        p = subprocess.Popen(
            [sys.executable, "-c", PORTS_CHILD, str(Path(__file__).resolve().parent), str(lock), str(first), *args],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
        )
        children.append(p)
        assert p.stdout is not None
        if not select.select([p.stdout], [], [], 60.0)[0]:
            check(False, f"a harness process answers within 60 s ({args[0]})")
            return []
        return [int(w) for w in p.stdout.readline().split()]

    def end(p: subprocess.Popen[str]) -> None:
        assert p.stdin is not None
        p.stdin.close()
        p.wait(timeout=10.0)

    try:
        a = run("take", "300")
        check(len(set(a)) == 300, f"the first process takes 300 ports ({len(set(a))})")
        b = run("take", "300")
        both = sorted(set(a) & set(b))
        check(
            len(set(b)) == 300 and not both,
            f"the second, while the first lives, takes 300 others ({len(set(b))}, {len(both)} shared: {both[:10]})",
        )
        c = run("hold", *map(str, a))
        check(not c, f"a third reserves none of the first's ports while it lives ({len(c)}: {c[:10]})")
        end(children[0])
        d = run("hold", *map(str, a))
        check(
            sorted(d) == sorted(a),
            f"once the first ended, every one of its ports is free to reserve ({len(d)} of {len(a)})",
        )
    finally:
        for p in children:
            p.kill()
            p.wait()


def main() -> int:
    binary, case = sys.argv[1], sys.argv[2]
    cases: dict[str, Callable[[str, Path], None]] = {
        "single": test_single,
        "tokens": test_tokens,
        "http_port_taken": test_http_port_taken,
        "three": test_three,
        "multicast_two": test_multicast_two,
        "rejoin": test_rejoin,
        "admission": test_admission,
        "peers": test_peers,
        "founder_emptied": test_founder_emptied,
        "name_recovery": test_name_recovery,
        "leader_changes": test_leader_changes,
        "leader_restart": lambda binary, root: test_leader_changes(binary, root, rounds=3, copies_too=False),
        "leave": test_leave,
        "removed": test_removed,
        "saved_removed": test_saved_removed,
        "cold_lagging": test_cold_lagging,
        "journal_layout": test_journal_layout,
        "root_layout": test_root_layout,
        "placement": test_placement,
        "routing": test_routing,
        "multishard": test_multishard,
        "fanout": test_fanout,
        "restarted": test_restarted,
        "paused": test_paused,
        "ready_term": test_ready_term,
        "schema_record": test_schema_record,
        "schema_deadline": test_schema_deadline,
        "restore_deadline": test_restore_deadline,
        "restore_twice": test_restore_twice,
        "grown_schema": test_grown_schema,
        "free_ports": test_free_ports,
        "measure_schema_commit": measure_schema_commit,  # a measurement: not registered with ctest
    }

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"cluster_process.{case}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(run_case, cases[case], binary, case, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return rounds(once, sys.argv[3:])


def rounds(once: Callable[[], int], extra: list[str]) -> int:
    """`once` once, or ROUNDS times in a row beside HOGS busy processes, stopping at the first failure: a flake's
    proof under load (docs/dev/flakes.md)."""
    if not extra:
        return once()
    count, hogs = int(extra[0]), int(extra[1]) if len(extra) > 1 else 0
    busy = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(hogs)]
    try:
        for k in range(1, count + 1):
            FAILURES.clear()
            HUNG.clear()
            began = time.monotonic()
            try:
                code = once()
            except Exception:  # noqa: BLE001 -- a round that raises fails as one that checks
                traceback.print_exc()
                code = 1
            print(f"round {k} of {count}: {'passed' if code == 0 else 'FAILED'} in {time.monotonic() - began:.1f} s", flush=True)
            if code != 0:
                return code
        print(f"{count} rounds passed beside {hogs} busy processes")
        return 0
    finally:
        for b in busy:
            b.kill()
            b.wait()


def run_case(test: Callable[[str, Path], None], binary: str, case: str, root: Path) -> int:
    """`case` in `root`: 0 when every check passed, its logs printed when one failed."""
    print(case, flush=True)
    LOGS.clear()
    try:
        test(binary, root)
    finally:
        for log in dict.fromkeys(LOGS):
            for line in deadline_lines(log.read_text(errors="replace")) if log.exists() else []:
                check(False, f"{log.name}: a stop met its deadline: {line.strip()}")
        if tsan_build(binary):  # a TSan node takes no startup snapshot (manager.cc STARTUP_SNAPSHOT)
            for log in sorted(root.glob("*.log")):
                check(SNAPSHOT not in log.read_text(errors="replace"), f"{log.name}: no startup snapshot under TSan")
        if FAILURES:
            for threads in HUNG:
                print(f"--- threads of {threads}")
            for log in sorted(root.glob("*.log")):
                text = log.read_text(errors="replace")
                for report in sanitizer_reports(text):
                    print(f"--- {log.name}: a sanitizer report\n{report}")
                print(f"--- {log.name} (last 40 lines)")
                print("\n".join(text.splitlines()[-40:]))
    if FAILURES:
        print(f"{len(FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
