#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A stored blob is readable at a replica that does not lead whenever the index that points at it is, through its
restart's replay (strata's replication-group.md, "Recovery").

Three nodes, one index of one shard at three copies, its blobs written at the leader:

1. BEFORE blobs, read back at a follower, which then stops (SIGTERM): its close publishes a bundle with them.
2. The follower restarts with XAPIAND_COMMIT_PAST_BUNDLE (src/database/shard.cc): its checkpoints and its merges'
   settles commit strata and publish no bundle. It reads its bundle's blobs back (its index open and current), then
   AFTER blobs pass half the log's bound, each read back at the follower before the next is written: the follower
   applies every one from the leader's log, never from an install of the leader's checkpoint (which would reset its
   measure below half), so it owes a checkpoint and commits strata past its bundle (P_H > P_b), then gets SIGKILL.
3. The follower restarts with its replay held (XAPIAND_GROUP_APPLY_HOLD, src/database/shard_group.cc) and every
   write's apply slowed (XAPIAND_GROUP_APPLY_DELAY_US): its open truncates the volume to the bundle's length, strata's
   documents through P_H name records past it, and the replay waits at its first write with blobs until a stored
   blob's read meets the replica not readable, then rewrites them one entry each APPLY_DELAY_US, past a read's bound.
   Readers send GETs of every blob (a prefix read, the default) to it meanwhile.

Checked: the follower's reopen serves while its replay is below P_H (its notice names P_H and P_b), its held replay
resumes on a read's arrival (not its bound), at least one read came then (a 503, or the 500 below); no read answers 500 and the follower logs no "A stored blob's record ends before
its locator's size" (shard_group.cc read_stored; a blob GET's 500 has no body); every 200 is byte-equal; any other
answer is a 503 or a 404 (a blob past P_H the replay has not reached); every blob reads back once the replay ends; no
sanitizer report.

  test_blob_visibility_http.py XAPIAND_BINARY [ROUNDS [HOGS]]

The harness is tests/cluster/test_cluster_process.py's; the index's create is test_replica_checkpoint.py's.
"""

from __future__ import annotations

import os
import re
import shutil
import signal
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "cluster"))  # the harness
sys.path.insert(0, str(Path(__file__).resolve().parent))  # spawn_user
import test_cluster_process as t
import test_replica_checkpoint as rc

import spawn_user

INDEX = "blobs"
BEFORE = 4  # blobs the follower's bundle covers
AFTER = 40  # blobs past it: 10 MiB, past half the log's bound (8 MiB), so the follower owes a checkpoint
BLOB_BYTES = 256 << 10  # random, so no compressor shrinks them; one log entry each
APPLY_DELAY_US = 400_000  # per write at the restarted follower: its replay outlasts a read's bound (8 s)
HOLD_SECONDS = 60  # the restarted follower's replay waits at most this long for a read to arrive
READERS = 4  # threads sending GETs to the follower during its replay
CALL_SECONDS = 20.0  # a call's client timeout, past the request's own bound
PAST_SECONDS = 60.0  # from the AFTER writes to the follower's commit past its bundle
REPLAY_SECONDS = 120.0  # from the follower's restart to every blob read back
DEADLINE = 10 * 60  # the whole run, in seconds
SHORT = "ends before its locator's size"  # read_stored's corrupt answer
PAST = re.compile(r"commits strata at (\d+) past its last bundle at (\d+) \(XAPIAND_COMMIT_PAST_BUNDLE\)")
SERVES = re.compile(r"serves while it replays to strata's durable head (\d+) from its bundle at (\d+)")
RESUMES = "apply held at its first write with blobs resumes: a stored blob's read met the replica not readable"


def call(port: int, method: str, path: str, body: bytes | None = None) -> tuple[int, bytes]:
    """A blob's call at `port`: the status (0 for no answer) and the body."""
    headers = {"Accept": "application/octet-stream"}
    if body is not None:
        headers["Content-Type"] = "application/octet-stream"
    request = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=body, headers=headers, method=method)
    try:
        with urllib.request.urlopen(request, timeout=CALL_SECONDS) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()
    except (TimeoutError, OSError) as e:
        return 0, f"{type(e).__name__}: {e}".encode()


def put_blobs(leader: t.Process, names: list[str], blobs: dict[str, bytes], follower: t.Process | None = None) -> bool:
    """Each named blob PUT at the leader (quorum), retried on a 503, and read back at `follower` byte-equal before the
    next: whether every one landed (and was read back)."""
    for name in names:
        blobs[name] = os.urandom(BLOB_BYTES)
        got = (0, b"")

        def landed(n: str = name) -> bool:
            nonlocal got
            got = call(leader.http, "PUT", f"/{INDEX}/{n}", blobs[n])
            return 200 <= got[0] < 300

        if not t.until(landed, 30.0, 0.25):
            return t.check(False, f"{INDEX}: {name} written at {leader.name} ({got[0]} {got[1][:120]!r})")
        if follower is not None:
            ok, said = rc.read_back(follower, f"/{INDEX}/{name}", "application/octet-stream", blobs[name].__eq__)
            if not ok:
                return t.check(False, f"{INDEX}: {follower.name} (the follower) reads {name} back ({said})")
    at = f", each read back at {follower.name} before the next" if follower is not None else ""
    return t.check(True, f"{INDEX}: {len(names)} blobs of {BLOB_BYTES >> 10} KiB written at {leader.name}{at}")


class Readers:
    """GETs of every blob at `port`, READERS threads round the list, until stopped: each answer's status and text."""

    def __init__(self, port: int, blobs: dict[str, bytes]) -> None:
        self.port, self.blobs = port, blobs
        self.stopped = threading.Event()
        self.lock = threading.Lock()
        self.answers: list[tuple[float, str, int, str]] = []  # when, blob, status, what
        self.threads = [threading.Thread(target=self.run, args=(k,), daemon=True) for k in range(READERS)]

    def run(self, k: int) -> None:
        names = list(self.blobs)
        i = k
        while not self.stopped.is_set():
            name = names[i % len(names)]
            i += 1
            st, body = call(self.port, "GET", f"/{INDEX}/{name}")
            what = (
                ("equal" if body == self.blobs[name] else f"{len(body)} bytes, not the blob's")
                if st == 200
                else body[:200].decode(errors="replace")
            )
            with self.lock:
                self.answers.append((time.monotonic(), name, st, what))
            if st == 0:
                time.sleep(0.05)

    def start(self) -> None:
        for thread in self.threads:
            thread.start()

    def stop(self) -> None:
        self.stopped.set()
        for thread in self.threads:
            thread.join(CALL_SECONDS + 5)


def test_blob_visibility(binary: str, root: Path) -> None:
    signal.signal(signal.SIGALRM, rc.expired)
    signal.alarm(DEADLINE)
    nodes: list[t.Process] = []
    args: dict[str, list[str]] = {}
    readers: Readers | None = None

    def launch(name: str, token: str | None = None, env: dict[str, str] | None = None) -> t.Process:
        """`name` with its own arguments, at its own HTTP port when it ran before, with `env` set for it alone."""
        old = next((p for p in nodes if p.name == name), None)
        for k, v in (env or {}).items():
            os.environ[k] = v
        try:
            p = t.Process(binary, root, name, args[name], token=token, http=old.http if old else None)
        finally:
            for k in env or {}:
                os.environ.pop(k, None)
        nodes[:] = [n for n in nodes if n.name != name] + [p]
        return p

    try:
        port1 = t.free_port()
        args["node1"] = ["--cluster-port", str(port1), "--no-multicast", "-v", "-v"]
        if not t.check(launch("node1").ready(), "node1 ready"):
            return
        token = nodes[0].create("--uses", "3")
        for name in ("node2", "node3"):
            args[name] = ["--cluster-port", str(t.free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]
            args[name] += ["-v", "-v"]
            if not t.check(launch(name, token).ready(), f"{name} ready"):
                return
        if not t.check(t.root_grown(nodes, 3, 60.0), "the root grows to three voters"):
            return
        copies, leader = rc.create(nodes, INDEX, 3)
        follower = next((p for p in copies if p is not leader), None)
        if leader is None or follower is None:
            t.check(False, f"{INDEX}: a leader and a follower copy")
            return
        name = follower.name
        blobs: dict[str, bytes] = {}

        # 1. The bundle: BEFORE blobs applied at the follower, its close's checkpoint.
        if not put_blobs(leader, [f"b{i}" for i in range(BEFORE)], blobs):
            return
        for blob in list(blobs):
            ok, said = rc.read_back(follower, f"/{INDEX}/{blob}", "application/octet-stream", blobs[blob].__eq__)
            t.check(ok, f"{INDEX}: {name} (the follower) reads {blob} back ({said if not ok else 'byte-equal'})")
        t.check(follower.stop() == 0, f"{name} stops (SIGTERM), its close publishing a bundle")

        # 2. Strata past the bundle: the follower's owed checkpoint commits strata alone, then SIGKILL.
        follower = launch(name, env={"XAPIAND_COMMIT_PAST_BUNDLE": "1"})
        if not t.check(follower.ready(), f"{name} restarts with XAPIAND_COMMIT_PAST_BUNDLE"):
            return
        for blob in list(blobs):
            ok, said = rc.read_back(follower, f"/{INDEX}/{blob}", "application/octet-stream", blobs[blob].__eq__)
            if not t.check(
                ok, f"{INDEX}: {name} reads {blob} back after its restart ({said if not ok else 'byte-equal'})"
            ):
                return
        if not put_blobs(leader, [f"a{i}" for i in range(AFTER)], blobs, follower):
            return
        past = None

        def committed() -> bool:
            nonlocal past
            past = PAST.search(follower.text())
            return past is not None

        if not t.check(
            t.until(committed, PAST_SECONDS, 0.1),
            f"{INDEX}: {name} commits strata past its bundle within {PAST_SECONDS:g} s",
        ):
            return
        assert past is not None
        head, bundle = int(past.group(1)), int(past.group(2))
        t.check(head > bundle, f"{INDEX}: {name} committed strata at P_H {head}, past its bundle's P_b {bundle}")
        follower.process.kill()
        follower.process.wait()
        print(f"  {name} killed (SIGKILL) with P_H {head} > P_b {bundle}", flush=True)

        # 3. The replay, held until a read arrives, then slowed, read meanwhile.
        offset = len(follower.text())
        hold = {"XAPIAND_GROUP_APPLY_HOLD": str(HOLD_SECONDS), "XAPIAND_GROUP_APPLY_DELAY_US": str(APPLY_DELAY_US)}
        follower = launch(name, env=hold)
        if not t.check(
            follower.ready(),
            f"{name} restarts with its replay held for a read (at most {HOLD_SECONDS} s), "
            f"then every write's apply {APPLY_DELAY_US} us slower",
        ):
            return
        readers = Readers(follower.http, blobs)
        readers.start()
        began = time.monotonic()

        def caught_up() -> bool:
            with readers.lock:
                recent = {blob: st for at, blob, st, what in readers.answers if at > began and what == "equal"}
            return len(recent) == len(blobs) and SERVES.search(follower.text()[offset:]) is not None

        # Every blob read back byte-equal once, then one more round of every reader.
        t.until(caught_up, REPLAY_SECONDS, 0.25)
        time.sleep(1.0)
        readers.stop()
        answers, readers = readers.answers, None
        text = follower.text()[offset:]
        serves = SERVES.search(text)
        if t.check(serves is not None, f"{INDEX}: {name}'s reopen serves while its replay is below strata's head"):
            assert serves is not None
            print(f"  {name} reopened at P_b {serves.group(2)} with strata's head P_H {serves.group(1)}", flush=True)
        t.check(RESUMES in text, f"{INDEX}: {name}'s held replay resumes on a stored blob's read, not its bound")
        led = re.search(rf"The index \S*{INDEX}\S* leads its group", text)
        t.check(led is None, f"{INDEX}: {name} does not lead after its restart ({led.group(0) if led else 'no lead'})")
        # A blob GET's 500 carries no body (its Accept is the blob's type): the node's log names its cause.
        short = [a for a in answers if a[2] == 500]
        logged = [line.strip() for line in text.splitlines() if SHORT in line]
        for at, blob, st, _ in short[:3]:
            print(f"  {name} GET /{INDEX}/{blob} at {at - began:.2f} s after the restart: {st}", flush=True)
        for line in logged[:3]:
            print(f"  {name} logs: {line}", flush=True)
        waited = [a for a in answers if a[2] == 503]
        counts: dict[str, int] = {}
        for _, _, st, what in answers:
            key = f"{st}{' equal' if what == 'equal' else ''}"
            counts[key] = counts.get(key, 0) + 1
        print(f"  {len(answers)} reads at {name}: {dict(sorted(counts.items()))}", flush=True)
        t.check(
            bool(short or waited),
            f"{INDEX}: reads came during the replay ({len(waited)} answered 503, {len(short)} answered 500)",
        )
        t.check(
            not short and not logged,
            f"{INDEX}: no read at {name} answers 500 ({len(short)} of {len(answers)}), "
            f"none logged '{SHORT}' ({len(logged)})",
        )
        unequal = [a for a in answers if a[2] == 200 and a[3] != "equal"]
        t.check(not unequal, f"{INDEX}: every 200 at {name} is the blob's bytes ({unequal[:2]})")
        # A 404 is a prefix read of a blob past strata's head that the replay has not reached yet.
        other = [a for a in answers if a[2] not in (200, 404, 500, 503)]
        t.check(not other, f"{INDEX}: every other read answers 200, 503 or 404 ({other[:2]})")
        final = {blob: (st, what) for _, blob, st, what in answers}
        missed = [blob for blob in blobs if final.get(blob, (0, ""))[1] != "equal"]
        t.check(not missed, f"{INDEX}: every blob's last read at {name} is byte-equal (missed: {missed[:5]})")
        for p in nodes:
            reports = t.sanitizer_reports(p.text())
            t.check(not reports, f"{p.name} logs no sanitizer report ({len(reports)})")
    except rc.Deadline as e:
        t.check(False, str(e))
    finally:
        signal.alarm(0)
        if readers is not None:
            readers.stop()
        for p in nodes:
            p.stop()


def main() -> int:
    binary = sys.argv[1]
    label = "blob_visibility_http"

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"{label}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(t.run_case, test_blob_visibility, binary, label, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
