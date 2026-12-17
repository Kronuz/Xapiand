"""Certificate renewal (docs/mechanisms/cert-renewal.md; design docs/design/cluster-membership.md, "M8's lifecycle").

exchange       the renewal exchange (DTJN0002 with a member's saved key and no secret) at a member that relays and at
               the root leader issues a certificate for the same node and key with the token used up; a stranger's key
               with no secret is refused `token`; the old and the renewed certificate both get a hello from a member
               (the overlap); after `node remove`, the removed key's renewal is refused `retired` and its dial is
               closed after 0 bytes (S1's probe) (A2, A3)

  test_cert_renewal.py XAPIAND_BINARY CASE
"""

from __future__ import annotations

import calendar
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
    cases = {"exchange": test_exchange}
    os.environ["XAPIAND_CLUSTER_CERT_LIFETIME"] = str(LIFETIME)  # a test build's switch
    root = Path(tempfile.mkdtemp(prefix=f"cert_renewal.{case}.", dir=os.getcwd()))
    try:
        return tcp.spawn_user.as_node_user(root, partial(tcp.run_case, cases[case], binary, case, root))
    finally:
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
