"""CA replacement as processes (docs/mechanisms/ca-replace.md; design docs/design/ca-replace.md).

live           four nodes (three root voters), a 3-shard rf 2 index written and searched at every node through a
               replacement with a generated CA: no write or search refused, the pair check throughout, every node's
               node.pem under B and ca.pem B alone, no ca.key at the founder, every old token revoked, a mint during
               trusting answered 409, an A-signed node.pem's dial closed after 0 bytes, unverified and rotate_aborted 0,
               rotated above 0 (A1)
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

  test_ca_replace.py XAPIAND_BINARY CASE
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_cluster_process as tcp
from test_cluster_process import CLUSTER_ID, Process, check, dial_as, free_port, root_grown, until

LIFETIME = 600  # seconds: no routine renewal inside a case
DEADLINE = 60  # seconds: both of the driver's deadlines, by switch (down-before: 20)


class Cluster:
    """`count` nodes, node1 founding, the root grown to three voters; restart() keeps a node's data."""

    def __init__(self, binary: str, root: Path, count: int) -> None:
        self.binary, self.root = binary, root
        self.ports = {f"node{i}": free_port() for i in range(1, count + 1)}
        self.http = {name: free_port() for name in self.ports}
        self.nodes: dict[str, Process] = {}
        self.cluster = b""

    def args(self, name: str) -> list[str]:
        seeds = [a for n, port in self.ports.items() if n != name for a in ("--seed", f"127.0.0.1:{port}")]
        return ["--cluster-port", str(self.ports[name]), "--no-multicast"] + (seeds if name != "node1" else [])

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
        return [p for p in self.nodes.values() if p.process.poll() is None]

    def up(self) -> str:
        one = self.start("node1")
        check(one.ready(), "node1 founds and answers GET /")
        found = CLUSTER_ID.search(one.text())
        self.cluster = bytes.fromhex(found.group(1)) if found else b""
        token = one.create()
        for name in list(self.ports)[1:]:
            check(self.start(name, token).ready(), f"{name} joins")
        check(root_grown(list(self.nodes.values()), 3, 120.0), "the root grows to three voters")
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


class PairCheck(threading.Thread):
    """Every ~0.5 s at every running node: for each ordered pair (i, j), j's leaf issuer pin in i's loaded bundle;
    Links' `unverified` 0 at every node until `settled` is set."""

    def __init__(self, c: Cluster) -> None:
        super().__init__(daemon=True)
        self.c, self.stopped, self.settled = c, threading.Event(), threading.Event()
        self.failures: list[str] = []
        self.samples = 0

    def run(self) -> None:
        while not self.stopped.is_set():
            seen = {p.name: local(p) for p in self.c.running()}
            seen = {n: s for n, s in seen.items() if s is not None}
            for i, si in seen.items():
                for j, sj in seen.items():
                    if i != j and sj.get("issuer") not in si["bundle"]:  # type: ignore[operator]
                        self.failures.append(f"{j}'s issuer {sj.get('issuer')} outside {i}'s bundle {si['bundle']}")
                if not self.settled.is_set() and si.get("unverified", 0):
                    self.failures.append(f"{i}: unverified {si.get('unverified')} before settle")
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


def hold(c: Cluster, name: str, point: str | None) -> None:
    path = c.state(name) / "ca-hold"
    if point is None:
        path.unlink(missing_ok=True)
    else:
        path.write_text(point + "\n")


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
        id2 = node_id(c.nodes["node2"])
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
        # The load counts from a quiet 3 s: shard groups still electing answer not_leader before it.
        quiet_since, waited = time.time(), time.time() + 60.0
        while time.time() < waited and time.time() - quiet_since < 3.0:
            seen = len(load.failures)
            time.sleep(0.5)
            if len(load.failures) != seen:
                quiet_since = time.time()
        check(time.time() - quiet_since >= 3.0, f"the load runs 3 s with no refusal ({load.failures[-3:]})")
        warm = len(load.failures)
        load.failures.clear()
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
            f"the pair check holds over {pairs.samples} samples ({pairs.failures[:3]})",
        )
        file_checks(c, new_pin, "live")
        listed = tcp.at_leader(c.running(), "list")
        check(
            " revoked" in listed.stdout or "\trevoked" in listed.stdout,
            f"the token made before is revoked ({listed.stdout.strip()})",
        )
        rotated = sum(int((local(p) or {}).get("rotated", 0)) for p in c.running())  # type: ignore[arg-type]
        unverified = sum(int((local(p) or {}).get("unverified", 0)) for p in c.running())  # type: ignore[arg-type]
        check(rotated > 0 and unverified == 0, f"links rotated ({rotated}) and none closed unverified ({unverified})")
        shutil.copy(c.state("node2") / "ca.pem", old / "ca.pem")  # this end trusts B: node1 judges the A leaf
        got = dial_as(c.ports["node1"], old, id2, c.cluster)
        check(
            got == "closed after 0 bytes" or "unknown ca" in got,
            f"node2's A-signed node.pem dials node1: refused in TLS or closed after 0 bytes ({got})",
        )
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
        check(not pairs.failures, f"the pair check holds ({pairs.failures[:3]})")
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
        check(not pairs.failures, f"{point}: the pair check holds over {pairs.samples} samples ({pairs.failures[:3]})")
    finally:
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
    }
    os.environ["XAPIAND_CLUSTER_CERT_LIFETIME"] = str(LIFETIME)  # a test build's switches
    os.environ["XAPIAND_CLUSTER_CA_DEADLINE"] = str(20 if case == "down-before" else DEADLINE)
    if case == "blip":
        os.environ["XAPIAND_CLUSTER_CA_WINDOW_MS"] = "0"
    root = Path(tempfile.mkdtemp(prefix=f"ca_replace.{case}.", dir=os.getcwd()))
    try:
        return tcp.spawn_user.as_node_user(root, partial(tcp.run_case, cases[case], binary, case, root))
    finally:
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
