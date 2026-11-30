#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The server's startup running the cluster side (src/manager.cc start_cluster, src/cluster/server.h).

single   no cluster option: the process listens on its HTTP port alone, opens no UDP socket and
         makes no root directory, as a server without a cluster always did
three    three processes from one seed (--seed) form one directory of three; a killed node is
         logged `down` by the root leader within 2 s; every node stops on SIGTERM

  test_cluster_process.py XAPIAND_BINARY CASE
"""

from __future__ import annotations

import os
import re
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from collections.abc import Callable
from pathlib import Path

FAILURES: list[str] = []


def check(ok: bool, what: str) -> bool:
    print(("  ok:   " if ok else "  FAIL: ") + what, flush=True)
    if not ok:
        FAILURES.append(what)
    return ok


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def until(probe: Callable[[], bool], seconds: float, step: float = 0.05) -> bool:
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if probe():
            return True
        time.sleep(step)
    return probe()


class Process:
    def __init__(self, binary: str, root: Path, name: str, args: list[str]) -> None:
        self.name = name
        self.http = free_port()
        self.data = root / name
        self.data.mkdir(parents=True)
        self.log = root / f"{name}.log"
        argv = [binary, "--name", name, "--port", str(self.http), "--bind-address", "127.0.0.1", "-D", str(self.data), *args]
        with self.log.open("wb") as out:
            self.process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=out)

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

        return until(answered, seconds, 0.25) and self.process.poll() is None

    def stop(self, seconds: float = 30.0) -> int | None:
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(seconds)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
                return None
        return self.process.returncode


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
    out = subprocess.run(["lsof", "-nP", "-a", "-p", str(pid), "-i"], capture_output=True, text=True, check=False).stdout
    listening = {int(m.group(1)) for m in re.finditer(r"TCP \S*:(\d+) \(LISTEN\)", out)}
    udp = sum(1 for line in out.splitlines() if " UDP " in line)
    return listening, udp


def openssl(*args: str) -> None:
    subprocess.run(["openssl", *args], check=True, capture_output=True)


def certificates(directory: Path, cluster: str, nodes: int) -> None:
    """A P-256 cluster CA and one leaf per node naming spiffe://<cluster>/xapiand/node/<n>."""
    directory.mkdir(parents=True)
    ca_key, ca = directory / "ca.key", directory / "ca.pem"
    openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(ca_key))
    (directory / "ca.ext").write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n")
    openssl("req", "-new", "-key", str(ca_key), "-subj", "/CN=cluster CA", "-out", str(directory / "ca.csr"))
    openssl(
        "x509",
        "-req",
        "-in",
        str(directory / "ca.csr"),
        "-signkey",
        str(ca_key),
        "-days",
        "2",
        "-extfile",
        str(directory / "ca.ext"),
        "-out",
        str(ca),
    )
    for n in range(1, nodes + 1):
        key, csr, ext = directory / f"node{n}.key", directory / f"node{n}.csr", directory / f"node{n}.ext"
        openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", str(key))
        os.chmod(key, 0o600)
        openssl("req", "-new", "-key", str(key), "-subj", f"/CN=node{n}", "-out", str(csr))
        ext.write_text(
            "basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
            "extendedKeyUsage=serverAuth,clientAuth\n"
            f"subjectAltName=DNS:localhost,URI:spiffe://{cluster}/xapiand/node/{n}\n"
        )
        openssl(
            "x509",
            "-req",
            "-in",
            str(csr),
            "-CA",
            str(ca),
            "-CAkey",
            str(ca_key),
            "-CAcreateserial",
            "-days",
            "2",
            "-extfile",
            str(ext),
            "-out",
            str(directory / f"node{n}.pem"),
        )


def test_single(binary: str, root: Path) -> None:
    node = Process(binary, root, "solo", [])
    try:
        check(node.ready(), "a server with no cluster option answers GET /")
        listening, udp = sockets(node.process.pid)
        check(listening == {node.http}, f"it listens on its HTTP port alone ({sorted(listening)}, HTTP {node.http})")
        check(udp == 0, f"it holds no UDP socket ({udp})")
        check(not (node.data / ".xapiand" / "root").exists(), "it makes no root directory")
        check("cluster" not in node.text().lower().replace("cluster_name", ""), "it logs nothing of a cluster")
    finally:
        check(node.stop() == 0, "it exits 0 on SIGTERM")


def test_three(binary: str, root: Path) -> None:
    tls = root / "tls"
    certificates(tls, secrets.token_hex(16), 3)
    port1 = free_port()

    def args(n: int) -> list[str]:
        a = [
            "--cluster-cert",
            str(tls / f"node{n}.pem"),
            "--cluster-key",
            str(tls / f"node{n}.key"),
            "--cluster-ca",
            str(tls / "ca.pem"),
            "--no-multicast",
        ]
        a += ["--cluster-port", str(port1)] if n == 1 else ["--cluster-port", str(free_port()), "--seed", f"127.0.0.1:{port1}"]
        return a

    nodes = [Process(binary, root, "node1", args(1))]
    try:
        check(nodes[0].ready(), "node1 answers GET /")
        nodes += [Process(binary, root, f"node{n}", args(n)) for n in (2, 3)]
        for node in nodes[1:]:
            check(node.ready(), f"{node.name} answers GET /")
        three = re.compile(r"cluster: directory version \d+, 3 members")
        for node in nodes:
            check(until(lambda node=node: bool(three.search(node.text())), 10.0), f"{node.name} applies a directory of three")
        check((tls.parent / "node1" / ".xapiand" / "root").is_dir(), "node1, the founder's id, holds the root group")
        check(not (tls.parent / "node2" / ".xapiand" / "root").exists(), "node2 holds no root replica")
        listening, _ = sockets(nodes[1].process.pid)
        check(len(listening) == 2, f"node2 listens on its HTTP and cluster ports ({sorted(listening)})")

        killed = time.monotonic()
        nodes[2].process.kill()
        nodes[2].process.wait()
        down = re.compile(r"cluster: node 3 suspect -> down")
        logged = until(lambda: bool(down.search(nodes[0].text())), 5.0, 0.02)
        took = time.monotonic() - killed
        check(logged and took <= 2.0, f"node1 logs node 3 down {took * 1000:.0f} ms after its kill")
    finally:
        for node in nodes:
            code = node.stop()
            if node is not nodes[2]:
                check(code == 0, f"{node.name} exits 0 on SIGTERM (got {code})")


def main() -> int:
    binary, case = sys.argv[1], sys.argv[2]
    cases = {"single": test_single, "three": test_three}
    if shutil.which("openssl") is None and case == "three":
        print("openssl not found", file=sys.stderr)
        return 77
    root = Path(tempfile.mkdtemp(prefix=f"cluster_process.{case}.", dir=os.getcwd()))
    print(case, flush=True)
    try:
        cases[case](binary, root)
    finally:
        if FAILURES:
            for log in sorted(root.glob("*.log")):
                print(f"--- {log.name} (last 40 lines)")
                print("\n".join(log.read_text(errors="replace").splitlines()[-40:]))
        shutil.rmtree(root, ignore_errors=True)
    if FAILURES:
        print(f"{len(FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
