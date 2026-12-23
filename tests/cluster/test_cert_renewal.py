"""Certificate renewal (docs/mechanisms/cert-renewal.md; design docs/design/cluster-membership.md, "M8's lifecycle").

links          three nodes at a LINKED_LIFETIME-second certificate lifetime, a 3-shard index spread over them, a node
               restarted each lifetime: over four lifetimes every node's node.pem is renewed (a new serial, notBefore
               later, the CA as issuer, its own key, valid L + min(1 h, L/12)) and every write and search at every node
               lands; past the first certificates' notAfter the restarted nodes still link (A1)
crash          a node SIGKILLed around its renewal point, again and again, restarts with a node.pem that loads (its key,
               the CA, unexpired), and writes land at it; one stopped past its notAfter renews as it starts (A2)
cold           three root voters, two killed: the third, hearing no root leader past its renewal point, renews from its
               own copy of the root (a new serial, the CA as issuer) (D3)
closed         a closed founder (a cluster of one) stays closed past its notAfter, then a token opens its port: as the
               root leader it renews in process, and a second node joins it with the token (R1)
single         an open cluster of one, stopped past its notAfter and started again: the root's one voter renews in
               process (R1)
exchange       the renewal exchange (DTJN0002 with a member's saved key and no secret) at a member that relays and at
               the root leader issues a certificate for the same node and key with the token used up; a stranger's key
               with no secret is refused `token`; the old and the renewed certificate both get a hello from a member
               (the overlap); after `node remove`, the removed key's renewal is refused `retired` and its dial is
               closed after 0 bytes (S1's probe) (A2, A3)

  test_cert_renewal.py XAPIAND_BINARY CASE
"""

from __future__ import annotations

import calendar
import json
import os
import re
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import time
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_cluster_process as tcp
from test_cluster_process import CLUSTER_ID, Process, check, dial_as, free_port, root_grown, until

LIFETIME = 240  # seconds: the issuer's retry window is LIFETIME / 12
LINKED_LIFETIME = 30  # links, crash, cold: R at 2/3 L less up to L/12 of jitter
RETRY = LIFETIME // 12
JOIN_FAULTS = ["token", "malformed", "refused", "ca", "issued", "version", "cluster"]  # consensus JoinFault


def frame(s: ssl.SSLSocket) -> bytes:
    """One DTJN0002 frame: a 4-byte little-endian length and its bytes."""

    def exactly(n: int) -> bytes:
        got = b""
        while len(got) < n:
            chunk = s.recv(n - len(got))
            if not chunk:
                raise ConnectionError(f"closed after {len(got)} of {n} bytes")
            got += chunk
        return got

    (size,) = struct.unpack("<I", exactly(4))
    return exactly(size)


def renew(port: int, key: Path, cluster: bytes, node: int, secret: bytes = b"") -> tuple[str, int, bytes]:
    """A renewal by the join exchange at `port`: the CSR of `key` and `secret` (none for a renewal), asking for `node`.
    ("issued", node, certificate DER) or ("<fault>", 0, reason)."""
    csr = subprocess.run(
        ["openssl", "req", "-new", "-key", str(key), "-subj", "/CN=joiner", "-outform", "DER"],
        capture_output=True,
        check=True,
    ).stdout
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE  # the member is the cluster's: this harness dials its own nodes
    with socket.create_connection(("127.0.0.1", port), timeout=10) as raw:
        raw.sendall(b"DTJN0002")
        with ctx.wrap_socket(raw) as s:
            s.settimeout(15)
            offer = frame(s)
            if offer[:16] != cluster:
                return ("cluster", 0, b"")
            detail = b"renewal"
            request = cluster + bytes([len(secret)]) + secret + struct.pack("<QI", node, len(detail)) + detail + csr
            s.sendall(struct.pack("<I", len(request)) + request)
            answer = frame(s)
    fault, size = answer[0], answer[1]
    reason = answer[2 : 2 + size]
    (issued,) = struct.unpack("<Q", answer[2 + size : 10 + size])
    if fault:
        return (JOIN_FAULTS[fault - 1], 0, reason)
    return ("issued", issued, answer[10 + size :])


def openssl_text(*args: str, data: bytes | None = None) -> str:
    return subprocess.run(["openssl", *args], input=data, capture_output=True, check=True).stdout.decode()


def public_key(certificate: bytes | None = None, key: Path | None = None) -> str:
    """The PEM of a DER certificate's public key, or of a private key file's."""
    if key is not None:
        return openssl_text("pkey", "-in", str(key), "-pubout")
    return openssl_text("x509", "-inform", "DER", "-noout", "-pubkey", data=certificate)


def not_before(certificate: bytes) -> float:
    line = openssl_text("x509", "-inform", "DER", "-noout", "-startdate", data=certificate).strip()
    return calendar.timegm(time.strptime(line.split("=", 1)[1].replace(" GMT", ""), "%b %d %H:%M:%S %Y"))


def pem_to_der(path: Path) -> bytes:
    return subprocess.run(
        ["openssl", "x509", "-in", str(path), "-outform", "DER"], capture_output=True, check=True
    ).stdout


def certificate(state: Path) -> dict[str, str]:
    """node.pem's serial, issuer, notBefore and notAfter (as seconds), and public key; {} when it does not read."""
    try:
        text = openssl_text(
            "x509", "-in", str(state / "node.pem"), "-noout", "-serial", "-issuer", "-startdate", "-enddate"
        )
    except (subprocess.CalledProcessError, OSError):
        return {}
    out = dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
    for k in ("notBefore", "notAfter"):
        out[k] = str(calendar.timegm(time.strptime(out[k].replace(" GMT", ""), "%b %d %H:%M:%S %Y")))
    out["key"] = openssl_text("x509", "-in", str(state / "node.pem"), "-noout", "-pubkey")
    return out


def ca_subject(state: Path) -> str:
    return openssl_text("x509", "-in", str(state / "ca.pem"), "-noout", "-subject").split("=", 1)[1].strip()


def valid_renewal(c: dict[str, str], state: Path, lifetime: int) -> str:
    """'' when `c` is a renewal-shaped certificate of `state`'s key and CA for `lifetime`; else what is off."""
    if not c:
        return "node.pem does not read"
    backdate = min(3600, lifetime // 12)
    span = int(c["notAfter"]) - int(c["notBefore"])
    if c["issuer"].strip() != ca_subject(state):
        return f"issuer {c['issuer']} is not the CA {ca_subject(state)}"
    if c["key"] != public_key(key=state / "node.key"):
        return "its key is not node.key"
    if abs(span - (lifetime + backdate)) > 2:
        return f"valid {span} s, not L + backdate = {lifetime + backdate} s"
    return ""


class Cluster:
    """Three nodes at LINKED_LIFETIME, `root` voters each, node1 founding; restart() keeps a node's data."""

    def __init__(self, binary: str, root: Path) -> None:
        self.binary, self.root = binary, root
        self.ports = {f"node{i}": free_port() for i in range(1, 4)}
        self.http = {name: free_port() for name in self.ports}
        self.nodes: dict[str, Process] = {}

    def args(self, name: str) -> list[str]:
        seeds = [a for n, port in self.ports.items() if n != name for a in ("--seed", f"127.0.0.1:{port}")]
        return ["--cluster-port", str(self.ports[name]), "--no-multicast"] + (seeds if name != "node1" else [])

    def start(self, name: str, token: str | None = None) -> Process:
        p = Process(self.binary, self.root, name, self.args(name), token=token, http=self.http[name])
        self.nodes[name] = p
        return p

    def restart(self, name: str, kill: bool = False) -> Process:
        old = self.nodes[name]
        if kill:
            old.process.kill()
            old.process.wait()
        else:
            old.stop()
        return self.start(name)

    def state(self, name: str) -> Path:
        return self.nodes[name].data / ".xapiand" / "cluster"

    def up(self) -> None:
        one = self.start("node1")
        check(one.ready(), "node1 founds and answers GET /")
        token = one.create("--uses", "2")
        for name in ("node2", "node3"):
            check(self.start(name, token).ready(), f"{name} joins")
        check(root_grown(list(self.nodes.values()), 3, 120.0), "the root grows to three voters")

    def stop(self) -> None:
        for p in self.nodes.values():
            p.stop()


def write_and_search(c: Cluster, n: int, failures: list[str]) -> None:
    """Writes doc `n` at each node and searches the index at each node, each retried while 503 for 10 s."""
    for name, p in c.nodes.items():
        if p.process.poll() is not None:
            continue
        status, body = tcp.landed(
            partial(tcp.http_put, p.http, f"/links/doc{n}{name}", json.dumps({"text": f"alpha {n}"})), 10.0
        )
        if not 200 <= status < 300:
            failures.append(f"write doc{n}{name} at {name}: {status} {body[:160]}")
        status, answer = tcp.fan_answer(p.http, "/links/:count", {"_query": {"text": "alpha"}})
        if status != 200:
            failures.append(f"count at {name}: {status} {str(answer)[:160]}")


def test_links(binary: str, root: Path) -> None:
    c = Cluster(binary, root)
    try:
        c.up()
        settings = json.dumps({"_settings": {"number_of_shards": 3, "number_of_replicas": 0}})
        status, body = tcp.landed(lambda: tcp.http_put(c.nodes["node1"].http, "/links/", settings), 30.0)
        check(200 <= status < 300, f"PUT /links/ with 3 shards answers {status} ({body[:200]})")
        first = {name: certificate(c.state(name)) for name in c.nodes}
        first_expiry = max(int(x.get("notAfter", "0")) for x in first.values())
        serials: dict[str, set[str]] = {name: {x.get("serial", "")} for name, x in first.items()}
        bad: dict[str, str] = {}
        failures: list[str] = []
        end = time.time() + 4 * LINKED_LIFETIME
        restarts, n, next_restart = 0, 0, time.time() + LINKED_LIFETIME
        names = list(c.nodes)
        while time.time() < end:
            n += 1
            write_and_search(c, n, failures)
            for name in names:
                x = certificate(c.state(name))
                if x.get("serial") not in serials[name]:
                    serials[name].add(x.get("serial", ""))
                    if why := valid_renewal(x, c.state(name), LINKED_LIFETIME):
                        bad[name] = why
                    elif int(x["notBefore"]) <= int(first[name].get("notBefore", "0")):
                        bad[name] = "a renewed notBefore no later than the first"
            if time.time() >= next_restart:
                name = names[restarts % len(names)]
                restarts += 1
                next_restart += LINKED_LIFETIME
                check(c.restart(name).ready(), f"{name} restarts ({restarts})")
            time.sleep(1.0)
        check(time.time() > first_expiry, "the run outlives the first certificates")
        for name in names:
            check(
                len(serials[name]) >= 4,
                f"{name}'s certificate renews at least three times ({len(serials[name])} serials)",
            )
            check(name not in bad, f"{name}'s renewals are its key's, the CA's, for L ({bad.get(name, '')})")
        check(restarts >= 3, f"three nodes restart past the first certificates ({restarts})")
        check(not failures, f"every write and search at every node lands ({len(failures)} failed: {failures[:3]})")
    finally:
        c.stop()


def test_crash(binary: str, root: Path) -> None:
    c = Cluster(binary, root)
    try:
        c.up()
        settings = json.dumps({"_settings": {"number_of_shards": 3, "number_of_replicas": 0}})
        status, body = tcp.landed(lambda: tcp.http_put(c.nodes["node1"].http, "/links/", settings), 30.0)
        check(200 <= status < 300, f"PUT /links/ answers {status} ({body[:200]})")
        failures: list[str] = []
        # Kills at offsets around node3's renewal point R (notBefore + 2/3 L, less up to L/12 of jitter).
        for k, offset in enumerate((-3.0, -1.5, -0.5, 0.0, 0.3, 0.8, 1.5)):
            x = certificate(c.state("node3"))
            at = int(x.get("notBefore", "0")) + LINKED_LIFETIME * 2 / 3 + offset
            time.sleep(max(0.0, at - time.time()))
            check(c.restart("node3", kill=True).ready(), f"node3 restarts after a kill {offset:+} s from R ({k})")
            x = certificate(c.state("node3"))
            check(
                not valid_renewal(x, c.state("node3"), LINKED_LIFETIME) and int(x["notAfter"]) > time.time(),
                f"node3's node.pem loads after the kill {offset:+} s from R: its key, the CA, unexpired "
                f"({valid_renewal(x, c.state('node3'), LINKED_LIFETIME) or x.get('notAfter')})",
            )
            write_and_search(c, k, failures)
        # Stopped past its notAfter: it renews as it starts, and links.
        old = certificate(c.state("node3"))
        c.nodes["node3"].stop()
        time.sleep(max(0.0, int(old.get("notAfter", "0")) + 2 - time.time()))
        check(c.start("node3").ready(), "node3 starts past its certificate's notAfter")
        renewed = until(lambda: certificate(c.state("node3")).get("serial") not in ("", old.get("serial")), 20.0, 0.5)
        x = certificate(c.state("node3"))
        check(renewed and int(x.get("notAfter", "0")) > time.time(), f"node3 renews as it starts ({x.get('notAfter')})")
        write_and_search(c, 99, failures)
        check(not failures, f"writes and searches land between the kills ({len(failures)} failed: {failures[:3]})")
    finally:
        c.stop()


def test_cold(binary: str, root: Path) -> None:
    c = Cluster(binary, root)
    try:
        c.up()
        leader = tcp.root_leader(list(c.nodes.values()))
        check(leader is not None, "the root has a leader")
        if leader is None:
            return
        # The survivor is a follower: the leader and the other voter are killed, so it hears no leader.
        survivor = next(name for name, p in c.nodes.items() if p is not leader)
        for name, p in c.nodes.items():
            if name != survivor:
                p.process.kill()
                p.process.wait()
        state = c.state(survivor)
        old = certificate(state)
        renewed = until(
            lambda: certificate(state).get("serial") not in ("", old.get("serial")), 1.5 * LINKED_LIFETIME, 0.5
        )
        x = certificate(state)
        check(
            renewed,
            f"{survivor}, a root voter hearing no leader, renews from its copy ({old.get('serial')} -> {x.get('serial')})",
        )
        check(
            not valid_renewal(x, state, LINKED_LIFETIME),
            f"its key, the CA, for L ({valid_renewal(x, state, LINKED_LIFETIME)})",
        )
    finally:
        c.stop()


def renewed_from(state: Path, old: dict[str, str], seconds: float) -> bool:
    return until(lambda: certificate(state).get("serial") not in ("", old.get("serial")), seconds, 0.5)


def test_closed(binary: str, root: Path) -> None:
    p1, p2 = free_port(), free_port()
    one = Process(binary, root, "node1", ["--cluster-port", str(p1), "--no-multicast"])
    nodes = [one]
    try:
        check(one.ready(), "node1 founds closed")
        state = one.data / ".xapiand" / "cluster"
        old = certificate(state)
        time.sleep(max(0.0, int(old.get("notAfter", "0")) + 3 - time.time()))
        check(time.time() > int(old.get("notAfter", "0")), "node1 stays closed past its notAfter")
        token = one.create("--uses", "1")  # opens its port: listen() starts the renewal
        ok = renewed_from(state, old, 3 * LINKED_LIFETIME)
        x = certificate(state)
        check(
            ok and not valid_renewal(x, state, LINKED_LIFETIME) and int(x.get("notAfter", "0")) > time.time(),
            f"node1, opened past its notAfter, renews ({old.get('serial')} -> {x.get('serial')}: "
            f"{valid_renewal(x, state, LINKED_LIFETIME)})",
        )
        check("renews from its copy of the root: it leads the root" in one.text(), "node1 logs its in-process renewal")
        args2 = ["--cluster-port", str(p2), "--no-multicast", "--seed", f"127.0.0.1:{p1}"]
        two = Process(binary, root, "node2", args2, token=token)
        nodes.append(two)
        check(two.ready(60.0), "node2 joins node1 with the token")
        check("the token is refused: ca" not in two.text(), "node2's join is never refused `ca`")
    finally:
        for p in nodes:
            p.stop()


def test_single(binary: str, root: Path) -> None:
    p1 = free_port()
    args = ["--cluster-port", str(p1), "--no-multicast"]
    one = Process(binary, root, "node1", args)
    try:
        check(one.ready(), "node1 founds")
        one.create("--uses", "1")  # opens its port: an open cluster of one
        state = one.data / ".xapiand" / "cluster"
        time.sleep(2)
        old = certificate(state)
        one.stop()
        time.sleep(max(0.0, int(old.get("notAfter", "0")) + 3 - time.time()))
        one = Process(binary, root, "node1", args)
        check(one.ready(), "node1 starts past its notAfter")
        ok = renewed_from(state, old, 3 * LINKED_LIFETIME)
        x = certificate(state)
        check(
            ok and not valid_renewal(x, state, LINKED_LIFETIME) and int(x.get("notAfter", "0")) > time.time(),
            f"node1, the root's one voter, renews past its notAfter ({old.get('serial')} -> {x.get('serial')}: "
            f"{valid_renewal(x, state, LINKED_LIFETIME)})",
        )
    finally:
        one.stop()


def test_exchange(binary: str, root: Path) -> None:
    ports = {f"node{i}": free_port() for i in range(1, 5)}
    seed1 = f"127.0.0.1:{ports['node1']}"
    nodes: list[Process] = []

    def start(name: str, token: str | None) -> Process:
        args = ["--cluster-port", str(ports[name]), "--no-multicast"] + (["--seed", seed1] if name != "node1" else [])
        p = Process(binary, root, name, args, token=token)
        nodes.append(p)
        return p

    try:
        one = start("node1", None)
        check(one.ready(), "node1 founds and answers GET /")
        m = CLUSTER_ID.search(one.text())
        cluster = bytes.fromhex(m.group(1)) if m else bytes(16)
        token = one.create("--uses", "3")  # nodes 2 to 4 use it up
        two, three, four = (start(f"node{i}", token) for i in range(2, 5))
        for p in (two, three, four):
            check(p.ready(), f"{p.name} joins")
        check(root_grown(nodes, 3, 120.0), "the root grows to three voters")
        found = re.search(r"joined cluster [0-9a-f]{32} as node (\d+)", four.text())
        id4 = int(found.group(1)) if found else 0
        state4 = four.data / ".xapiand" / "cluster"
        old = pem_to_der(state4 / "node.pem")
        renewed = old
        time.sleep(RETRY + 1)  # past the issuer's retry window, which answers the join's certificate again

        # Who signs: any member relays to the root leader, which signs for the key's node; no token use is left.
        for p in (two, one):
            got, node, cert = renew(ports[p.name], state4 / "node.key", cluster, id4)
            check(
                got == "issued" and node == id4,
                f"node4's key renews at {p.name} as node {id4}: {got} {node} {cert[:80]!r}",
            )
            if got == "issued":
                check(
                    public_key(cert) == public_key(key=state4 / "node.key"),
                    f"the certificate {p.name} relayed is node4's key",
                )
                check(not_before(cert) > not_before(old), f"the certificate {p.name} relayed is newer than the join's")
                renewed = cert
        stranger = root / "stranger.key"
        subprocess.run(
            ["openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", str(stranger)],
            check=True,
        )
        got, _, reason = renew(ports["node2"], stranger, cluster, 0)
        check(got == "token", f"a stranger's key with no secret is refused `token` ({got} {reason!r})")

        # Overlap: a member answers the old and the renewed certificate alike (the same key and CA).
        copy = root / "node4-renewed"
        copy.mkdir()
        for name in ("node.key", "ca.pem"):
            shutil.copy2(state4 / name, copy / name)
        (copy / "node.pem").write_text(openssl_text("x509", "-inform", "DER", data=renewed))
        for state, what in ((state4, "the old"), (copy, "the renewed")):
            r = dial_as(ports["node2"], state, id4, cluster)
            check(r == "hello", f"{what} certificate of node4 gets a hello from node2 ({r})")

        # A removed node cannot renew, and S1's probe still closes its dial after 0 bytes.
        four.process.kill()
        four.process.wait()
        check(until(lambda: f"node {id4} suspect -> down" in one.text(), 15.0), f"node1 logs node {id4} down")
        r = one.call("node", "remove", str(id4))
        for _ in range(50):
            if r.returncode == 0:
                break
            time.sleep(0.2)
            r = one.call("node", "remove", str(id4))
        check(
            r.returncode == 0 and f"node {id4} retired" in r.stdout,
            f"node remove {id4} retires it: {(r.stdout + r.stderr).strip()}",
        )
        for p in (two, one):
            got, _, reason = renew(ports[p.name], state4 / "node.key", cluster, id4)
            check(
                got == "refused" and reason == b"retired",
                f"the removed node4's renewal at {p.name} is refused `retired` ({got} {reason!r})",
            )
        for p in (one, two, three):
            for state, what in ((state4, "old"), (copy, "renewed")):
                r = ""

                def closed(port: int = ports[p.name], state: Path = state) -> bool:
                    nonlocal r
                    r = dial_as(port, state, id4, cluster)
                    return r == "closed after 0 bytes"

                check(
                    until(closed, 5.0, 0.25),
                    f"the removed node4's {what} certificate dials {p.name}: closed after 0 bytes ({r})",
                )
    finally:
        for p in nodes:
            p.stop()


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    binary, case = sys.argv[1], sys.argv[2]
    cases = {
        "exchange": test_exchange,
        "links": test_links,
        "crash": test_crash,
        "cold": test_cold,
        "closed": test_closed,
        "single": test_single,
    }
    lifetime = LIFETIME if case == "exchange" else LINKED_LIFETIME
    os.environ["XAPIAND_CLUSTER_CERT_LIFETIME"] = str(lifetime)  # a test build's switch
    root = Path(tempfile.mkdtemp(prefix=f"cert_renewal.{case}.", dir=os.getcwd()))
    try:
        return tcp.spawn_user.as_node_user(root, partial(tcp.run_case, cases[case], binary, case, root))
    finally:
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
