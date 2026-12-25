#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""Every replica of a replicated shard checkpoints, so its log stays bounded and writes never stall
(docs/mechanisms/shard-checkpoint.md).

Three nodes, two indexes of one shard at two copies each. Into each, past 2.5 times the log's bound
(LOG_BYTES, 16 MiB, src/database/shard_group.h), at the shard's leader:

documents  160 documents of 192 KiB of random bytes (base64), each in its turn at quorum, each answered
           2xx within the request's budget (REQUEST_SECONDS)
stream     a 40 MiB blob streamed over STREAM_SECONDS (the test's fastest upload), answered 2xx within the budget
           of its body's end

then one small write, served in its turn (2xx within NEXT_SECONDS, under the turn's 30 s timeout), and every
acknowledged write read back at both copies. A replica that does not lead and never checkpoints fills its log
after about 16 MiB applied: it refuses every append, the leader's writes and reads wait for it, and the next
write answers 503 when its turn does not come. Every call has a deadline, and the whole run has DEADLINE.

A follower may refuse an append for capacity at this rate (its peak is half the bound plus the rate times its
checkpoint's latency): each quorum write waits for the follower's acknowledgment, so a write answered within the
budget is one whose refusals ended within it. Once the nodes stop, each copy's close notice
(src/database/shard.cc, close_group) gives its log: what applied past its last checkpoint is at most half
the bound plus consensus's window (RETAINED); the follower's peak is printed beside PEAK, past which it may refuse.

moved      (design check D1, docs/mechanisms/shard-checkpoint.md) one shard at three copies: a RESTORE at
           ack=none past half the bound at the leader A, every autocommit delayed by AUTOCOMMIT_DELAY_MS
           (XAPIAND_AUTOCOMMIT_DELAY_MS) so no turn at A clears what it left unapplied; A stopped until the others
           note it down, elect and a write lands there, resumed to follow, then the others stopped. A FLUSH at A
           (a request's commit, design check D12) keeps the barrier: refused, it checkpoints nothing. A's autocommit
           notes its turn's precondition (the write unapplied, not leading: D1's path, design check D10), then
           completes its owed checkpoint past the barrier it skips, and A closes with its log under half the bound.
           That checkpoint's flight is held SKIPPED_HOLD_MS (XAPIAND_SKIPPED_FLIGHT_HOLD_MS): a second FLUSH meanwhile
           does not join the skipped flight, and its own turn's barrier refuses it (design check D15).
           An attempt whose FLUSH or autocommit finds nothing unapplied, or whose autocommit's turn comes before
           the FLUSH's refusal (design check D16), reaches no D1 path:
           it runs again in a new cluster, MOVED_ATTEMPTS at most. Without D1 the autocommit's turn awaits a leader
           that never comes (refused: no leader), and the owed checkpoint never completes.

failed     (correctness review C1) A2's cases, the stream first, with the first owed checkpoint's turn at each node
           failing once with a non-busy error (XAPIAND_OWED_CHECKPOINT_FAILS_ONCE): the autocommit owes it again on the
           debounce. Without that, the follower's owed checkpoint is never scheduled again and its log fills (A1's stall).

unpinned   (design check D9) A2's stream case with the first owed autocommit's pin at each node answering empty once
           (XAPIAND_OWED_PIN_EMPTY_ONCE), as a resident pin on a slot closing does before its close is refused: the
           autocommit settles the attempt as failed on the group the pool lists open and owes it again on the debounce.
           Without that, the follower's owed checkpoint is never scheduled again and its log fills.

  test_replica_checkpoint.py XAPIAND_BINARY [moved | failed | unpinned] [ROUNDS [HOGS]]

The harness is test_cluster_process.py's: its processes, checks, rounds and logs.
"""

from __future__ import annotations

import base64
import hashlib
import http.client
import json
import os
import re
import shutil
import signal
import sys
import tempfile
import time
import traceback
import urllib.error
import urllib.request
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # tests/cluster, for the harness
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))  # tests/, for spawn_user
import test_cluster_process as t

import spawn_user

LOG_BYTES = 16 << 20  # src/database/shard_group.h LOG_BYTES (16 * COMMAND_ENTRY_BYTES)
TOTAL = LOG_BYTES * 5 // 2  # past twice the bound
DOC_BYTES = 192 << 10  # random bytes per document, 256 KiB of base64
WRITE_SECONDS = 30.0  # a document write's client timeout; the turn's own timeout is 30 s
REQUEST_SECONDS = 8.0  # the request's budget (request_budget, src/cluster/deadline.h): no write stalls past it
STREAM_SECONDS = 4.0  # the stream's pace (10 MiB/s), the test's fastest upload
SETTLE_SECONDS = 2.0  # before the stream: the root's notices of the index's last record change reach every node
NEXT_SECONDS = 25.0  # the write after: served in its turn, before the turn's 30 s timeout answers 503
READ_SECONDS = 30.0  # a copy's read back of an acknowledged write
WINDOW = 4 << 20  # consensus's Flow::window_bytes (types.h): at most this much received and not yet applied
RETAINED = LOG_BYTES // 2 + WINDOW  # a copy's log after the run: owed at half, cut before it fills
PEAK = LOG_BYTES - WINDOW  # the follower's most applied past a cut past which it may refuse an append for capacity
DEADLINE = 20 * 60  # the whole run, in seconds, under the job's 30 minutes
AUTOCOMMIT_DELAY_MS = 45000  # moved: past A's stop, the new lead, A's resume and the others' stop
SKIPPED_HOLD_MS = (
    5000  # moved: a skipped commit flight's hold (XAPIAND_SKIPPED_FLIGHT_HOLD_MS), the second FLUSH's window
)
FOLLOW_SECONDS = 6.0  # moved: A, resumed, hears the new leader before the others stop
MOVED_ATTEMPTS = 5  # moved: runs until one reaches D1's path
# moved: the RESTORE's documents, one entry each of about 800 KB (the text's terms add half): all but the last
# entry stay under half the bound, so no proposal in the turn sees it owed, and the last entry's apply passes half.
RESTORE_DOC_BYTES = 400 << 10
RESTORE_DOCS = 11


class Deadline(Exception):
    pass


SHARDS: dict[str, tuple[list[str], str]] = {}  # each case's index: its copies' names and its leader's
CLOSES = re.compile(
    r"The index \S*{index}\S* closes its group with (\d+) bytes and (\d+) entries applied past its last checkpoint "
    r"\(at most (\d+) bytes\)"
)
FAILS = "XAPIAND_OWED_CHECKPOINT_FAILS_ONCE"  # failed: the first owed checkpoint's turn per node fails, non-busy
EMPTIES = "XAPIAND_OWED_PIN_EMPTY_ONCE"  # unpinned: the first owed autocommit's pin per node answers empty
FLUSH_SECONDS = 20.0  # moved: the FLUSH at A, its barrier refused with no leader
REACHED_SECONDS = 30.0  # moved: from the autocommit's turn at A to its owed checkpoint's notice


def expired(signum: int, frame: object) -> None:
    raise Deadline(f"the run passed its {DEADLINE} s deadline")


def put_doc(port: int, path: str, body: str, seconds: float) -> tuple[int, str, float]:
    """PUT a JSON document: the status (0 for no answer in `seconds`), the body's head and the seconds it took."""
    began = time.monotonic()
    try:
        status, _, text = t.http_put(port, path, body, timeout=seconds)
    except (TimeoutError, OSError) as e:
        status, text = 0, f"{type(e).__name__}: {e}"
    return status, text[:200], time.monotonic() - began


def get(port: int, path: str, accept: str, seconds: float = 10.0) -> tuple[int, bytes]:
    """GET `path` at `port`: the status (0 for no answer) and the body."""
    request = urllib.request.Request(f"http://127.0.0.1:{port}{path}", headers={"Accept": accept})
    try:
        with urllib.request.urlopen(request, timeout=seconds) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()
    except (TimeoutError, OSError) as e:
        return 0, f"{type(e).__name__}: {e}".encode()


def read_back(p: t.Process, path: str, accept: str, good: object) -> tuple[bool, str]:
    """Whether `p` answers GET `path` 200 with a body `good` accepts within READ_SECONDS; the last answer."""
    got: tuple[int, bytes] = (0, b"")

    def read() -> bool:
        nonlocal got
        got = get(p.http, path, accept)
        return got[0] == 200 and good(got[1])  # type: ignore[operator]

    ok = t.until(read, READ_SECONDS, 0.25)
    return ok, f"{got[0]}: {got[1][:120]!r}"


def put_streamed(port: int, path: str, size: int, seconds: float, block: bytes) -> tuple[int, str, float, float]:
    """PUT `size` bytes of `block` repeated as a blob, paced over `seconds`: the status (0 for a broken or timed out
    call), the body's head, the seconds it took and the seconds from its body's end to its answer."""
    began, sent, ended = time.monotonic(), 0, 0.0
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=seconds + WRITE_SECONDS)
    try:
        conn.putrequest("PUT", path)
        conn.putheader("Content-Type", "application/octet-stream")
        conn.putheader("Content-Length", str(size))
        conn.endheaders()
        while sent < size:
            n = min(len(block), size - sent)
            conn.send(block[:n])
            sent += n
            ahead = began + seconds * sent / size - time.monotonic()
            if ahead > 0:
                time.sleep(ahead)
        ended = time.monotonic()
        r = conn.getresponse()
        now = time.monotonic()
        return r.status, r.read().decode(errors="replace")[:200], now - began, now - ended
    except (TimeoutError, OSError) as e:
        now = time.monotonic()
        return 0, f"{type(e).__name__}: {e} ({sent} bytes sent)", now - began, now - (ended or now)
    finally:
        conn.close()


def shard_of(nodes: list[t.Process], index: str) -> tuple[list[t.Process], t.Process | None]:
    """The two nodes holding `index`'s copies and the one leading its group (None when the logs name none)."""
    holders = t.group_holders(nodes, index)
    copies = [p for p in nodes if p.name in holders]
    terms = {name: term for name, term in t.led_terms(nodes, index).items() if name in holders}
    leader = next((p for p in copies if terms and p.name == max(terms, key=lambda n: terms[n])), None)
    return copies, leader


def create(nodes: list[t.Process], index: str, count: int = 2) -> tuple[list[t.Process], t.Process | None]:
    """`index` with one shard at `count` copies, a first write landed so its leader ran its ready point."""
    settings = f'{{"_settings":{{"number_of_shards":1,"number_of_replicas":{count - 1}}}}}'
    st, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{index}/", settings), 30.0)
    t.check(200 <= st < 300, f"{index}: created ({st} {body[:160]})")
    st, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{index}/warm", '{"x": 1}'), 60.0)
    t.check(200 <= st < 300, f"{index}: its first write lands ({st} {body[:160]})")
    t.until(lambda: shard_of(nodes, index)[1] is not None, 10.0, 0.1)
    copies, leader = shard_of(nodes, index)
    t.check(len(copies) == count, f"{index}: {count} copies ({[p.name for p in copies]})")
    markers = t.group_holders(nodes, index)
    voters = {m[4] for m in markers.values()}
    t.check(
        len(voters) == 1 and all(len(v) == count and all(m[3] in v for m in markers.values()) for v in voters),
        f"{index}: every copy is a voter of its group (members {[m[3] for m in markers.values()]}, voters {voters})",
    )
    t.check(leader is not None, f"{index}: a copy's log names it leading the group")
    print(f"  {index}: copies {[p.name for p in copies]}, leader {leader.name if leader else None}", flush=True)
    if leader is not None:
        # A write at the leader itself until one lands: its route serves it in place from here (a fresh lead may
        # first answer 503 not_leader naming itself, with Retry-After).
        st, body = t.landed(lambda: t.http_put(leader.http, f"/{index}/warm", '{"x": 1}'), 60.0)
        t.check(200 <= st < 300, f"{index}: a write at its leader lands ({st} {body[:160]})")
        SHARDS[index] = ([p.name for p in copies], leader.name)
    return copies, leader


def logs_bounded(nodes: list[t.Process]) -> None:
    """Once the nodes stopped: each copy's close notice shows its log cut (RETAINED), the follower's never full (PEAK)."""
    for index, (copies, leader) in SHARDS.items():
        pattern = re.compile(CLOSES.pattern.format(index=re.escape(index)))
        for p in nodes:
            if p.name not in copies:
                continue
            closes = [tuple(int(x) for x in m) for m in pattern.findall(p.text())]
            role = "leader" if p.name == leader else "follower"
            if not t.check(bool(closes), f"{index}: {p.name} ({role}) notes the log its group closes with"):
                continue
            retained, entries, _ = closes[-1]
            t.check(
                retained <= RETAINED,
                f"{index}: {p.name} ({role}) closes with {retained} bytes ({entries} entries) "
                f"applied past its last checkpoint, at most {RETAINED}",
            )
            if role == "follower":
                peak = max(c[2] for c in closes)
                past = "past it: it may have refused appends for capacity" if peak > PEAK else "under it"
                print(f"  {index}: {p.name} (follower) applied at most {peak} bytes past a cut; PEAK {PEAK}, {past}")


def next_write(index: str, leader: t.Process) -> None:
    """The write after the bulk: served in its turn."""
    st, text, took = put_doc(leader.http, f"/{index}/after", '{"x": 2}', NEXT_SECONDS + 10.0)
    t.check(
        200 <= st < 300 and took < NEXT_SECONDS,
        f"{index}: the next write is served in its turn ({st} in {took:.1f} s: {text})",
    )


def documents(nodes: list[t.Process]) -> None:
    index = "docs"
    copies, leader = create(nodes, index)
    if leader is None:
        return
    count = TOTAL // (DOC_BYTES * 4 // 3)
    texts: dict[str, str] = {}
    began = time.monotonic()
    for i in range(count):
        text = base64.b64encode(os.urandom(DOC_BYTES)).decode()
        st, said, took = put_doc(leader.http, f"/{index}/d{i}", json.dumps({"text": text}), WRITE_SECONDS)
        if not (200 <= st < 300 and took < REQUEST_SECONDS):
            t.check(
                False,
                f"{index}: document {i} of {count} ({i * DOC_BYTES * 4 // 3 >> 20} MiB in) answers {st} in {took:.1f} s, "
                f"within {REQUEST_SECONDS:g} s: {said}",
            )
            if 200 <= st < 300:
                texts[f"d{i}"] = text
            break
        texts[f"d{i}"] = text
    else:
        t.check(
            True,
            f"{index}: {count} documents ({count * DOC_BYTES * 4 // 3 >> 20} MiB) acknowledged in {time.monotonic() - began:.1f} s, "
            f"each within {REQUEST_SECONDS:g} s",
        )
    next_write(index, leader)
    for p in copies:
        missed = []
        for name, text in texts.items():
            head = text[:64].encode()
            ok, said = read_back(p, f"/{index}/{name}", "application/json", lambda body, head=head: head in body)
            if not ok:
                missed.append(f"{name} ({said})")
                if len(missed) == 3:
                    break
        t.check(not missed, f"{index}: {p.name} reads back the {len(texts)} acknowledged documents (missed: {missed})")


def stream(nodes: list[t.Process]) -> None:
    index = "stream"
    copies, leader = create(nodes, index)
    if leader is None:
        return
    # A notice of the record's change that reaches the leader after its last read erases the record it cached, and the
    # stream's reads after its body then ask the root with the request's deadline, which runs from its arrival and
    # counts the upload (request-deadline's A9); the leader's write after the notices caches it again.
    time.sleep(SETTLE_SECONDS)
    st, body = t.landed(lambda: t.http_put(leader.http, f"/{index}/warm", '{"x": 1}'), 60.0)
    t.check(200 <= st < 300, f"{index}: a write at its leader lands after the record's notices ({st} {body[:160]})")
    block = hashlib.sha256(index.encode()).digest() * (1 << 11)  # 64 KiB
    st, said, took, after = put_streamed(leader.http, f"/{index}/big", TOTAL, STREAM_SECONDS, block)
    t.check(
        200 <= st < 300 and after < REQUEST_SECONDS,
        f"{index}: a {TOTAL >> 20} MiB stream answers {st} in {took:.1f} s, {after:.1f} s after its body, "
        f"within {REQUEST_SECONDS:g} s: {said}",
    )
    next_write(index, leader)
    if not 200 <= st < 300:
        return
    digest = hashlib.sha256(block * (TOTAL // len(block))).hexdigest()
    for p in copies:
        ok, said = read_back(
            p,
            f"/{index}/big",
            "application/octet-stream",
            lambda body: len(body) == TOTAL and hashlib.sha256(body).hexdigest() == digest,
        )
        t.check(ok, f"{index}: {p.name} reads back the blob, {TOTAL} bytes ({said[:60]})")


def start(binary: str, root: Path, nodes: list[t.Process], extra: tuple[str, ...] = ()) -> bool:
    """Three nodes in `nodes`, each with `extra` arguments, the root grown to three voters: whether they are."""
    port1 = t.free_port()
    nodes.append(t.Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast", "-v", "-v", *extra]))
    if not t.check(nodes[0].ready(), "node1 ready"):
        return False
    token = nodes[0].create("--uses", "3")
    for i in (2, 3):
        args = [
            "--cluster-port",
            str(t.free_port()),
            "--seed",
            f"127.0.0.1:{port1}",
            "--no-multicast",
            "-v",
            "-v",
            *extra,
        ]
        nodes.append(t.Process(binary, root, f"node{i}", args, token=token))
    if not all(t.check(p.ready(), f"{p.name} ready") for p in nodes[1:]):
        return False
    return t.check(t.root_grown(nodes, 3, 60.0), "the root grows to three voters")


def test_replica_checkpoint(binary: str, root: Path, cases: tuple = (documents, stream)) -> list[t.Process]:
    signal.signal(signal.SIGALRM, expired)
    signal.alarm(DEADLINE)
    nodes: list[t.Process] = []
    try:
        if not start(binary, root, nodes):
            return
        for case in cases:
            try:
                case(nodes)
            except Deadline:
                raise
            except Exception as e:  # noqa: BLE001 -- a case that raises fails as one that checks
                traceback.print_exc()
                t.check(False, f"{case.__name__} raised {type(e).__name__}: {e}")
    except Deadline as e:
        t.check(False, str(e))
    finally:
        signal.alarm(0)
        for p in nodes:
            p.stop()
    logs_bounded(nodes)  # after the stop: each group's close notes its log
    return nodes


def switched(binary: str, root: Path, switch: str, cases: tuple, notice: str, what: str) -> None:
    """A2's `cases` with the test switch `switch` set at every node, then a check that the stream's follower logged
    `notice` (the switch fired there)."""
    os.environ[switch] = "1"  # every node's, from its start
    try:
        nodes = test_replica_checkpoint(binary, root, cases)
    finally:
        os.environ.pop(switch, None)
    copies, leader = SHARDS.get("stream", ([], ""))
    follower = next((name for name in copies if name != leader), None)
    p = next((p for p in nodes if p.name == follower), None)
    t.check(
        p is not None and bool(re.search(notice, p.text())),
        f"stream: the follower {follower}'s {what} (the switch {switch})",
    )


def test_failed(binary: str, root: Path) -> None:
    """Review C1: the first owed checkpoint's turn at each node fails once, non-busy, and A2's cases still pass: the
    autocommit's end owes it again on the debounce. The stream runs first, so the failure meets the case that makes no
    merges (a merge's commit would pay the owed checkpoint without the fix)."""
    notice = r"Autocommit of \S*stream\S* failed after .*The owed checkpoint fails once"
    switched(binary, root, FAILS, (stream, documents), notice, "first owed checkpoint failed")


def test_unpinned(binary: str, root: Path) -> None:
    """Design check D9: the first owed autocommit's pin at each node answers empty once, and A2's stream case still
    passes: the empty-pin end settles the attempt as failed on the group still open and owes it again on the debounce.
    The stream makes no merges, so nothing else pays the owed checkpoint without the fix."""
    notice = r"Autocommit of \S*stream\S* finds its pin empty"
    switched(binary, root, EMPTIES, (stream,), notice, "first owed autocommit found its pin empty")


def moved_attempt(binary: str, root: Path) -> bool | None:
    """One run of the moved case in its own cluster under `root`: whether it passed its checks, or None when A's owed
    checkpoint found nothing unapplied (a turn at A cleared it while a leader was up), which reaches no D1 path."""
    nodes: list[t.Process] = []
    stopped: list[t.Process] = []
    index = "moved"
    try:
        if not start(binary, root, nodes, ("--admin-commands",)):  # the FLUSH
            return False
        copies, a = create(nodes, index, 3)
        if a is None:
            return False
        others = [p for p in copies if p is not a]
        count = RESTORE_DOCS
        docs = [
            {"_id": f"r{i}", "text": base64.b64encode(os.urandom(RESTORE_DOC_BYTES)).decode()} for i in range(count)
        ]
        st, _, text = t.http_put(a.http, f"/{index}/?ack=none", json.dumps(docs), WRITE_SECONDS, method="RESTORE")
        if not t.check(
            200 <= st < 300, f"{index}: a RESTORE at ack=none of {count} documents at {a.name} ({st} {text[:160]})"
        ):
            return False
        owes = re.compile(rf"The index \S*{index}\S* owes a checkpoint")
        if not t.check(t.until(lambda: bool(owes.search(a.text())), 10.0, 0.1), f"{index}: {a.name} owes a checkpoint"):
            return False
        mark = len(a.text())  # before A's owed autocommit can end: it waits AUTOCOMMIT_DELAY_MS from the owe
        term = t.led_terms(nodes, index).get(a.name, 0)
        # A stopped: the others elect once its node is gone (the transport's dead_after, 5 s) and a write lands there.
        # The write waits for A's down: one forwarded to A before stays in A's socket, and A serves it at its resume in
        # a turn whose barrier passes at the new leader, clearing what D1 needs. Not always: a later one may reach it.
        aid = re.search(r"cluster: node (\d+) of cluster", a.text())
        down = re.compile(rf"cluster: node {aid.group(1) if aid else '-'} suspect -> down")
        marks = {p.name: len(p.text()) for p in others}
        a.process.send_signal(signal.SIGSTOP)
        stopped.append(a)
        if not t.check(
            t.until(lambda: any(down.search(p.text()[marks[p.name] :]) for p in others), 30.0, 0.1),
            f"{index}: the others note {a.name} down before the write that moves the lead",
        ):
            return False
        st, body = t.landed(lambda: t.http_put(others[0].http, f"/{index}/moved", '{"x": 3}', timeout=10.0), 30.0)
        terms = t.led_terms(nodes, index)
        lead = max((p for p in others), key=lambda p: terms.get(p.name, 0))
        if not t.check(
            200 <= st < 300 and terms.get(lead.name, 0) > term,
            f"{index}: the lead moves from {a.name} (a write {st} {body[:120]}; terms {terms}, {a.name} led {term})",
        ):
            return False
        # A resumed hears the new leader's term and follows it; then the others stop, and A is alone.
        a.process.send_signal(signal.SIGCONT)
        stopped.remove(a)
        time.sleep(FOLLOW_SECONDS)
        for p in others:
            p.process.send_signal(signal.SIGSTOP)
            stopped.append(p)
        done = re.compile(rf"The index \S*{index}\S* checkpointed what it owed: \d+ bytes applied past it(.*)")
        reached = re.compile(
            rf"The index \S*{index}\S* takes its autocommit's turn with an ack=none write unapplied, "
            r"at a replica that does not lead"
        )
        refused = re.compile(rf"The index \S*{index}\S* could not apply an ack=none write before its turn")
        # D12: a request's commit at A (a FLUSH: a COMMIT is relayed to the leader) keeps the ack=none barrier.
        before = len(a.text())
        try:
            st, _, text = t.http_put(a.http, "/?databases", "", FLUSH_SECONDS, method="FLUSH")
        except OSError as e:  # urllib's URLError and timeouts
            st, text = 0, f"{type(e).__name__}: {e}"
        t.until(lambda: bool(refused.search(a.text()[before:])), 5.0, 0.1)  # the log is written behind the answer
        during = a.text()[before:]
        no = refused.search(during)
        early = reached.search(during)
        if (
            reached.search(a.text()[mark:before])
            or done.search(a.text()[mark:before])
            or (early and (not no or early.start() < no.start()))
        ):
            # Design check D16: an autocommit whose delay ends during the FLUSH's barrier wait is not the FLUSH's.
            print(
                f"  {index}: {a.name}'s autocommit took its turn before the FLUSH's refusal: this attempt reaches no D12 path"
            )
            return None
        own = done.search(during)
        if not no and own and "its ack=none barrier skipped" not in own.group(1):
            # The FLUSH's turn found nothing unapplied (a turn at A cleared it while a leader was up): its checkpoint
            # took no barrier and skipped none, so it reaches neither D12's path nor D1's.
            print(f"  {index}: the FLUSH's turn at {a.name} found nothing unapplied: this attempt reaches no D12 path")
            return None
        t.check(
            bool(no) and not done.search(during[: no.start()]),
            f"{index}: a FLUSH at {a.name}, which does not lead, keeps the ack=none barrier: refused, it checkpoints "
            f"nothing ({st} {text[:120]})",
        )
        # D1's path: the autocommit's turn at A with the ack=none write unapplied, noted before the barrier's skip.
        t.until(
            lambda: bool(reached.search(a.text()[mark:]) or done.search(a.text()[mark:])),
            AUTOCOMMIT_DELAY_MS / 1000 + 20.0,
            0.25,
        )
        if not reached.search(a.text()[mark:]):
            print(f"  {index}: {a.name}'s autocommit found nothing unapplied: this attempt reaches no D1 path")
            return None
        t.check(True, f"{index}: {a.name}'s autocommit takes its turn with the ack=none write unapplied, not leading")
        # D15: a FLUSH issued while that autocommit's flight, its barrier skipped, is held (SKIPPED_HOLD_MS) does not join
        # it: it takes its own turn once the flight ends, and the barrier refuses it there.
        held = re.compile(rf"The index \S*{index}\S* holds its skipped commit flight")
        turn = reached.search(a.text()[mark:])
        after = mark + (turn.end() if turn else 0)
        t.until(lambda: bool(held.search(a.text()[mark:]) or refused.search(a.text()[after:])), 10.0, 0.1)
        if not held.search(a.text()[mark:]):
            # The turn took the barrier, refused (no D1): no flight skipped it, and D1's check below decides.
            print(f"  {index}: {a.name}'s autocommit's turn skipped no barrier: no skipped flight to join")
        else:
            again = len(a.text())
            if done.search(a.text()[mark:again]):
                print(
                    f"  {index}: {a.name}'s skipped flight ended before the second FLUSH: this attempt reaches no D15 path"
                )
                return None
            try:
                st, _, text = t.http_put(
                    a.http, "/?databases", "", FLUSH_SECONDS + SKIPPED_HOLD_MS / 1000, method="FLUSH"
                )
            except OSError as e:
                st, text = 0, f"{type(e).__name__}: {e}"
            t.until(lambda: bool(refused.search(a.text()[again:])), 5.0, 0.1)
            t.check(
                bool(refused.search(a.text()[again:])),
                f"{index}: a FLUSH during {a.name}'s skipped flight does not join it: its own turn's barrier refuses it "
                f"({st} {text[:120]})",
            )
        if not t.check(
            t.until(lambda: bool(done.search(a.text()[mark:])), REACHED_SECONDS, 0.25),
            f"{index}: {a.name}, the ex-leader alone, completes its owed checkpoint with {[p.name for p in others]} stopped",
        ):
            return False
        t.check(
            "its ack=none barrier skipped" in done.search(a.text()[mark:]).group(1),
            f"{index}: {a.name}'s owed checkpoint skips the ack=none barrier, its write unapplied",
        )
        a.stop()  # with the others stopped: its close notes the log the checkpoint left
        closes = re.compile(CLOSES.pattern.format(index=re.escape(index)))
        found = [tuple(int(x) for x in m) for m in closes.findall(a.text())]
        if not t.check(bool(found), f"{index}: {a.name} notes the log its group closes with"):
            return False
        retained, entries, peak = found[-1]
        return t.check(
            retained < LOG_BYTES // 2,
            f"{index}: {a.name} closes with {retained} bytes ({entries} entries; peak {peak}) applied past its last "
            f"checkpoint, under half the bound ({LOG_BYTES // 2})",
        )
    finally:
        for p in stopped:
            p.process.send_signal(signal.SIGCONT)
        for p in nodes:
            p.stop()


def test_moved(binary: str, root: Path) -> None:
    """Design check D1: after an ack=none RESTORE the lead moves, and the ex-leader completes an owed checkpoint with
    the other copies stopped. Three copies: two alone elect, and the ex-leader then learns it no longer leads. An
    attempt that reaches no D1 path runs again in a new cluster, MOVED_ATTEMPTS at most."""
    signal.signal(signal.SIGALRM, expired)
    signal.alarm(DEADLINE)
    os.environ["XAPIAND_AUTOCOMMIT_DELAY_MS"] = str(AUTOCOMMIT_DELAY_MS)  # every node's, from its start
    os.environ["XAPIAND_SKIPPED_FLIGHT_HOLD_MS"] = str(SKIPPED_HOLD_MS)
    try:
        for attempt in range(1, MOVED_ATTEMPTS + 1):
            where = root / f"attempt{attempt}"
            where.mkdir()
            if moved_attempt(binary, where) is not None:
                return
        t.check(False, f"moved: none of {MOVED_ATTEMPTS} attempts reaches D1's path (an unapplied write at A)")
    except Deadline as e:
        t.check(False, str(e))
    finally:
        signal.alarm(0)
        os.environ.pop("XAPIAND_AUTOCOMMIT_DELAY_MS", None)
        os.environ.pop("XAPIAND_SKIPPED_FLIGHT_HOLD_MS", None)


def main() -> int:
    binary = sys.argv[1]
    args = sys.argv[2:]
    case, label = test_replica_checkpoint, "replica_checkpoint"
    if args[:1] == ["moved"]:
        case, label, args = test_moved, "replica_checkpoint_moved", args[1:]
    elif args[:1] == ["failed"]:
        case, label, args = test_failed, "replica_checkpoint_failed", args[1:]
    elif args[:1] == ["unpinned"]:
        case, label, args = test_unpinned, "replica_checkpoint_unpinned", args[1:]

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"{label}.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(root, partial(t.run_case, case, binary, label, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, args)


if __name__ == "__main__":
    sys.exit(main())
