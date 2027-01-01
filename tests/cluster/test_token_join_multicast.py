#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""A token join with no --seed takes its seeds from the members' multicast announcements
(docs/mechanisms/cluster-discovery.md; src/cluster/identity.cc join_cluster, src/cluster/seed_listen.h).

join     three processes announce on loopback; a fourth with a token and no --seed joins, as the cluster's node,
         and serves a write that every node reads back
off      no --seed and --no-multicast exits at once "no seed to ask"; multicast on where no member announces, and
         where multicast is unavailable (an interface no device has), each exits "no seed to ask" within the join's
         limit, the wait named every round
forged   a forger announces the token's cluster at a port no member serves and at another cluster's member: the
         joiner asks each, skips both, and holds only its join key meanwhile; a member that announces later is joined
         through, and no forged port reaches the joined node's files

Every process announces and listens on loopback alone, at TTL 0, on a port this run holds
(XAPIAND_CLUSTER_MULTICAST, a test build's switch). A host whose loopback carries no multicast skips (77), a failure
where CI or XAPIAND_MULTICAST_REQUIRE is set.

  test_token_join_multicast.py XAPIAND_BINARY CASE [ROUNDS [HOGS]]
"""

from __future__ import annotations

import math
import os
import re
import secrets
import shutil
import socket
import struct
import sys
import tempfile
import threading
import time
from collections.abc import Callable
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_cluster_process as tcp  # the process harness: Process, check, until, run_case

check, until, Process, free_port = tcp.check, tcp.until, tcp.Process, tcp.free_port

GROUP = "239.192.168.1"  # SeedOptions' group; the port is this run's own
LOOPBACK = "127.0.0.1"
JOINED = re.compile(r"joined cluster ([0-9a-f]{32}) as node (\d+)")
SKIPPED = re.compile(r"multicast seed skipped: 127\.0\.0\.1:(\d+): ")


def state(p: tcp.Process) -> Path:
    return p.data / ".xapiand" / "cluster"


def cluster_id(p: tcp.Process) -> str:
    m = tcp.CLUSTER_ID.search(p.text())
    return m.group(1) if m else ""


def hold_port() -> socket.socket:
    """A UDP port on loopback held for the run: the group's receivers bind GROUP, so this socket hears nothing."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((LOOPBACK, 0))
    return s


def loopback_multicast(port: int) -> str:
    """Empty when a datagram sent to the group on loopback at TTL 0 is heard there; else why not."""
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        if hasattr(socket, "SO_REUSEPORT"):
            rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
        rx.bind((GROUP, port))
        rx.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton(GROUP) + socket.inet_aton(LOOPBACK))
        rx.settimeout(2.0)
        tx.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(LOOPBACK))
        tx.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 0)
        tx.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        probe = secrets.token_bytes(16)
        tx.sendto(probe, (GROUP, port))
        while True:
            data, _ = rx.recvfrom(64)
            if data == probe:
                return ""
    except OSError as e:
        return f"loopback multicast: {e}"
    finally:
        rx.close()
        tx.close()


def announcement(cluster: str, port: int) -> bytes:
    """A DTSD0001 datagram announcing service `xapiand` at `port` for `cluster` (32 hex digits), a fresh sender."""
    name = b"xapiand"
    return (
        b"DTSD0001"
        + bytes.fromhex(cluster)
        + secrets.token_bytes(16)
        + bytes([1, len(name)])
        + name
        + struct.pack("<H", port)
    )


class Forger:
    """Announces `datagrams` to the group on loopback every 50 ms until stopped."""

    def __init__(self, port: int, datagrams: list[bytes]) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(LOOPBACK))
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 0)
        self.sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        self.port, self.datagrams, self.sent = port, datagrams, 0
        self.stopping = threading.Event()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self) -> None:
        while not self.stopping.is_set():
            for d in self.datagrams:
                self.sock.sendto(d, (GROUP, self.port))
                self.sent += 1
            self.stopping.wait(0.05)

    def stop(self) -> None:
        self.stopping.set()
        self.thread.join()
        self.sock.close()


def stop_all(nodes: list[tcp.Process]) -> None:
    """Stops every node still running, the last started first: each exits 0 on SIGTERM."""
    for p in reversed(nodes):
        if p.process.poll() is None:
            code = p.stop()
            check(code == 0, f"{p.name} exits 0 on SIGTERM ({code})")


def formed(nodes: list[tcp.Process], seconds: float = 30.0) -> bool:
    n = len(nodes)
    seen = re.compile(rf"cluster: directory version \d+, {n} members")
    return all(until(lambda p=p: bool(seen.search(p.text())), seconds) for p in nodes)


def test_join(binary: str, root: Path) -> None:
    """A2: the fourth node joins through the three members' announcements and serves a write."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1)])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and answers GET /")
        cid = cluster_id(one)
        token = one.create("--uses", "3")
        for i in (2, 3):
            nodes.append(
                Process(
                    binary,
                    root,
                    f"node{i}",
                    ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}"],
                    token=token,
                )
            )
        for p in nodes[1:]:
            check(p.ready(), f"{p.name} joins through --seed")
        check(formed(nodes), "the three apply a directory of three")
        asked = time.monotonic()
        four = Process(binary, root, "node4", ["--cluster-port", str(free_port())], token=token)
        nodes.append(four)
        check(four.ready(), "node4, a token and no --seed, joins and answers GET /")
        took = time.monotonic() - asked
        m = JOINED.search(four.text())
        check(
            m is not None and m.group(1) == cid,
            f"node4 logs its join to {cid} ({m.group(0) if m else 'none'}, {took:.1f} s)",
        )
        check("no seed to ask" not in four.text(), "node4 never gives up for want of a seed")
        check(
            (state(four) / "ca.pem").read_bytes() == (state(one) / "ca.pem").read_bytes(),
            "node4's ca.pem is the cluster's CA",
        )
        check(formed(nodes), "all four apply a directory of four")
        status, body = tcp.landed(
            lambda: tcp.http_put(four.http, "/mcast/", '{"_settings":{"number_of_shards":1,"number_of_replicas":3}}'),
            30.0,
        )
        check(status in (200, 201, 204), f"PUT /mcast/ at node4 answers {status} ({body[:200]})")
        status, body = tcp.landed(lambda: tcp.http_put(four.http, "/mcast/doc1", '{"x": 1}'), 30.0)
        check(status in (200, 201, 204), f"a write at node4 lands ({status} {body[:200]})")
        for p in nodes:
            ok, said = tcp.reads_back(p, "/mcast/doc1")
            check(ok, f"{p.name} reads node4's write back ({said})")
    finally:
        stop_all(nodes)


def gives_up(p: tcp.Process, limit: float, words: list[str], what: str) -> None:
    """`p` exits nonzero within `limit` and the host's slack, no identity saved but its join key, naming `words`."""
    asked = time.monotonic()
    code = p.exited(limit + 30.0)
    took = time.monotonic() - asked
    if code is None:
        p.stop()
    text = p.text()
    files: list[str] = sorted(f.name for f in state(p).iterdir()) if state(p).exists() else []
    check(code not in (None, 0), f"{what}: exits nonzero ({code}, {took:.1f} s)")
    check(
        limit <= took < limit + 15.0, f"{what}: after its limit of {limit:g} s, within the start's slack ({took:.1f} s)"
    )
    for w in words:
        check(w in text, f"{what}: names `{w}`")
    check("node.pem" not in files and "ca.pem" not in files, f"{what}: saves no certificate ({files})")


def test_off(binary: str, root: Path) -> None:
    """A2, A3: with no member heard, a join says so within its limit; with multicast off, at once."""
    port1 = free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(port1)])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds and announces")
        cid = cluster_id(one)
        token = one.create("--uses", "5")
        off = Process(binary, root, "off", ["--cluster-port", str(free_port()), "--no-multicast"], token=token)
        gives_up(off, 0.0, [f"joining {cid}: no seed to ask (no --seed, and multicast is off)"], "--no-multicast")

        os.environ["XAPIAND_CLUSTER_JOIN_LIMIT_MS"] = "3000"
        held = hold_port()  # no member announces at this port
        saved = os.environ["XAPIAND_CLUSTER_MULTICAST"]
        try:
            os.environ["XAPIAND_CLUSTER_MULTICAST"] = f"{LOOPBACK}:{held.getsockname()[1]}"
            quiet = Process(binary, root, "quiet", ["--cluster-port", str(free_port())], token=token)
            gives_up(
                quiet,
                3.0,
                [
                    f"joining {cid}: no seed to ask: multicast heard no member within 3 s",
                    f"waiting on cluster {cid}: multicast heard no member yet",
                ],
                "nothing heard",
            )
            # TEST-NET-1: no interface has it, so joining the group fails.
            os.environ["XAPIAND_CLUSTER_MULTICAST"] = f"192.0.2.1:{held.getsockname()[1]}"
            gone = Process(binary, root, "unavailable", ["--cluster-port", str(free_port())], token=token)
            gives_up(
                gone,
                3.0,
                [f"joining {cid}: no seed to ask: multicast heard no member within 3 s (multicast unavailable: "],
                "multicast unavailable",
            )
        finally:
            os.environ["XAPIAND_CLUSTER_MULTICAST"] = saved
            del os.environ["XAPIAND_CLUSTER_JOIN_LIMIT_MS"]
            held.close()
    finally:
        stop_all(nodes)


def test_forged(binary: str, root: Path) -> None:
    """A2, A3: forged announcements are asked, skipped, and leave nothing; the join completes from a member's."""
    port1 = free_port()
    quiet = ["--no-multicast"]
    one = Process(binary, root, "node1", ["--cluster-port", str(port1), *quiet])
    nodes = [one]
    forger: Forger | None = None
    try:
        check(one.ready(), "node1 founds, announcing nothing")
        cid = cluster_id(one)
        token = one.create("--uses", "3")
        nodes.append(
            Process(
                binary,
                root,
                "node2",
                ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}", *quiet],
                token=token,
            )
        )
        check(nodes[1].ready(), "node2 joins through --seed, announcing nothing")
        other_port = free_port()
        # Another cluster's founder, announcing its own cluster: the joiner's Seeds drops those.
        other = Process(binary, root, "other", ["--cluster-port", str(other_port)])
        nodes.append(other)
        check(other.ready(), "another cluster's founder runs")
        other.create()  # its cluster port opens
        check(cluster_id(other) not in ("", cid), "with another cluster id")
        dead = free_port()  # reserved by the harness, served by no one
        forger = Forger(
            int(os.environ["XAPIAND_CLUSTER_MULTICAST"].rsplit(":", 1)[1]),
            [announcement(cid, dead), announcement(cid, other_port)],
        )

        asked = time.monotonic()
        joiner = Process(binary, root, "joiner", ["--cluster-port", str(free_port())], token=token)
        nodes.append(joiner)

        def skipped() -> set[int]:
            return {int(p) for p in SKIPPED.findall(joiner.text())}

        check(
            until(lambda: {dead, other_port} <= skipped(), 20.0),
            f"the joiner asks and skips both forged seeds ({sorted(skipped())})",
        )
        text = joiner.text()
        check(re.search(rf"127\.0\.0\.1:{dead}: join: connect", text) is not None, "the dead port fails its connect")
        check(
            re.search(rf"127\.0\.0\.1:{other_port}: join: the member is another cluster's", text) is not None,
            "the other cluster's member is refused before the secret goes out",
        )
        check(joiner.process.poll() is None and "no seed to ask" not in text, "the joiner keeps listening")
        files = sorted(f.name for f in state(joiner).iterdir())
        check(files == ["node.key"], f"before a verified join its state holds its join key alone ({files})")
        time.sleep(3.0)
        per = {
            p: len(re.findall(rf"multicast seed skipped: 127\.0\.0\.1:{p}: ", joiner.text()))
            for p in (dead, other_port)
        }
        spent = time.monotonic() - asked
        # Seeds' backoff, 1 s doubling: the n-th ask of a target comes at least 2^(n-1) - 1 s after its first.
        most = 1 + int(math.log2(1.0 + spent))
        check(
            all(1 <= n <= most for n in per.values()),
            f"each forged seed is asked again only after its backoff: {per} in {spent:.1f} s (at most {most}), "
            f"{forger.sent} datagrams",
        )

        three = Process(
            binary, root, "node3", ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}"], token=token
        )
        nodes.append(three)
        check(three.ready(), "node3 joins through --seed and announces")
        check(joiner.ready(), "the joiner joins through a member's announcement")
        m = JOINED.search(joiner.text())
        check(m is not None and m.group(1) == cid, f"as a node of {cid} ({m.group(0) if m else 'none'})")
        peers = state(joiner) / "peers"
        check(until(peers.exists, 15.0), "the joined node saves its peers")
        named = peers.read_text() if peers.exists() else ""
        check(
            f":{dead}" not in named and f":{other_port}" not in named,
            f"no forged port reaches its files ({named.split()})",
        )
        check(forger.sent > 0, f"the forger sent {forger.sent} datagrams")
    finally:
        if forger:
            forger.stop()
        stop_all(nodes)


def main() -> int:
    binary, case = sys.argv[1], sys.argv[2]
    cases: dict[str, Callable[[str, Path], None]] = {"join": test_join, "off": test_off, "forged": test_forged}
    held = hold_port()
    port = held.getsockname()[1]
    why = loopback_multicast(port)
    if why:
        print(f"skipped: {why}")
        return 1 if os.environ.get("CI") or os.environ.get("XAPIAND_MULTICAST_REQUIRE") else 77
    os.environ["XAPIAND_CLUSTER_MULTICAST"] = f"{LOOPBACK}:{port}"

    def once() -> int:
        work = Path(tempfile.mkdtemp(prefix=f"token_join_multicast.{case}.", dir=os.getcwd()))
        try:
            return tcp.spawn_user.as_node_user(work, partial(tcp.run_case, cases[case], binary, case, work))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:
                shutil.rmtree(work, ignore_errors=True)

    try:
        return tcp.rounds(once, sys.argv[3:])
    finally:
        held.close()


if __name__ == "__main__":
    sys.exit(main())
