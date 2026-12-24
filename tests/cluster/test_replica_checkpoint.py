#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""Every replica of a replicated shard checkpoints, so its log stays bounded and writes never stall
(docs/mechanisms/shard-checkpoint.md).

Three nodes, two indexes of one shard at two copies each. Into each, past 2.5 times the log's bound
(LOG_BYTES, 16 MiB, src/database/shard_group.h), at the shard's leader:

documents  160 documents of 192 KiB of random bytes (base64), each in its turn at quorum, each answered
           2xx within WRITE_SECONDS
stream     a 40 MiB blob streamed over STREAM_SECONDS, answered 2xx

then one small write, served in its turn (2xx within NEXT_SECONDS, under the turn's 30 s timeout), and every
acknowledged write read back at both copies. A replica that does not lead and never checkpoints fills its log
after about 16 MiB applied: it refuses every append, the leader's writes and reads wait for it, and the next
write answers 503 when its turn does not come. Every call has a deadline, and the whole run has DEADLINE.

Once the nodes stop, each copy's close notice (src/database/shard_group.cc, closes_notice) gives its log: what
applied past its last checkpoint is at most half the bound plus consensus's window (RETAINED), and the follower's
most since its open (its peak) stayed under the bound less the window (PEAK), so its log never filled and it
refused no append for capacity (consensus refuses one only past the bound, with at most the window unapplied).

  test_replica_checkpoint.py XAPIAND_BINARY [ROUNDS [HOGS]]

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
WRITE_SECONDS = 30.0  # a document write's answer; the turn's own timeout is 30 s
# The stream's pace (5 MiB/s). It outlasts the request's budget (request_budget, 8 s, src/cluster/deadline.h), whose one
# deadline runs from the request's arrival, so the reads after its body find the root's record only in the node's cache.
STREAM_SECONDS = 8.0
SETTLE_SECONDS = 2.0  # before the stream: the root's notices of the index's last record change reach every node
NEXT_SECONDS = 25.0  # the write after: served in its turn, before the turn's 30 s timeout answers 503
READ_SECONDS = 30.0  # a copy's read back of an acknowledged write
WINDOW = 4 << 20  # consensus's Flow::window_bytes (types.h): at most this much received and not yet applied
RETAINED = LOG_BYTES // 2 + WINDOW  # a copy's log after the run: owed at half, cut before it fills
PEAK = LOG_BYTES - WINDOW  # the follower's most applied past a cut: the bound less the window, so it never filled
DEADLINE = 20 * 60  # the whole run, in seconds, under the job's 30 minutes


class Deadline(Exception):
    pass


SHARDS: dict[str, tuple[list[str], str]] = {}  # each case's index: its copies' names and its leader's
CLOSES = re.compile(
    r"The index \S*{index}\S* closes its group with (\d+) bytes and (\d+) entries applied past its last checkpoint "
    r"\(at most (\d+) bytes\), (\d+) entries in its log"
)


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


def put_streamed(port: int, path: str, size: int, seconds: float, block: bytes) -> tuple[int, str, float]:
    """PUT `size` bytes of `block` repeated as a blob, paced over `seconds`: the status (0 for a broken or timed out
    call), the body's head and the seconds it took."""
    began, sent = time.monotonic(), 0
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
        r = conn.getresponse()
        return r.status, r.read().decode(errors="replace")[:200], time.monotonic() - began
    except (TimeoutError, OSError) as e:
        return 0, f"{type(e).__name__}: {e} ({sent} bytes sent)", time.monotonic() - began
    finally:
        conn.close()


def shard_of(nodes: list[t.Process], index: str) -> tuple[list[t.Process], t.Process | None]:
    """The two nodes holding `index`'s copies and the one leading its group (None when the logs name none)."""
    holders = t.group_holders(nodes, index)
    copies = [p for p in nodes if p.name in holders]
    terms = {name: term for name, term in t.led_terms(nodes, index).items() if name in holders}
    leader = next((p for p in copies if terms and p.name == max(terms, key=lambda n: terms[n])), None)
    return copies, leader


def create(nodes: list[t.Process], index: str) -> tuple[list[t.Process], t.Process | None]:
    """`index` with one shard at two copies, a first write landed so its leader ran its ready point."""
    st, body = t.landed(
        lambda: t.http_put(nodes[0].http, f"/{index}/", '{"_settings":{"number_of_shards":1,"number_of_replicas":1}}'),
        30.0,
    )
    t.check(200 <= st < 300, f"{index}: created ({st} {body[:160]})")
    st, body = t.landed(lambda: t.http_put(nodes[0].http, f"/{index}/warm", '{"x": 1}'), 60.0)
    t.check(200 <= st < 300, f"{index}: its first write lands ({st} {body[:160]})")
    t.until(lambda: shard_of(nodes, index)[1] is not None, 10.0, 0.1)
    copies, leader = shard_of(nodes, index)
    t.check(len(copies) == 2, f"{index}: two copies ({[p.name for p in copies]})")
    markers = t.group_holders(nodes, index)
    voters = {m[4] for m in markers.values()}
    t.check(
        len(voters) == 1 and all(len(v) == 2 and all(m[3] in v for m in markers.values()) for v in voters),
        f"{index}: both copies are voters of its group (members {[m[3] for m in markers.values()]}, voters {voters})",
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
            retained, entries, _, logged = closes[-1]
            t.check(
                retained <= RETAINED,
                f"{index}: {p.name} ({role}) closes with {retained} bytes ({entries} entries; {logged} in consensus's log) "
                f"applied past its last checkpoint, at most {RETAINED}",
            )
            if role == "follower":
                peak = max(c[2] for c in closes)
                t.check(
                    peak <= PEAK, f"{index}: {p.name} (follower) applied at most {peak} bytes past a cut, under {PEAK}"
                )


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
        if not (200 <= st < 300):
            t.check(
                False,
                f"{index}: document {i} of {count} ({i * DOC_BYTES * 4 // 3 >> 20} MiB in) answers {st} in {took:.1f} s: {said}",
            )
            break
        texts[f"d{i}"] = text
    else:
        t.check(
            True,
            f"{index}: {count} documents ({count * DOC_BYTES * 4 // 3 >> 20} MiB) acknowledged in {time.monotonic() - began:.1f} s",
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
    # stream's reads after its body then ask the root again; the leader's write after the notices caches it again.
    time.sleep(SETTLE_SECONDS)
    st, body = t.landed(lambda: t.http_put(leader.http, f"/{index}/warm", '{"x": 1}'), 60.0)
    t.check(200 <= st < 300, f"{index}: a write at its leader lands after the record's notices ({st} {body[:160]})")
    block = hashlib.sha256(index.encode()).digest() * (1 << 11)  # 64 KiB
    st, said, took = put_streamed(leader.http, f"/{index}/big", TOTAL, STREAM_SECONDS, block)
    t.check(200 <= st < 300, f"{index}: a {TOTAL >> 20} MiB stream answers {st} in {took:.1f} s: {said}")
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


def test_replica_checkpoint(binary: str, root: Path) -> None:
    signal.signal(signal.SIGALRM, expired)
    signal.alarm(DEADLINE)
    port1 = t.free_port()
    nodes = [t.Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast", "-v", "-v"])]
    try:
        if not t.check(nodes[0].ready(), "node1 ready"):
            return
        token = nodes[0].create("--uses", "3")
        for i in (2, 3):
            nodes.append(
                t.Process(
                    binary,
                    root,
                    f"node{i}",
                    [
                        "--cluster-port",
                        str(t.free_port()),
                        "--seed",
                        f"127.0.0.1:{port1}",
                        "--no-multicast",
                        "-v",
                        "-v",
                    ],
                    token=token,
                )
            )
        if not all(t.check(p.ready(), f"{p.name} ready") for p in nodes[1:]):
            return
        if not t.check(t.root_grown(nodes, 3, 60.0), "the root grows to three voters"):
            return
        for case in (documents, stream):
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


def main() -> int:
    binary = sys.argv[1]

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix="replica_checkpoint.", dir=os.getcwd()))
        try:
            return spawn_user.as_node_user(
                root, partial(t.run_case, test_replica_checkpoint, binary, "replica_checkpoint", root)
            )
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:  # set, a probe keeps every directory and log
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
