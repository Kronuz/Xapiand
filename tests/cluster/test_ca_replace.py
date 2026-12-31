"""CA replacement as processes (docs/mechanisms/ca-replace.md; design docs/design/ca-replace.md).

live           four nodes (three root voters), a 3-shard rf 2 index written and searched at every node through a
               replacement with a generated CA: no write or search refused, the pair check throughout, every node's
               node.pem under B and ca.pem B alone, no ca.key at the founder, every old token revoked, a mint during
               trusting answered 409, an A-signed node.pem's TLS 1.2 dial refused unknown ca and a B-signed one's
               completed, unverified and rotate_aborted 0, rotated above 0 (A1)
live-file      the same with `--ca FILE`, an operator's P-256 CA (A1)
baseline       live's cluster and load for 25 s with no replacement: what the load meets without one
blip           node4 stopped just before `ca replace`, back 5 s later with no token, W 0: resigning commits only after
               node4 trusts generation 2; node4 ends under B (A2)
down-during    node4 stopped once it trusts generation 2, kept down through resigning, started after settled(B): it
               renews under B with no token and links (A2)
down-before    node4 stopped before `ca replace`, past trusting's deadline: after settle it stays out with its old
               token, and rejoins as node4 with a one-use token minted after settle, the use left (A2)
crash-K1..K6   the root leader SIGKILLed at each kill point, held there by a hold file: K1 leaves the record and every
               ca.pem as before; K2 to K6 end settled at generation 2 under B; the pair check throughout (A3)
crash-save     a node SIGKILLed held at each identity write (trust: ca.key erased, ca.pem published; renewal: before and
               after its save): its files load on restart, old or new, ca.key first; settles under B (A3)
late-save      node3's routine round, issued under A at trusting, saved only once resigning applied: its node.pem is
               under B before settled(B) commits, unverified 0 at settle (A2)
partition-K3   the root leader SIGSTOPped at trusting (some applied) or resigning (some renewed): the others elect
partition-K5   and settle under B; resumed, it renews under B (A3)
partition-through-settle  the root leader SIGSTOPped at trusting until the others settle under B; resumed cut
               ([B, A], leaf A, peers at [B]), its cut cell renews it under B, same pid (F2)
quorum-loss-trusting  two of three root voters SIGSTOPped at trusting, W 2 s: the running nodes cut and back off;
               healed, Heard drops a pending retry; settles under B, no renewal after settle; reports the renewals
               under A against the rounds in flight at the heal (F2, N21)
cold-trusting  every node stopped at trusting (all applied) or resigning (some renewed) until every leaf expired, then
cold-resigning all started, still held at the step: every node links, ca.pem [B, A] judged while held and until
               settle, then A1's file checks (A3)
rotate-stall   a 64 MiB blob streamed between nodes across a renewal's rotation at its shard's leader, then at the
               sender: it lands, no call refused or timed out, rotate_aborted 0, unverified 0 at every node
               before each generation and after its settle (F4); CA_STALL_REPORT=PATH writes the
               latencies in and out of each window (A1, docs/perf/ca-replace-rotation-stall.md)
stall-control  rotate-stall's cluster, load and two 64 MiB streams with no replacement (no rotation): both land, the
               load meets no refusal; a failure here is not the rotation's (F4 cause 2's control). Every measured
               stream is sent once: a record-read 503 fails its case, named as request-deadline's A9 with its
               Retry-After and cache drops. Each stream finds /stall/'s leader anew and prints the cache drops
slow-stream    rotate-stall's generation 2 with the stream paced over 40 s, inside its own 72 s deadline: more than
               drain_by (30 s) left at the receiver's rotation, it is aborted there (504 `shard rpc: aborted`,
               no blob, rotate_aborted 1 at the receiver), and the client's retry, the same stream through
               `resent` (a second 503 fails), lands and reads back (A1's stated limit, D236)

  test_ca_replace.py XAPIAND_BINARY CASE
"""

from __future__ import annotations

import calendar
import hashlib
import http.client
import itertools
import json
import os
import re
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_cluster_process as tcp
from test_cluster_process import CLUSTER_ID, Process, check, free_port, root_grown, until

LIFETIME = 600  # seconds: no routine renewal inside a case
DEADLINE = 60  # seconds: both of the driver's deadlines, by switch (down-before, late-save: 20)
LATE_LIFETIME = 120  # late-save: a routine round (R at 2/3 L less up to L/12) falls inside a held trusting
COLD_LIFETIME = 30  # cold: every leaf expires within a short down


class Unmet(Exception):
    """A precondition failed (its check counted): the case ends there, its logs printed, instead of every later check
    waiting out its bound past ctest's timeout."""


def required(ok: bool, what: str) -> None:
    if not check(ok, what):
        raise Unmet(what)


class Cluster:
    """`count` nodes, node1 founding, the root grown to three voters; restart() keeps a node's data."""

    def __init__(self, binary: str, root: Path, count: int, verbose: bool = False) -> None:
        self.binary, self.root, self.verbose = binary, root, verbose
        self.ports = {f"node{i}": free_port() for i in range(1, count + 1)}
        self.http = {name: free_port() for name in self.ports}
        self.nodes: dict[str, Process] = {}
        self.paused: set[str] = set()  # SIGSTOPped: running, never asked
        self.cluster = b""

    def args(self, name: str) -> list[str]:
        seeds = [a for n, port in self.ports.items() if n != name for a in ("--seed", f"127.0.0.1:{port}")]
        verbose = ["-v"] if self.verbose else []  # -v: a shard leader's notice (led_terms)
        return ["--cluster-port", str(self.ports[name]), "--no-multicast", *verbose] + (
            seeds if name != "node1" else []
        )

    def start(self, name: str, token: str | None = None) -> Process:
        p = Process(self.binary, self.root, name, self.args(name), token=token, http=self.http[name])
        self.nodes[name] = p
        return p

    def kill(self, name: str) -> None:
        p = self.nodes[name]
        p.process.kill()
        p.process.wait()

    def state(self, name: str) -> Path:
        return self.nodes[name].data / ".xapiand" / "cluster"

    def running(self) -> list[Process]:
        return [p for n, p in self.nodes.items() if p.process.poll() is None and n not in self.paused]

    def up(self) -> str:
        one = self.start("node1")
        required(one.ready(), "node1 founds and answers GET /")
        found = CLUSTER_ID.search(one.text())
        self.cluster = bytes.fromhex(found.group(1)) if found else b""
        token = one.create()
        for name in list(self.ports)[1:]:
            required(self.start(name, token).ready(), f"{name} joins")
        required(root_grown(list(self.nodes.values()), 3, 120.0), "the root grows to three voters")
        return token

    def index(self) -> None:
        settings = json.dumps({"_settings": {"number_of_shards": 3, "number_of_replicas": 1}})
        status, body = tcp.landed(lambda: tcp.http_put(self.nodes["node1"].http, "/ca/", settings), 30.0)
        check(200 <= status < 300, f"PUT /ca/ with 3 shards rf 2 answers {status} ({body[:200]})")
        for name, p in self.nodes.items():  # every shard's group elected before the load counts
            status, body = tcp.landed(
                partial(tcp.http_put, p.http, f"/ca/warm{name}", json.dumps({"text": "warm"})), 60.0
            )
            check(200 <= status < 300, f"a write lands at {name} ({status} {body[:160]})")

    def stop(self) -> None:
        for p in self.nodes.values():
            p.stop()


def node_id(p: Process) -> int:
    found = re.search(r"(?:joined cluster [0-9a-f]{32} as node|founded cluster [0-9a-f]{32} as node) (\d+)", p.text())
    return int(found.group(1)) if found else (1 if p.name == "node1" else 0)


def tls12_verdict(port: int, state: Path) -> str:
    """A TLS 1.2 handshake to the cluster port with the identity in `state` (ca.pem, node.pem, node.key):
    `handshaken`, else how it ended. TLS 1.2's acceptor judges the dialer's leaf before its Finished, so a
    refusal ends the handshake with the acceptor's alert; TLS 1.3's can land after the dialer's first write."""
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_verify_locations(str(state / "ca.pem"))
    ctx.load_cert_chain(str(state / "node.pem"), str(state / "node.key"))
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=5) as raw, ctx.wrap_socket(raw):
            return "handshaken"
    except (ssl.SSLError, OSError) as e:
        return f"error {type(e).__name__}: {e}"


def cli(p: Process, *args: str) -> subprocess.CompletedProcess[str]:
    return p.call("cluster", "ca", *args)


def at_leader(c: Cluster, *args: str, seconds: float = 15.0) -> subprocess.CompletedProcess[str]:
    """`cluster ca ARGS` at whichever running node leads the root."""
    deadline = time.monotonic() + seconds
    r = subprocess.CompletedProcess(args, 1, "", "no node runs")
    while time.monotonic() < deadline:
        for p in c.running():
            r = cli(p, *args)
            if r.returncode == 0 or (
                "leads the root group" not in r.stderr
                and "no root leader" not in r.stderr
                and "did not read" not in r.stderr
            ):
                return r
        time.sleep(0.2)
    return r


def status(c: Cluster) -> dict[str, object]:
    """`cluster ca` at the leader: generation, step, since, cas [(pin, role)], members {id: (up, trusts, signed)}."""
    r = at_leader(c)
    out: dict[str, object] = {"ok": r.returncode == 0, "cas": [], "members": {}, "text": r.stdout + r.stderr}
    for line in r.stdout.splitlines():
        parts = line.split("\t")
        if line.startswith("generation "):
            out["generation"] = int(line.split()[1])
        elif line.startswith("step "):
            out["step"] = line.split()[1]
        elif line.startswith("since "):
            out["since"] = int(line.split()[1])
        elif parts[0] == "ca" and len(parts) >= 5:
            out["cas"].append((parts[1], parts[4]))  # type: ignore[union-attr]
        elif parts[0] == "member" and len(parts) >= 5:
            out["members"][int(parts[1])] = (parts[2] == "up", int(parts[3].split()[1]), int(parts[4].split()[1]))  # type: ignore[index]
    return out


def local(p: Process) -> dict[str, object] | None:
    """`cluster ca --local`: bundle (pins), issuer, trusts, signed, unverified, pins_unverified, rotated, rotate_aborted."""
    try:
        r = cli(p, "--local")
    except subprocess.TimeoutExpired:
        return None
    if r.returncode != 0 or r.stdout.startswith("unanswered"):
        return None
    out: dict[str, object] = {"bundle": []}
    for line in r.stdout.splitlines():
        key, _, value = line.partition(" ")
        if key == "bundle":
            out["bundle"].append(value)  # type: ignore[union-attr]
        elif key == "issuer":
            out["issuer"] = value
        elif key:
            out[key] = int(value)
    return out


def settled_at(c: Cluster, generation: int, seconds: float) -> dict[str, object]:
    got: dict[str, object] = {}

    def done() -> bool:
        nonlocal got
        got = status(c)
        return got.get("generation") == generation and got.get("step") == "settled"

    until(done, seconds, 0.5)
    return got


Answer = tuple[tuple[str, ...], object]  # a node's loaded bundle and its leaf's issuer


def pair_faults(last: dict[tuple[str, int], Answer], now: dict[tuple[str, int], Answer]) -> tuple[int, list[str]]:
    """The pair rule at the instant between two passes (by node name and pid): the nodes held there, and each pair
    (i, j) whose j's issuer is outside i's bundle."""
    held = {k[0]: v for k, v in now.items() if last.get(k) == v}
    faults = [
        f"{j}'s issuer {issuer} outside {i}'s bundle {list(bundle)}"
        for i, (bundle, _) in held.items()
        for j, (_, issuer) in held.items()
        if i != j and issuer not in bundle
    ]
    return len(held), faults


def check_pair_rule() -> None:
    """pair_faults on scripted passes of two nodes through a replacement: a pass that read node1 a step behind node2
    (B outside [A], A outside [B]) is no fault; the same answers held over two passes are."""
    a, b = "a" * 64, "b" * 64

    def answers(one: Answer, two: Answer, pid: int = 2) -> dict[tuple[str, int], Answer]:
        return {("node1", 1): one, ("node2", pid): two}

    passes = [
        answers(((a,), a), ((a,), a)),
        answers(((a,), a), ((b, a), b)),  # node1 read before its trusting, node2 after its renewal: B outside [A]
        answers(((b, a), a), ((b, a), b)),
        answers(((b, a), a), ((b, a), b)),
        answers(((b, a), a), ((b,), b)),  # node1 read before its renewal, node2 after its settle: A outside [B]
        answers(((b,), b), ((b,), b)),
        answers(((b,), b), ((b,), b)),
    ]
    got = [pair_faults(x, y) for x, y in itertools.pairwise(passes)]
    check(
        [n for n, _ in got] == [1, 1, 2, 1, 1, 2] and not any(f for _, f in got),
        f"the pair rule judges held answers only, none faulty through a replacement ({got})",
    )
    stuck = answers(((a,), a), ((b, a), b))
    held, faults = pair_faults(stuck, stuck)
    check(held == 2 and len(faults) == 1, f"the pair rule faults node2 under B while node1 holds [A] ({faults})")
    held, faults = pair_faults(stuck, answers(((a,), a), ((b, a), b), pid=3))
    check(held == 1 and not faults, f"a restarted node's answer is not held from before its restart ({held} {faults})")


class PairCheck(threading.Thread):
    """Every ~0.5 s a pass reads `--local` at every running node, one after another; Links' `unverified` 0 at every
    node until `settled` is set. A pass spans seconds under a sanitizer, so its answers are not one instant: the pair
    rule (j's leaf issuer pin in i's loaded bundle) is judged at the instant between two passes, over the nodes whose
    process answered both the same. Bundles ([A], [B, A], [B]) and issuers (A, B) move one way, so such an answer
    held throughout."""

    def __init__(self, c: Cluster) -> None:
        super().__init__(daemon=True)
        self.c, self.stopped, self.settled = c, threading.Event(), threading.Event()
        self.failures: list[str] = []
        self.samples = 0
        self.judged = 0  # instants judged with two nodes or more

    def run(self) -> None:
        last: dict[tuple[str, int], Answer] = {}
        while not self.stopped.is_set():
            seen = {(p.name, p.process.pid): local(p) for p in self.c.running()}
            now = {k: (tuple(s["bundle"]), s.get("issuer")) for k, s in seen.items() if s is not None}  # type: ignore[arg-type]
            held, faults = pair_faults(last, now)
            self.failures.extend(faults)
            for (i, _), si in seen.items():
                if si is not None and not self.settled.is_set() and si.get("unverified", 0):
                    self.failures.append(f"{i}: unverified {si.get('unverified')} before settle")
            self.judged += held > 1
            last = now
            self.samples += 1
            self.stopped.wait(0.5)

    def finish(self) -> None:
        self.stopped.set()
        self.join()


class Load(threading.Thread):
    """At every running node, a write into the index and a count of it every ~100 ms, never retried."""

    def __init__(self, c: Cluster) -> None:
        super().__init__(daemon=True)
        self.c, self.stopped = c, threading.Event()
        self.failures: list[str] = []
        self.sent = 0

    def run(self) -> None:
        n = 0
        while not self.stopped.is_set():
            for p in self.c.running():
                n += 1
                status, _, body = tcp.http_put(p.http, f"/ca/doc{n}", json.dumps({"text": f"alpha {n}"}), timeout=30.0)
                if not 200 <= status < 300:
                    self.failures.append(f"{time.time():.1f} write doc{n} at {p.name}: {status} {body[:160]}")
                code, answer = tcp.fan_answer(p.http, "/ca/:count", {"_query": {"text": "alpha"}})
                if code != 200:
                    self.failures.append(f"{time.time():.1f} count at {p.name}: {code} {str(answer)[:160]}")
                self.sent += 2
            self.stopped.wait(0.1)

    def finish(self) -> None:
        self.stopped.set()
        self.join()


def quiet_load(load: Load | Timed) -> int:
    """Waits until the load ran 3 s with no refusal (shard groups still electing answer not_leader before it), then
    clears what it met; returns that count."""
    quiet_since, waited = time.time(), time.time() + 60.0
    while time.time() < waited and time.time() - quiet_since < 3.0:
        seen = len(load.failures)
        time.sleep(0.5)
        if len(load.failures) != seen:
            quiet_since = time.time()
    check(time.time() - quiet_since >= 3.0, f"the load runs 3 s with no refusal ({load.failures[-3:]})")
    warm = len(load.failures)
    load.failures.clear()
    return warm


def hold(c: Cluster, name: str, *points: str | None) -> None:
    """The node's hold file holds `points` (none, or None, removes it): ca_held matches any of its words."""
    path = c.state(name) / "ca-hold"
    words = [w for w in points if w]
    if not words:
        path.unlink(missing_ok=True)
    else:
        path.write_text(" ".join(words) + "\n")


def held_at(c: Cluster, name: str) -> str:
    """The point a hold stopped the node at (its ca-at marker), "" when none."""
    try:
        return (c.state(name) / "ca-at").read_text().strip()
    except OSError:
        return ""


def pins(state: Path) -> tuple[list[str], str]:
    """ca.pem's CA pins (SPKI SHA-256, newest first) and the pin of node.pem's issuer among them ("" for none)."""
    text = (state / "ca.pem").read_text()
    blocks = re.findall(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----\n?", text, re.DOTALL)
    out: list[str] = []
    issuer = ""
    for block in blocks:
        key = subprocess.run(
            ["openssl", "x509", "-pubkey", "-noout"], input=block, capture_output=True, text=True, check=False
        ).stdout
        der = subprocess.run(
            ["openssl", "pkey", "-pubin", "-outform", "DER"], input=key.encode(), capture_output=True, check=False
        ).stdout
        pin = hashlib.sha256(der).hexdigest()
        out.append(pin)
        one = state.parents[2] / f"ca-one.{os.getpid()}.pem"  # the case root, owned by the node user
        one.write_text(block)
        v = subprocess.run(
            ["openssl", "verify", "-partial_chain", "-no_check_time", "-CAfile", str(one), str(state / "node.pem")],
            capture_output=True,
            text=True,
            check=False,
        )
        one.unlink(missing_ok=True)
        if v.returncode == 0 and not issuer:
            issuer = pin
    return out, issuer


def not_after(state: Path) -> float:
    """node.pem's notAfter, Unix seconds."""
    out = subprocess.run(
        ["openssl", "x509", "-enddate", "-noout", "-in", str(state / "node.pem")],
        capture_output=True,
        text=True,
        check=False,
    ).stdout
    stamp = out.strip().partition("=")[2]
    return float(calendar.timegm(time.strptime(stamp, "%b %d %H:%M:%S %Y %Z"))) if stamp else 0.0


def file_checks(c: Cluster, new_pin: str, what: str) -> None:
    """A1's file checks at every running node: ca.pem one CA, the same everywhere; node.pem verifies under it; the
    loaded bundle [B] and the leaf's issuer B; no ca.key; rotate_aborted 0."""
    pems = {}
    for p in c.running():
        state = c.state(p.name)
        got: dict[str, object] = {}

        def loaded(p: Process = p) -> bool:
            nonlocal got
            got = local(p) or {}
            return got.get("bundle") == [new_pin] and got.get("issuer") == new_pin

        check(until(loaded, 30.0, 0.5), f"{what}: {p.name} loads [B] and its leaf is under B ({got})")
        pem = (state / "ca.pem").read_text()
        pems[p.name] = pem
        check(pem.count("BEGIN CERTIFICATE") == 1, f"{what}: {p.name}'s ca.pem holds one CA")
        v = subprocess.run(
            ["openssl", "verify", "-CAfile", str(state / "ca.pem"), str(state / "node.pem")],
            capture_output=True,
            text=True,
            check=False,
        )
        check(
            v.returncode == 0,
            f"{what}: {p.name}'s node.pem verifies under ca.pem ({v.stdout.strip()} {v.stderr.strip()[:160]})",
        )
        check(not (state / "ca.key").exists(), f"{what}: no ca.key at {p.name}")
        check(got.get("rotate_aborted") == 0, f"{what}: {p.name}'s rotate_aborted 0 ({got.get('rotate_aborted')})")
    check(len(set(pems.values())) == 1, f"{what}: ca.pem byte-equal at every node")


def replace(c: Cluster, *args: str) -> tuple[subprocess.CompletedProcess[str], str]:
    r = at_leader(c, "replace", *args)
    found = re.search(r"^ca ([0-9a-f]{64})", r.stdout, re.MULTILINE)
    check(
        r.returncode == 0 and found is not None,
        f"cluster ca replace {' '.join(args)} commits trusting ({r.stdout.strip()} {r.stderr.strip()})",
    )
    return r, found.group(1) if found else ""


def test_live(binary: str, root: Path, with_file: bool = False, baseline: bool = False) -> None:
    c = Cluster(binary, root, 4)
    try:
        token = c.up()
        c.index()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        old = root / "node2-old"
        old.mkdir()
        for f in ("node.pem", "node.key"):
            shutil.copy(c.state("node2") / f, old / f)
        args: list[str] = []
        if with_file:
            ca = root / "operator-ca"
            subprocess.run(
                [
                    "openssl",
                    "req",
                    "-x509",
                    "-newkey",
                    "ec",
                    "-pkeyopt",
                    "ec_paramgen_curve:P-256",
                    "-nodes",
                    "-days",
                    "3650",
                    "-subj",
                    "/CN=operator CA",
                    "-addext",
                    "basicConstraints=critical,CA:TRUE",
                    "-addext",
                    "keyUsage=critical,keyCertSign,cRLSign",
                    "-keyout",
                    f"{ca}.key",
                    "-out",
                    f"{ca}.crt",
                ],
                capture_output=True,
                check=True,
            )
            Path(f"{ca}.pem").write_text(Path(f"{ca}.crt").read_text() + Path(f"{ca}.key").read_text())
            args = ["--ca", f"{ca}.pem"]
        pairs, load = PairCheck(c), Load(c)
        pairs.start()
        load.start()
        warm = quiet_load(load)
        load.sent = 0
        if baseline:  # the same load and checks with no replacement: what the load meets anyway
            mints = []
            for _ in range(3):  # a mint writes the cluster record as a replacement's command does
                time.sleep(6.0)
                mints.append(f"{time.time():.1f}")
                tcp.create_at_leader(c.running())
            time.sleep(7.0)
            print(f"  mints at {mints}", flush=True)
            load.finish()
            pairs.finish()
            check(
                not load.failures,
                f"baseline: no write or search refused of {load.sent} ({len(load.failures)}: {load.failures[:10]})",
            )
            return
        for name in c.nodes:  # the mint check runs at trusting, wherever the root leads
            hold(c, name, "trusting")
        replaced = time.time()
        _, new_pin = replace(c, *args)
        m = tcp.at_leader(c.running(), "create")
        check(
            m.returncode != 0 and "in progress" in m.stderr,
            f"a mint during trusting is refused in progress ({m.returncode} {m.stderr.strip()})",
        )
        for name in c.nodes:
            hold(c, name, None)
        s = settled_at(c, 2, 180.0)
        check(
            s.get("step") == "settled" and s.get("cas") == [(new_pin, "signs")],
            f"the record settles at generation 2 under B ({s.get('text')})",
        )
        pairs.settled.set()
        time.sleep(3.0)
        load.finish()
        pairs.finish()
        check(
            load.sent > 100 and not load.failures,
            f"no write or search refused of {load.sent} ({len(load.failures)}, {warm} while electing, replace at {replaced:.1f}: {load.failures[:10]})",
        )
        check(
            pairs.samples > 10 and not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, "live")
        listed = tcp.at_leader(c.running(), "list")
        check(
            " revoked" in listed.stdout or "\trevoked" in listed.stdout,
            f"the token made before is revoked ({listed.stdout.strip()})",
        )
        locals_ = {p.name: local(p) for p in c.running()}
        unread = sorted(name for name, got in locals_.items() if got is None)
        check(not unread, f"every running node answers --local (unread: {unread})")
        read = [got for got in locals_.values() if got is not None]
        rotated = sum(int(got.get("rotated", 0)) for got in read)  # type: ignore[arg-type]
        unverified = sum(int(got.get("unverified", 0)) for got in read)  # type: ignore[arg-type]
        check(rotated > 0 and unverified == 0, f"links rotated ({rotated}) and none closed unverified ({unverified})")
        shutil.copy(c.state("node2") / "ca.pem", old / "ca.pem")  # this end trusts B: node1 judges the A leaf
        got = tls12_verdict(c.ports["node1"], old)
        check("unknown ca" in got, f"node2's A-signed node.pem dials node1: refused in TLS, unknown ca ({got})")
        got = tls12_verdict(c.ports["node1"], c.state("node2"))
        check(got == "handshaken", f"control: node2's B-signed node.pem completes TLS with node1 ({got})")
        del token
    finally:
        c.stop()


def test_blip(binary: str, root: Path) -> None:
    c = Cluster(binary, root, 4)
    try:
        c.up()
        c.index()
        id4 = node_id(c.nodes["node4"])
        c.nodes["node4"].stop()
        pairs = PairCheck(c)
        pairs.start()
        _, new_pin = replace(c)
        time.sleep(5.0)
        check(c.start("node4").ready(), "node4 restarts 5 s later with no token")
        resigning_seen, trusted_first = False, True

        def resigned() -> bool:
            nonlocal resigning_seen, trusted_first
            s = status(c)
            if s.get("step") in ("resigning", "settled") and not resigning_seen:
                resigning_seen = True
                four = local(c.nodes["node4"]) or {}
                trusted_first = four.get("trusts") == 2
            return resigning_seen

        check(until(resigned, 120.0, 0.2), "the replacement reaches resigning")
        check(trusted_first, "resigning commits only after node4 trusts generation 2")
        s = settled_at(c, 2, 120.0)
        check(s.get("step") == "settled", f"the record settles ({s.get('text')})")
        check(
            s.get("members", {}).get(id4, (False, 0, 0))[2] == 2,
            f"node4 signed under generation 2 ({s.get('members')})",
        )  # type: ignore[union-attr]
        pairs.settled.set()
        pairs.finish()
        check(
            not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, "blip")
    finally:
        c.stop()


def test_down_during(binary: str, root: Path) -> None:
    c = Cluster(binary, root, 4)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None and leader.name != "node4", "the root has a leader other than node4")
        if leader is None:
            return
        hold(c, leader.name, "trusting")
        _, new_pin = replace(c)
        check(until(lambda: (local(c.nodes["node4"]) or {}).get("trusts") == 2, 30.0, 0.2), "node4 trusts generation 2")
        c.nodes["node4"].stop()
        hold(c, leader.name, None)
        s = settled_at(c, 2, 120.0)
        check(s.get("step") == "settled", f"the record settles with node4 down ({s.get('text')})")
        started = time.time()
        check(c.start("node4").ready(), "node4 starts after settled(B) with no new token")
        got: dict[str, object] = {}

        def under_b() -> bool:
            nonlocal got
            got = local(c.nodes["node4"]) or {}
            return got.get("issuer") == new_pin

        check(until(under_b, 30.0, 0.25), f"node4 renews under B ({got})")
        check(time.time() - started < 30.0, f"within W0 plus an exchange of its start ({time.time() - started:.1f} s)")
        time.sleep(5.0)
        file_checks(c, new_pin, "down-during")
    finally:
        c.stop()


def test_down_before(binary: str, root: Path) -> None:
    c = Cluster(binary, root, 4)
    try:
        token = c.up()
        id4 = node_id(c.nodes["node4"])
        c.nodes["node4"].stop()
        _, new_pin = replace(c)
        s = settled_at(c, 2, 180.0)
        check(s.get("step") == "settled", f"the record settles past trusting's deadline ({s.get('text')})")
        c.start("node4", token)  # its old token: it runs its saved identity, cut
        time.sleep(8.0)
        four = local(c.nodes["node4"]) or {}
        check(four.get("issuer") != new_pin, f"node4 stays out under its old token ({four})")
        c.nodes["node4"].stop()
        fresh = tcp.create_at_leader(c.running(), "--uses", "1")
        check(c.start("node4", fresh).ready(), "node4 restarts with a one-use token minted after settle")
        got: dict[str, object] = {}

        def under_b() -> bool:
            nonlocal got
            got = local(c.nodes["node4"]) or {}
            return got.get("issuer") == new_pin

        check(until(under_b, 60.0, 0.5), f"node4 runs under B ({got})")
        check(node_id(c.nodes["node4"]) in (0, id4), "node4 keeps its id")
        listed = tcp.at_leader(c.running(), "list").stdout
        check(re.search(r"\t1\n", listed) is not None, f"the token's one use is left ({listed.strip()})")
    finally:
        c.stop()


def test_crash(binary: str, root: Path, point: str) -> None:
    c = Cluster(binary, root, 3)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        before = {name: (c.state(name) / "ca.pem").read_text() for name in c.nodes}
        pairs = PairCheck(c)
        pairs.start()
        holds = {"K1": "begin", "K2": "answer", "K3": "trusting", "K4": "resigning", "K5": "resigning"}
        if point in holds:
            hold(c, leader.name, holds[point])
        asked = subprocess.Popen(
            [c.binary, "cluster", "ca", "replace", "-D", str(leader.data)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        reached = {
            "K1": lambda: (time.sleep(2.0), True)[1],
            "K2": lambda: status(c).get("step") == "trusting",
            "K3": lambda: any((local(p) or {}).get("trusts") == 2 for p in c.running() if p is not leader),
            "K4": lambda: status(c).get("step") == "resigning",
            "K5": lambda: any((local(p) or {}).get("signed") == 2 for p in c.running() if p is not leader),
            "K6": lambda: status(c).get("step") == "settled" and status(c).get("generation") == 2,
        }[point]
        check(until(reached, 120.0, 0.1), f"{point} is reached")
        c.kill(leader.name)
        asked.kill()
        asked.wait()
        hold(c, leader.name, None)
        check(c.start(leader.name).ready(), f"the killed leader {leader.name} restarts")
        if point == "K1":
            time.sleep(5.0)
            s = status(c)
            check(
                s.get("generation") == 1 and s.get("step") == "settled",
                f"K1: the record is as before ({s.get('text')})",
            )
            for name in c.nodes:
                check((c.state(name) / "ca.pem").read_text() == before[name], f"K1: {name}'s ca.pem unchanged")
        else:
            s = settled_at(c, 2, 180.0)
            check(
                s.get("step") == "settled" and len(s.get("cas", [])) == 1,
                f"{point}: settled at generation 2 ({s.get('text')})",
            )  # type: ignore[arg-type]
            pairs.settled.set()
            new_pin = s["cas"][0][0] if s.get("cas") else ""  # type: ignore[index]
            file_checks(c, new_pin, point)
        pairs.finish()
        check(
            not pairs.failures,
            f"{point}: the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
    finally:
        c.stop()


def test_late_save(binary: str, root: Path) -> None:
    """A2 `late-save` (D3): a routine round issued under A at trusting, its save held until resigning applied."""
    c = Cluster(binary, root, 4)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        victim = "node3" if leader.name != "node3" else "node2"
        vid = node_id(c.nodes[victim])
        for name in c.nodes:
            hold(c, name, "trusting", *(["save"] if name == victim else []))
        pairs = PairCheck(c)
        pairs.start()
        old_pin = str((local(c.nodes[victim]) or {}).get("issuer", ""))
        _, new_pin = replace(c)
        check(
            until(lambda: all((local(p) or {}).get("trusts") == 2 for p in c.running()), 30.0, 0.5),
            "every node trusts generation 2",
        )
        check(
            until(lambda: held_at(c, victim) == "save", 2.5 * LATE_LIFETIME, 0.5),
            f"{victim}'s routine round, issued at trusting, is held before its save",
        )
        got = local(c.nodes[victim]) or {}
        check(got.get("issuer") == old_pin, f"{victim}'s leaf is still under A while held ({got.get('issuer')})")
        for name in c.nodes:
            hold(c, name, "save" if name == victim else None)
        check(until(lambda: status(c).get("step") == "resigning", 30.0, 0.2), "resigning commits")
        others = [p for p in c.running() if p.name != victim]
        check(
            until(lambda: any((local(p) or {}).get("signed") == 2 for p in others), 30.0, 0.2),
            "a node renews under B: resigning is applied",
        )
        time.sleep(2.0)  # the victim's keepalive brought the same directory
        hold(c, victim, None)
        released = time.time()
        at_settle: dict[str, object] = {}

        def settled() -> bool:
            nonlocal at_settle
            s = status(c)
            if s.get("generation") == 2 and s.get("step") == "settled":
                at_settle = {"status": s, "local": local(c.nodes[victim]) or {}}
                return True
            return False

        check(until(settled, 120.0, 0.25), "the record settles")
        pairs.settled.set()
        mine = at_settle.get("local", {})
        check(
            mine.get("issuer") == new_pin,  # type: ignore[union-attr]
            f"{victim}'s node.pem chains to B when settled(B) commits ({mine}, {time.time() - released:.1f} s after its save)",
        )
        members = at_settle.get("status", {}).get("members", {})  # type: ignore[union-attr]
        check(members.get(vid, (False, 0, 0))[2] == 2, f"{victim} signed under generation 2 at settle ({members})")
        unverified = {p.name: (local(p) or {}).get("unverified") for p in c.running()}
        check(all(v == 0 for v in unverified.values()), f"unverified 0 at every node at settle ({unverified})")
        pairs.finish()
        check(
            not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, "late-save")
    finally:
        c.stop()


def test_crash_save(binary: str, root: Path) -> None:
    """A3 `crash-save`: a node SIGKILLed at each point of its identity writes, held there, restarts with files that load:
    the trust write after ca.key's erase and after ca.pem's publish, the renewal before and after its save."""
    c = Cluster(binary, root, 3)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        others = [n for n in c.nodes if n != leader.name]
        erase_at = "node1"
        publish_at = next(n for n in others if n != erase_at)
        save_at, saved_at = others[0], others[-1] if len(others) > 1 else others[0]
        steps = {n: "trusting" for n in c.nodes}
        points = {erase_at: "erased", publish_at: "published"}
        for name in c.nodes:
            hold(c, name, steps[name], points.get(name))
        pairs = PairCheck(c)
        before = {n: pins(c.state(n)) for n in c.nodes}
        # The founding erased ca.key (on_founded); the unit case `trust` covers a ca.key present at a trust write.
        _, new_pin = replace(c)

        def killed_at(name: str, point: str) -> None:
            check(until(lambda: held_at(c, name) == point, 60.0, 0.1), f"{name} is held at {point}")
            c.kill(name)
            hold(c, name, steps[name])
            (c.state(name) / "ca-at").unlink(missing_ok=True)

        def restarts(name: str, point: str) -> None:
            check(c.start(name).ready(), f"{name} restarts after a kill at {point}")

        for name, point in points.items():
            killed_at(name, point)
            cas, issuer = pins(c.state(name))
            check(
                issuer != "" and issuer in cas,
                f"{point}: {name}'s node.pem chains to a CA of its ca.pem ({issuer[:12]} {cas})",
            )
            if point == "erased":
                check(
                    not (c.state(name) / "ca.key").exists() and cas == before[name][0],
                    f"erased: {name} has no ca.key and its ca.pem as before ({cas})",
                )
            else:
                check(cas == [new_pin, *before[name][0]], f"published: {name}'s ca.pem is [B, A] ({cas})")
            restarts(name, point)
        pairs.start()
        check(
            until(lambda: all((local(p) or {}).get("trusts") == 2 for p in c.running()), 60.0, 0.5),
            "every node trusts generation 2 after its restart",
        )
        steps = {n: "resigning" for n in c.nodes}
        points = {save_at: "save", saved_at: "saved"} if save_at != saved_at else {save_at: "saved"}
        for name in c.nodes:
            hold(c, name, steps[name], points.get(name))
        check(until(lambda: status(c).get("step") == "resigning", 60.0, 0.2), "resigning commits")
        for name, point in points.items():
            killed_at(name, point)
            cas, issuer = pins(c.state(name))
            check(cas == [new_pin, before[name][0][0]], f"{point}: {name}'s ca.pem is [B, A] ({cas})")
            want = new_pin if point == "saved" else before[name][1]
            check(
                issuer == want,
                f"{point}: {name}'s node.pem is under {'B' if point == 'saved' else 'A'} ({issuer[:12]})",
            )
            restarts(name, point)
            check(
                until(lambda name=name: (local(c.nodes[name]) or {}).get("issuer") == new_pin, 60.0, 0.5),
                f"{point}: {name} runs under B after its restart",
            )
        for name in c.nodes:
            hold(c, name, None)
        s = settled_at(c, 2, 120.0)
        check(s.get("step") == "settled", f"the record settles ({s.get('text')})")
        pairs.settled.set()
        pairs.finish()
        check(
            not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, "crash-save")
    finally:
        c.stop()


def test_partition(binary: str, root: Path, point: str) -> None:
    """A3 `partition-K3`/`-K5` (N10): the root leader SIGSTOPped (every link to it ends) at trusting with some nodes
    applied, or at resigning with some renewed; resumed once the others elect, deposed; the replacement settles."""
    c = Cluster(binary, root, 4)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        step = "trusting" if point == "K3" else "resigning"
        hold(c, leader.name, step)
        pairs = PairCheck(c)
        pairs.start()
        _, new_pin = replace(c)
        rest = [p for p in c.running() if p is not leader]
        field = "trusts" if point == "K3" else "signed"
        check(until(lambda: any((local(p) or {}).get(field) == 2 for p in rest), 60.0, 0.1), f"{point} is reached")
        leader.process.send_signal(signal.SIGSTOP)
        c.paused.add(leader.name)
        stopped = time.time()
        s: dict[str, object] = {}

        answered = ""

        def elected() -> bool:  # `cluster ca` answers only at the root leader: a running one is a new leader
            nonlocal s, answered
            for p in c.running():
                if cli(p).returncode == 0:
                    answered, s = p.name, status(c)
                    return True
            return False

        check(until(elected, 60.0, 0.5), "the other voters elect a root leader")
        print(f"  {answered} leads the root {time.time() - stopped:.1f} s after {leader.name} stopped", flush=True)
        check(
            s.get("generation") == 2 and s.get("step") in ("trusting", "resigning"),
            f"{point}: the new leader answers the replacement mid-way ({s.get('text')})",
        )
        hold(c, leader.name, None)
        leader.process.send_signal(signal.SIGCONT)  # healed once the others elect (N10)
        c.paused.discard(leader.name)
        print(f"  paused {time.time() - stopped:.1f} s", flush=True)
        check(
            until(lambda: (local(leader) or {}).get("issuer") == new_pin, 120.0, 0.5),
            f"{point}: the old leader renews under B once resumed",
        )
        s = settled_at(c, 2, 120.0)
        check(
            s.get("step") == "settled" and s.get("cas") == [(new_pin, "signs")],
            f"{point}: settled at generation 2 under B ({s.get('text')})",
        )
        pairs.settled.set()
        pairs.finish()
        check(
            not pairs.failures,
            f"{point}: the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, f"partition-{point}")
    finally:
        for name in list(c.paused):
            c.nodes[name].process.send_signal(signal.SIGCONT)
        c.stop()


def test_partition_through_settle(binary: str, root: Path) -> None:
    """F2 `partition-through-settle`: the root leader SIGSTOPped at trusting (some nodes trust G) and kept stopped
    until the others settle under B (r4/f2-paused-through-settle.log's shape). Resumed, it holds [B, A] with leaf A
    and its peers refuse its links, so it hears no root leader: its cut cell renews it under B, it loads [B], and it
    is the same process (no restart, no `duplicate` answer)."""
    c = Cluster(binary, root, 4)
    try:
        c.up()
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        hold(c, leader.name, "trusting")
        _, new_pin = replace(c)
        rest = [p for p in c.running() if p is not leader]
        check(until(lambda: any((local(p) or {}).get("trusts") == 2 for p in rest), 60.0, 0.1), "trusting is reached")
        pid = leader.process.pid
        leader.process.send_signal(signal.SIGSTOP)
        c.paused.add(leader.name)
        stopped = time.time()
        s = settled_at(c, 2, 240.0)
        check(
            s.get("step") == "settled" and s.get("cas") == [(new_pin, "signs")],
            f"the others settle under B without {leader.name} ({s.get('text')})",
        )
        hold(c, leader.name, None)
        leader.process.send_signal(signal.SIGCONT)
        c.paused.discard(leader.name)
        resumed = time.time()
        print(f"  paused {resumed - stopped:.1f} s", flush=True)
        check(
            until(lambda: (local(leader) or {}).get("issuer") == new_pin, 90.0, 0.5),
            f"{leader.name} renews under B once resumed, cut",
        )
        print(f"  renewed under B {time.time() - resumed:.1f} s after the resume", flush=True)
        check(
            until(lambda: (local(leader) or {}).get("bundle") == [new_pin], 60.0, 0.5),
            f"{leader.name} hears the settled directory and loads [B]",
        )
        check(leader.process.pid == pid and leader.process.poll() is None, f"{leader.name} is the same process")
        check("duplicate" not in leader.text(), f"{leader.name} is never answered duplicate")
        file_checks(c, new_pin, "partition-through-settle")
    finally:
        for name in list(c.paused):
            c.nodes[name].process.send_signal(signal.SIGCONT)
        c.stop()


RENEWAL_EVENTS = (
    ("cut", re.compile(r"renews within (\d+) ms: it hears no root leader")),
    ("failed", re.compile(r"certificate renewal failed .*next try in (\d+) ms")),
    ("again", re.compile(r"certificate renewal failed .*it hears a root leader again")),
    ("renewed", re.compile(r"renewed its certificate until")),
)


class RenewalLog(threading.Thread):
    """Each node's Renewal lines as they appear (every 50 ms): (monotonic time, kind, ms) per node; `ms` is the
    delay a `cut` or `failed` line schedules the next round at, 0 otherwise."""

    def __init__(self, c: Cluster) -> None:
        super().__init__(daemon=True)
        self.c, self.stopped = c, threading.Event()
        self.events: dict[str, list[tuple[float, str, int]]] = {}
        self.offsets: dict[str, int] = {}

    def poll(self) -> None:
        for name, p in list(self.c.nodes.items()):
            self.events.setdefault(name, [])
            self.offsets.setdefault(name, 0)
            try:
                with p.log.open("rb") as f:
                    f.seek(self.offsets[name])
                    chunk = f.read()
            except OSError:
                continue
            end = chunk.rfind(b"\n") + 1
            self.offsets[name] += end
            now = time.monotonic()
            for line in chunk[:end].decode(errors="replace").splitlines():
                for kind, pattern in RENEWAL_EVENTS:
                    found = pattern.search(line)
                    if found:
                        self.events[name].append((now, kind, int(found.group(1)) if found.groups() else 0))
                        break

    def run(self) -> None:
        while not self.stopped.is_set():
            self.poll()
            self.stopped.wait(0.05)

    def finish(self) -> None:
        self.stopped.set()
        self.join()
        self.poll()

    def kinds(self, name: str, kind: str, since: float, until: float = float("inf")) -> list[float]:
        return [t for t, k, _ in self.events.get(name, []) if k == kind and since <= t < until]


def test_quorum_loss_trusting(binary: str, root: Path) -> None:
    """F2 `quorum-loss-trusting` (N21): four nodes at trusting (every one applied, the driver held there), two of
    the three root voters SIGSTOPped: the running voter and the node outside the root hear no root leader and fire
    their cut rounds, which fail and back off. Healed at least 20 s later, right after the outside node's failure
    scheduled its next try 8 s or more ahead: Heard drops that retry, so the node renews no more until a new episode
    (mutant cut-kept renews it under A). Released, the replacement settles under B and no node renews after settle.
    Reports the renewals under A (all signed while trusting) against the rounds in flight at the heal."""
    c = Cluster(binary, root, 4, verbose=True)  # -v: the Renewal's notices
    log = RenewalLog(c)
    try:
        c.up()
        roles = tcp.root_roles(c.nodes["node1"].http) or {}
        voters = sorted(n for n, r in roles.items() if r == "voter")
        outside = [n for n in c.nodes if n not in voters]
        check(len(voters) == 3 and len(outside) == 1, f"three root voters and one node outside the root ({roles})")
        leader = tcp.root_leader(c.running())
        check(leader is not None, "the root has a leader")
        if leader is None or len(outside) != 1:
            return
        four = outside[0]
        for name in c.nodes:  # whichever node leads after the heal holds trusting
            hold(c, name, "trusting")
        log.start()
        pairs = PairCheck(c)
        pairs.start()
        _, new_pin = replace(c)
        check(
            until(lambda: all((local(p) or {}).get("trusts") == 2 for p in c.running()), 60.0, 0.2),
            "every node trusts generation 2",
        )
        stop = [leader.name, next(n for n in voters if n != leader.name)]
        for name in stop:
            c.nodes[name].process.send_signal(signal.SIGSTOP)
            c.paused.add(name)
        stopped = time.monotonic()
        running = [n for n in c.nodes if n not in stop]
        check(
            until(lambda: all(log.kinds(n, "cut", stopped) for n in running), 30.0, 0.1),
            f"{', '.join(running)} hear no root leader and fire their cut rounds",
        )

        def retry_far() -> bool:  # the outside node just failed, its next try 8 s or more ahead
            got = [(t, ms) for t, k, ms in log.events.get(four, []) if k == "failed" and t >= stopped]
            return (
                bool(got)
                and time.monotonic() - stopped >= 20.0
                and got[-1][1] >= 8000
                and time.monotonic() - got[-1][0] < 0.5
            )

        check(until(retry_far, 180.0, 0.05), f"{four}'s cut round backs off 8 s or more within 180 s")
        last = [(t, ms) for t, k, ms in log.events.get(four, []) if k == "failed"][-1]
        for name in stop:
            c.nodes[name].process.send_signal(signal.SIGCONT)
            c.paused.discard(name)
        healed = time.monotonic()
        retry_at = last[0] + last[1] / 1000.0
        print(
            f"  healed {healed - stopped:.1f} s after the stop; {four}'s retry was due {retry_at - healed:.1f} s after it",
            flush=True,
        )
        in_flight = {}
        for name in running:
            before = [(t, k, ms) for t, k, ms in log.events.get(name, []) if stopped <= t < healed]
            in_flight[name] = (
                bool(before) and before[-1][1] in ("cut", "failed") and before[-1][0] + before[-1][2] / 1000.0 < healed
            )
        time.sleep(max(0.0, retry_at + 12.0 - time.monotonic()))  # past the retry and one exchange's bound (10 s)
        episodes = log.kinds(four, "cut", healed)
        late = [t for t in log.kinds(four, "renewed", healed) if not any(e < t for e in episodes)]
        check(
            not late,
            f"{four} renews no more after the heal but in a new episode ({len(late)} renewals, {len(episodes)} episodes)",
        )
        released = time.monotonic()
        for name in c.nodes:
            hold(c, name, None)
        s = settled_at(c, 2, 180.0)
        check(
            s.get("step") == "settled" and s.get("cas") == [(new_pin, "signs")],
            f"settled at generation 2 under B ({s.get('text')})",
        )
        settled = time.monotonic()
        pairs.settled.set()
        file_checks(c, new_pin, "quorum-loss-trusting")
        time.sleep(10.0)  # five W: a round due after settle would have run
        log.poll()
        after = {n: len(log.kinds(n, "renewed", settled)) for n in c.nodes}
        check(not any(after.values()), f"no node renews after settle ({after})")
        pairs.finish()
        check(
            not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        under_a = {n: len(log.kinds(n, "renewed", stopped, released)) for n in c.nodes}
        flight = sorted(n for n, f in in_flight.items() if f)
        dropped = {n: len(log.kinds(n, "again", healed, released)) for n in c.nodes}
        print(
            f"  renewals under A while trusting {under_a}; rounds in flight at the heal {flight or 'none'}; "
            f"in-flight rounds failed after Heard {dropped}; cut episodes "
            f"{ {n: len(log.kinds(n, 'cut', stopped, released)) for n in c.nodes} }",
            flush=True,
        )
    finally:
        log.stopped.set()
        for name in list(c.paused):
            c.nodes[name].process.send_signal(signal.SIGCONT)
        c.stop()


def test_cold(binary: str, root: Path, step: str) -> None:
    """A3 `cold` (D4): every node stopped at `step` (trusting, all applied; resigning, some renewed), down until every
    leaf expired, then all started, the holds kept until a round reads every node's bundle before settle: they link (the
    pair check), ca.pem [B, A] until settle, then A1's file checks."""
    c = Cluster(binary, root, 3)
    try:
        c.up()
        for name in c.nodes:
            hold(c, name, step)
        _, new_pin = replace(c)
        check(
            until(lambda: all((local(p) or {}).get("trusts") == 2 for p in c.running()), 30.0, 0.5),
            "every node trusts generation 2",
        )
        if step == "resigning":
            check(until(lambda: status(c).get("step") == "resigning", 30.0, 0.2), "resigning commits")
            check(
                until(lambda: any((local(p) or {}).get("signed") == 2 for p in c.running()), 30.0, 0.2),
                "a node renews under B",
            )
        renewed = {p.name: (local(p) or {}).get("issuer") for p in c.running()}
        for p in c.running():
            p.stop()
        for name in c.nodes:  # the holds stay through the start, until a round is judged
            cas, _ = pins(c.state(name))
            check(len(cas) == 2 and cas[0] == new_pin, f"{name} stopped with ca.pem [B, A] ({cas})")
        expired = max(not_after(c.state(n)) for n in c.nodes)
        time.sleep(max(0.0, expired + 2.0 - time.time()))
        started = time.time()
        for name in c.nodes:
            c.start(name)
        for name, p in c.nodes.items():
            check(p.ready(90.0), f"{name} starts with its leaf expired ({renewed.get(name, '')[:12]} before)")  # type: ignore[index]
        pairs = PairCheck(c)
        pairs.start()

        def linked() -> bool:
            seen = [local(p) for p in c.running()]
            return all(x is not None and x.get("issuer") in x["bundle"] for x in seen) and len(seen) == len(c.nodes)  # type: ignore[operator]

        check(until(linked, 60.0, 0.5), "every node loads a leaf under its bundle")
        bundles: list[str] = []
        judged = 0

        def settled() -> bool:
            nonlocal judged
            # Bundles read before a record that is not settled yet: a node narrows at its apply of settled,
            # so a bundle read after the record settled shows nothing about the steps before it.
            seen = {p.name: local(p) or {} for p in c.running()}
            s = status(c)
            if s.get("generation") == 2 and s.get("step") == "settled":
                return True
            if s.get("ok") and s.get("generation") == 2:
                judged += len(seen) == len(c.nodes) and all(seen.values())
                narrowed = [n for n, got in seen.items() if got and len(got.get("bundle", [])) != 2]  # type: ignore[arg-type]
                bundles.extend(f"{n} {seen[n].get('bundle')}" for n in narrowed)
            return False

        # Held at `step`, the record cannot settle: a round reads every node's bundle before it does.
        check(
            until(lambda: settled() or judged > 0, 60.0, 0.5),
            f"a round reads every node's bundle with the record held at {step}",
        )
        for name in c.nodes:
            hold(c, name, None)
        check(until(settled, 180.0, 0.5), f"the record settles after the cold start ({time.time() - started:.1f} s)")
        check(
            judged > 0 and not bundles,
            f"every node loads [B, A] until settle ({judged} rounds judged: {bundles[:3]})",
        )
        pairs.settled.set()
        pairs.finish()
        check(
            not pairs.failures,
            f"the pair check holds over {pairs.samples} samples, {pairs.judged} instants judged ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, f"cold-{step}")
    finally:
        c.stop()


def put_streamed(
    port: int, path: str, size: int, seconds: float, first: threading.Event, chunk: int = 1 << 16
) -> tuple[int, str, float, float | None]:
    """A blob PUT of `size` bytes paced over `seconds`; `first` set once 1 MiB is sent. The status (0 when the
    connection broke), the body, the time the answer came and its Retry-After in seconds (None without one)."""
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=seconds + 120.0)
    try:
        conn.putrequest("PUT", path)
        conn.putheader("Content-Type", "application/octet-stream")
        conn.putheader("Content-Length", str(size))
        conn.endheaders()
        block = hashlib.sha256(path.encode()).digest() * (chunk // 32)
        start, sent = time.monotonic(), 0
        while sent < size:
            n = min(chunk, size - sent)
            conn.send(block[:n])
            sent += n
            if sent >= 1 << 20:
                first.set()
            ahead = start + seconds * sent / size - time.monotonic()
            if ahead > 0:
                time.sleep(ahead)
        r = conn.getresponse()
        retry = r.getheader("Retry-After")
        body = r.read().decode(errors="replace")
        return r.status, body, time.time(), float(retry) if retry and retry.isdigit() else None
    except OSError as e:
        first.set()
        return 0, f"{type(e).__name__}: {e}", time.time(), None
    finally:
        conn.close()


def a9(code: int, body: str, retry: float | None) -> str:
    """A stream check's attribution: a 503 carrying Retry-After with schemas_lru.cc's `record_schema` text, which
    answers any root non-answer, is request-deadline's A9 (master's) unless the rotation caused it. A measured stream
    is sent once, so it fails the case until A9 lands (docs/dev/flakes.md, the `resent` rule)."""
    if code == 503 and retry is not None and re.search(r"The root's record of .* is not available", body):
        return f"; the record read's 503, Retry-After {retry:g} s: request-deadline's A9"
    return ""


def cache_drops(c: Cluster) -> dict[str, dict[str, int]]:
    """Every running node's whole cache drops by reason (`xapiand_cluster_cache_drops_total`, shard_map.cc): a rise
    across a record-read 503 is a view dropped (an install, the epoch floor), none is A9's lost record."""
    return {p.name: tcp.cache_drops(p) for p in c.running()}


def latencies(calls: list[tuple[float, float, str, str, int]]) -> dict[str, float | int]:
    xs = [x[1] for x in calls]
    return {"calls": len(xs), "p50": percentile(xs, 0.5), "p99": percentile(xs, 0.99), "max": max(xs, default=0.0)}


def streamed_digest(path: str, size: int, chunk: int = 1 << 16) -> str:
    """The SHA-256 of what put_streamed sends for `path`."""
    block = hashlib.sha256(path.encode()).digest() * (chunk // 32)
    h = hashlib.sha256()
    for at in range(0, size, chunk):
        h.update(block[: min(chunk, size - at)])
    return h.hexdigest()


def blob_digest(port: int, path: str) -> tuple[int, str]:
    """A stored blob's GET: the status and its SHA-256 (empty unless 200)."""
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=120.0)
    try:
        conn.request("GET", path, headers={"Accept": "application/octet-stream"})
        r = conn.getresponse()
        h = hashlib.sha256()
        while block := r.read(1 << 20):
            h.update(block)
        return r.status, h.hexdigest() if r.status == 200 else ""
    except OSError:
        return 0, ""
    finally:
        conn.close()


class Timed(threading.Thread):
    """A1's load with each call's start and latency: at every running node a write and a count every ~100 ms."""

    def __init__(self, c: Cluster) -> None:
        super().__init__(daemon=True)
        self.c, self.stopped = c, threading.Event()
        self.calls: list[tuple[float, float, str, str, int]] = []  # start, seconds, kind, node, status
        self.failures: list[str] = []

    def run(self) -> None:
        n = 0
        while not self.stopped.is_set():
            for p in self.c.running():
                n += 1
                t0 = time.time()
                code, _, body = tcp.http_put(p.http, f"/ca/doc{n}", json.dumps({"text": f"alpha {n}"}), timeout=30.0)
                self.calls.append((t0, time.time() - t0, "write", p.name, code))
                if not 200 <= code < 300:
                    self.failures.append(f"{t0:.1f} write doc{n} at {p.name}: {code} {body[:160]}")
                t0 = time.time()
                code, answer = tcp.fan_answer(p.http, "/ca/:count", {"_query": {"text": "alpha"}})
                self.calls.append((t0, time.time() - t0, "count", p.name, code))
                if code != 200:
                    self.failures.append(f"{t0:.1f} count at {p.name}: {code} {str(answer)[:160]}")
            self.stopped.wait(0.1)

    def finish(self) -> None:
        self.stopped.set()
        self.join()


def percentile(xs: list[float], q: float) -> float:
    if not xs:
        return 0.0
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(q * len(xs)))]


def stall_leader(c: Cluster) -> str:
    """/stall/'s group leader now: the node whose log names the highest term leading it. Found again at each stream
    and generation, since the leader can move under a loaded suite (N34)."""
    terms = tcp.led_terms(c.running(), "stall")
    check(bool(terms), f"a node leads /stall/'s group ({terms})")
    return max(terms, key=lambda n: terms[n])


def stall_setup(c: Cluster) -> tuple[str, Timed]:
    """rotate-stall's cluster: four nodes, /stall/ with 1 shard at 2 copies, a sender holding no copy (so never its
    leader), and the timed load running quiet. Its 64 MiB streams cross the shard's 16 MiB log bound, so they also test
    the replicas' checkpoints (docs/mechanisms/shard-checkpoint.md); stall-control runs them with no rotation."""
    c.up()
    c.index()
    settings = json.dumps({"_settings": {"number_of_shards": 1, "number_of_replicas": 1}})
    code, body = tcp.landed(lambda: tcp.http_put(c.nodes["node1"].http, "/stall/", settings), 30.0)
    check(200 <= code < 300, f"PUT /stall/ (1 shard rf 2) answers {code} ({body[:160]})")
    code, body = tcp.landed(lambda: tcp.http_put(c.nodes["node1"].http, "/stall/warm", '{"text": "warm"}'), 60.0)
    check(200 <= code < 300, f"a write lands in /stall/ ({code} {body[:160]})")
    led = stall_leader(c)
    sender = next(n for n in c.nodes if n != led and not (c.nodes[n].data / "stall" / "group").exists())
    load = Timed(c)
    load.start()
    quiet_load(load)
    load.calls.clear()
    return sender, load


def recache(c: Cluster, tag: str, *names: str) -> None:
    """A write at each named node after the record's notices settle. A notice reaching a node after its last read
    erases the record it cached, and a stream's reads after its body then ask the root under a deadline that counts
    the upload (request-deadline's A9, master's); the write caches the record again, as test_replica_checkpoint.py's
    stream does."""
    time.sleep(2.0)
    for n in names:
        code, body = tcp.landed(
            lambda n=n: tcp.http_put(c.nodes[n].http, f"/stall/warm{tag}{n}", '{"text": "warm"}'), 60.0
        )
        check(200 <= code < 300, f"a write at {n} lands before stream {tag} ({code} {body[:160]})")


def test_stall_control(binary: str, root: Path) -> None:
    """rotate-stall with no replacement: its two 64 MiB streams, each sent once, land and read back by value, the load
    meets no refusal. rotate-stall's control: what fails here fails without a rotation."""
    c = Cluster(binary, root, 4, verbose=True)
    try:
        sender, load = stall_setup(c)
        size, pace = 64 << 20, 12.0
        for g in (1, 2):
            led = stall_leader(c)
            recache(c, f"c{g}", led, sender)
            drops = cache_drops(c)
            started = time.time()
            code, body, answered, retry = put_streamed(
                c.nodes[sender].http, f"/stall/big{g}", size, pace, threading.Event()
            )
            after = cache_drops(c)
            print(
                f"  stream {g} {sender} -> {led}: {code} in {answered - started:.1f} s; cache drops {drops} -> {after}",
                flush=True,
            )
            check(
                200 <= code < 300,
                f"stream {g}: the 64 MiB stream from {sender} to {led}'s shard lands, sent once "
                f"({code} {body[:200]}{a9(code, body, retry)}; cache drops {drops} -> {after})",
            )
            st, digest = blob_digest(c.nodes[led].http, f"/stall/big{g}")
            check(
                st == 200 and digest == streamed_digest(f"/stall/big{g}", size),
                f"stream {g}: the blob reads back by value ({st})",
            )
        load.finish()
        check(
            not load.failures,
            f"no write or search refused, 5xx or timed out of {len(load.calls)} ({load.failures[:10]})",
        )
    finally:
        c.stop()


def test_rotate_stall(
    binary: str, root: Path, pace: float = 12.0, sender_too: bool = True, aborts: bool = False
) -> None:
    """A1 `rotate-stall` (D7, N16): a 64 MiB blob streamed from a node into a shard led at another, while one end's
    renewal rotates its links (a hold releases the save once the first MiB went): the stream, sent once, lands, no
    call refused, 5xx, timed out or rotate_aborted; the latencies in and out of each rotation window, for the perf
    note. Generation 2 rotates the shard's leader (the receiver), generation 3 the sender, each once.
    `slow-stream` (`aborts`, D236) paces the stream over 40 s, within its own deadline (8 s + 1 s/MiB, 72 s), across
    the receiver's rotation only: with more than drain_by (30 s) left it is aborted at drain_by, leaves no blob and
    counts one rotate_aborted at the receiver; the client's retry of the same stream, through `resent`, lands."""
    c = Cluster(binary, root, 4, verbose=True)
    report: dict[str, object] = {"runs": []}
    runs: list[dict[str, object]] = report["runs"]  # type: ignore[assignment]
    spans: list[tuple[float, float]] = []
    rotated_ends: list[str] = []
    try:
        sender, load = stall_setup(c)

        def unverified() -> dict[str, object]:
            return {p.name: (local(p) or {}).get("unverified") for p in c.running()}

        def one(generation: int, receiver: bool) -> None:
            seen = unverified()
            check(
                all(v == 0 for v in seen.values()),
                f"generation {generation}: unverified 0 at every node before it ({seen})",
            )
            rotating = stall_leader(c) if receiver else sender
            rotated_ends.append(rotating)
            hold(c, rotating, "save")
            replace(c)
            check(
                until(lambda: held_at(c, rotating) == "save", 90.0, 0.2),
                f"generation {generation}: {rotating}'s renewal under B is held before its save",
            )
            # Only the held end rotates in the window: every other node signed under B first.
            others = {int(n.removeprefix("node")) for n in c.nodes if n != rotating}

            def others_signed() -> bool:
                members = status(c).get("members", {})
                return all(members.get(i, (False, 0, 0))[2] == generation for i in others)  # type: ignore[union-attr]

            check(
                until(others_signed, 90.0, 0.5),
                f"generation {generation}: every node but {rotating} signed under B first",
            )
            led = stall_leader(c)
            recache(c, str(generation), led, sender)
            first = threading.Event()
            size = 64 << 20
            answer: list[tuple[int, str, float, float | None]] = []
            put = threading.Thread(
                target=lambda: answer.append(
                    put_streamed(c.nodes[sender].http, f"/stall/big{generation}", size, pace, first)
                ),
                daemon=True,
            )
            drops = cache_drops(c)
            started = time.time()
            put.start()
            first.wait(60.0)
            before = int((local(c.nodes[rotating]) or {}).get("rotated", 0))  # type: ignore[arg-type]
            aborted_before = int((local(c.nodes[rotating]) or {}).get("rotate_aborted", 0))  # type: ignore[arg-type]
            hold(c, rotating, None)
            released = time.time()
            put.join(pace + 150.0)
            code, body, answered, retry = answer[0] if answer else (0, "no answer", time.time(), None)
            spans.append((started - 1.0, answered + 5.0))
            drops_after = cache_drops(c)
            text = f"{code} {body[:200]}{a9(code, body, retry)}; cache drops {drops} -> {drops_after}"
            print(
                f"  generation {generation}: stream {sender} -> {led} ({rotating} rotating) {code} in "
                f"{answered - started:.1f} s; cache drops {drops} -> {drops_after}",
                flush=True,
            )
            resend = ""
            if aborts:
                # D236: a started call with more than drain_by left at a rotation is aborted there; its client retries.
                check(
                    code == 504 and "aborted" in body,
                    f"generation {generation}: the paced stream, more than drain_by left at {rotating}'s rotation, "
                    f"is aborted at drain_by ({text})",
                )
                st, _ = blob_digest(c.nodes[led].http, f"/stall/big{generation}")
                check(st == 404, f"generation {generation}: the aborted stream leaves no blob ({st})")
                now_aborted = int((local(c.nodes[rotating]) or {}).get("rotate_aborted", 0))  # type: ignore[arg-type]
                check(
                    now_aborted == aborted_before + 1,
                    f"generation {generation}: {rotating} counts the stream's abort ({aborted_before} -> {now_aborted})",
                )

                # The client's retry, unmeasured: it crosses no rotation, and the window stays the aborted stream's.
                def again() -> tuple[int, str, tuple[int, str, float, float | None]]:
                    r = put_streamed(c.nodes[sender].http, f"/stall/big{generation}", size, pace, threading.Event())
                    return r[0], f"{r[3]:g}" if r[3] is not None else "", r

                code, (_, body, retried, retry), resend = tcp.resent(again)
                text = f"{code} {body[:200]}{a9(code, body, retry)}"
                print(
                    f"  generation {generation}: the client's retry {code} in {retried - answered:.1f} s{resend}",
                    flush=True,
                )
            check(
                200 <= code < 300,
                f"generation {generation}: the 64 MiB stream from {sender} to {led}'s shard lands "
                + (f"on the client's retry{resend}" if aborts else f"across {rotating}'s rotation, sent once")
                + f" ({text})",
            )
            after = local(c.nodes[rotating]) or {}
            check(
                int(after.get("rotated", 0)) > before,
                f"generation {generation}: {rotating}'s links rotated "  # type: ignore[arg-type]
                f"({before} -> {after.get('rotated')})",
            )
            st, digest = blob_digest(c.nodes[led].http, f"/stall/big{generation}")
            check(
                st == 200 and digest == streamed_digest(f"/stall/big{generation}", size),
                f"generation {generation}: the blob reads back by value ({st})",
            )
            s = settled_at(c, generation, 120.0)
            check(s.get("step") == "settled", f"generation {generation} settles ({s.get('text')})")
            # Settle waits the rotation bound after the last report (F4), then every node narrows at apply.
            check(
                until(
                    lambda: all(len((local(p) or {}).get("bundle", [None, None])) == 1 for p in c.running()), 30.0, 0.5
                ),  # type: ignore[arg-type]
                f"generation {generation}: every node loads one CA after settle",
            )
            seen = unverified()
            check(
                all(v == 0 for v in seen.values()),
                f"generation {generation}: unverified 0 at every node across its settle ({seen})",
            )
            remaining = max(0.0, pace - (released - started))
            window = answered + 1.0 - released
            check(
                window < remaining + 5.0 + 1.0,
                f"generation {generation}: the window ({window:.1f} s) within the stream's rest ({remaining:.1f} s) plus a dial",
            )
            inside = [x for x in load.calls if released <= x[0] <= answered + 1.0]
            runs.append(
                {
                    "generation": generation,
                    "rotating": rotating,
                    "sender": sender,
                    "leader": led,
                    "window_s": round(window, 3),
                    "stream_rest_s": round(remaining, 3),
                    "stream_status": code,
                    "stream_s": round(answered - started, 3),
                    "cache_drops": [drops, drops_after],
                    "inside": latencies(inside),
                    "raw_inside": [[round(x[0] - released, 3), round(x[1], 4), x[2], x[3], x[4]] for x in inside],
                }
            )
            print(
                f"  generation {generation}: {json.dumps({k: v for k, v in runs[-1].items() if k != 'raw_inside'})}",
                flush=True,
            )

        one(2, receiver=True)
        if sender_too:
            one(3, receiver=False)
        load.finish()
        # Outside: every load call placed in no generation's stream span (started - 1 s to its answer + 5 s).
        report["outside"] = latencies([x for x in load.calls if not any(a <= x[0] <= b for a, b in spans)])
        print(f"  outside every stream: {json.dumps(report['outside'])}", flush=True)
        check(
            not load.failures,
            f"no write or search refused, 5xx or timed out of {len(load.calls)} ({load.failures[:10]})",
        )
        aborted = {p.name: (local(p) or {}).get("rotate_aborted") for p in c.running()}
        # slow-stream: the receiver's one abort is the stream's (D236); any other is a load call's.
        want = {p.name: int(aborts and p.name == rotated_ends[0]) for p in c.running()}
        check(
            aborted == want,
            f"rotate_aborted {'1 at ' + rotated_ends[0] + ' and 0 elsewhere' if aborts else '0 at every node'} ({aborted})",
        )
    finally:
        if out := os.environ.get("CA_STALL_REPORT"):
            Path(out).write_text(json.dumps(report, indent=1) + "\n")
        c.stop()


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    binary, case = sys.argv[1], sys.argv[2]
    cases = {
        "live": test_live,
        "live-file": partial(test_live, with_file=True),
        "baseline": partial(test_live, baseline=True),
        "blip": test_blip,
        "down-during": test_down_during,
        "down-before": test_down_before,
        **{f"crash-K{k}": partial(test_crash, point=f"K{k}") for k in range(1, 7)},
        "crash-save": test_crash_save,
        "late-save": test_late_save,
        "partition-K3": partial(test_partition, point="K3"),
        "partition-K5": partial(test_partition, point="K5"),
        "partition-through-settle": test_partition_through_settle,
        "quorum-loss-trusting": test_quorum_loss_trusting,
        "cold-trusting": partial(test_cold, step="trusting"),
        "cold-resigning": partial(test_cold, step="resigning"),
        "rotate-stall": test_rotate_stall,
        "stall-control": test_stall_control,
        "slow-stream": partial(test_rotate_stall, pace=40.0, sender_too=False, aborts=True),
    }
    if case not in cases:
        print(__doc__, file=sys.stderr)
        return 2
    lifetime = {"late-save": LATE_LIFETIME, "cold-trusting": COLD_LIFETIME, "cold-resigning": COLD_LIFETIME}.get(
        case, LIFETIME
    )
    os.environ["XAPIAND_CLUSTER_CERT_LIFETIME"] = str(lifetime)  # a test build's switches
    os.environ["XAPIAND_CLUSTER_CA_DEADLINE"] = str(20 if case in ("down-before", "late-save") else DEADLINE)
    if case not in ("live", "live-file", "rotate-stall", "slow-stream"):
        os.environ["XAPIAND_CLUSTER_CA_DRAINED_MS"] = "5000"  # the rotation bound (35 s) the three keep
    if case == "blip":
        os.environ["XAPIAND_CLUSTER_CA_WINDOW_MS"] = "0"
    elif case == "quorum-loss-trusting":
        os.environ["XAPIAND_CLUSTER_CA_WINDOW_MS"] = "2000"
    root = Path(tempfile.mkdtemp(prefix=f"ca_replace.{case}.", dir=os.getcwd()))

    def run(binary: str, root: Path) -> None:
        check_pair_rule()
        try:
            cases[case](binary, root)
        except Unmet:
            pass

    try:
        return tcp.spawn_user.as_node_user(root, partial(tcp.run_case, run, binary, case, root))
    finally:
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
