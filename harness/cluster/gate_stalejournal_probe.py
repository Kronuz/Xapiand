#!/usr/bin/env python3
# Durability review of journal-replaces-wal, round 3 (Xapiand:98ea84a70), J2's class: a group whose journal is behind
# its index. J2's fix refuses an index whose group the journal does not hold (status none or lost); it does not compare
# the journal's log with strata's applied head. Here the journal is put back from a copy taken after an earlier clean
# stop, as J2's refusal advises ("restore the journal"), so the journal holds the group, but at an older bundle and log
# than the index has applied.
#   1. b1 (300 KiB stored blob), j1, COMMIT, clean stop; copy the journal aside (an operator's backup): the journal host
#      .xapiand/groups and its replica list .xapiand/groups.replicas (docs/mechanisms/journal-durability.md)
#   2. b2 (another 300 KiB blob), j2, COMMIT, j3, clean stop
#   3. put the copy back; start; read j1-j3, b1, b2; write j4 (quorum), j5 (ack=none), b3; read b2
#      again; COMMIT; read the new writes; restart and read everything once more
# Usage: stalejournal_probe.py BIN WORKDIR; exit 1 unless the index refuses (touching no file of the index's directory)
# or every acknowledged write reads back byte-equal.
from __future__ import annotations

import hashlib
import http.client
import json
import os
import random
import re
import shutil
import signal
import socket
import subprocess
import sys
import time
from typing import Any

BIN, WORK = sys.argv[1], sys.argv[2]
KIB = 1024
EX_DATAERR = 65
# The start's refusal of a journal behind its index (D182); its text is stale-journal-refusal's to change (D247).
REFUSAL = re.compile(r"a layout no release wrote|journal\b.*\bbehind")


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class Node:
    def __init__(self, data: str, name: str) -> None:
        self.data = data
        self.port = free_port()
        self.log_path = os.path.join(WORK, name + ".log")
        self.log = open(self.log_path, "ab")
        self.proc = subprocess.Popen(
            [BIN, "--port", str(self.port), "--name", "probestale", "--verbosity", "3", "-D", data],
            stdout=self.log,
            stderr=self.log,
        )
        self.up = False
        for _ in range(240):
            try:
                self.call("GET", "/")
                self.up = True
                return
            except Exception:
                if self.proc.poll() is not None:
                    return
                time.sleep(0.25)

    def call(
        self,
        method: str,
        path: str,
        body: Any = None,
        ct: str = "application/json",
        headers: dict[str, str] | None = None,
    ) -> tuple[int, bytes]:
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=120)
        h = {"Content-Type": ct}
        if headers:
            h.update(headers)
        if isinstance(body, (dict, list)):
            body = json.dumps(body).encode()
        try:
            c.request(method, path, body=body, headers=h)
            r = c.getresponse()
            return r.status, r.read()
        finally:
            c.close()

    def stop(self):
        if self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(120)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.log.close()
        return self.proc.returncode

    def refused(self) -> tuple[bool, str]:
        """Whether a start that never answered is the refusal (exit 65 and its line), not a crash or another exit."""
        lines = self.grep("")
        said = [line for line in lines if REFUSAL.search(line)]
        code = self.proc.returncode
        why = f"exit {code}; " + (f"refusal: {said[-1][:200]}" if said else f"no refusal line, last: {lines[-3:]}")
        return code == EX_DATAERR and bool(said), why

    def grep(self, *words: str) -> list[str]:
        out = []
        with open(self.log_path, "rb") as f:
            for line in f:
                s = line.decode("utf-8", "replace").rstrip()
                if any(w.lower() in s.lower() for w in words):
                    out.append(s)
        return out


def short(b: bytes, n: int = 220) -> str:
    return b[:n].decode("utf-8", "replace").replace("\n", " ")


def snapshot(data: str, skip: list[str]) -> dict[str, str]:
    """Every file of the data directory but the journal's (`skip`): path -> digest."""
    out = {}
    for root, dirs, files in os.walk(data):
        dirs[:] = [d for d in dirs if os.path.join(root, d) not in skip]
        for f in files:
            p = os.path.join(root, f)
            with open(p, "rb") as fh:
                out[os.path.relpath(p, data)] = hashlib.sha256(fh.read()).hexdigest()[:16]
    return out


def doc(n: Node, key: str) -> tuple[int, Any]:
    st, b = n.call("GET", f"/p_stale/{key}", headers={"Accept": "application/json"})
    if st != 200:
        return st, short(b, 160)
    obj = json.loads(b)
    return st, obj.get("a")


def blob(n: Node, key: str) -> tuple[int, bytes | str]:
    st, b = n.call("GET", f"/p_stale/{key}", headers={"Accept": "application/octet-stream"})
    return st, (b if st == 200 else short(b, 160))


blobs = {k: random.Random(s).randbytes(300 * KIB) for k, s in (("b1", 1), ("b2", 2), ("b3", 3))}
data = os.path.join(WORK, "stale")
shutil.rmtree(data, ignore_errors=True)
os.makedirs(data)
journals = [os.path.join(data, ".xapiand", d) for d in ("groups", "groups.replicas")]
backup = os.path.join(WORK, "journal.bak")
shutil.rmtree(backup, ignore_errors=True)
acked = {}  # key -> expected: an int for a JSON document's "a", bytes for a blob

n = Node(data, "stale1")
assert n.up
st, b = n.call("PUT", "/p_stale/", {"_settings": {"number_of_shards": 1}})
s1, _ = n.call("PUT", "/p_stale/b1", blobs["b1"], ct="application/octet-stream")
s2, _ = n.call("PUT", "/p_stale/j1", {"a": 1})
s3, _ = n.call("COMMIT", "/p_stale/")
print(f"  1. create {st}; b1 {s1}; j1 {s2}; COMMIT {s3}; SIGTERM exit {n.stop()}")
acked.update({"b1": blobs["b1"], "j1": 1})
for j in journals:
    shutil.copytree(j, os.path.join(backup, os.path.basename(j)), symlinks=True)
print(
    f"     copied the journal aside: {', '.join(f'{d} {len(os.listdir(os.path.join(backup, d)))} files' for d in sorted(os.listdir(backup)))}"
)

n = Node(data, "stale2")
assert n.up
s1, _ = n.call("PUT", "/p_stale/b2", blobs["b2"], ct="application/octet-stream")
s2, _ = n.call("PUT", "/p_stale/j2", {"a": 2})
s3, _ = n.call("COMMIT", "/p_stale/")
s4, _ = n.call("PUT", "/p_stale/j3", {"a": 3})
print(f"  2. b2 {s1}; j2 {s2}; COMMIT {s3}; j3 {s4}; SIGTERM exit {n.stop()}")
acked.update({"b2": blobs["b2"], "j2": 2, "j3": 3})
before = snapshot(data, journals)

for j in journals:
    shutil.rmtree(j)
    shutil.copytree(os.path.join(backup, os.path.basename(j)), j, symlinks=True)
print("  3. put the journal copy back")
n = Node(data, "stale3")
lost = []
refused_all = None
crashed = []  # starts that ended other than by the refusal
if not n.up:
    refused_all, why = n.refused()
    print(f"     the node did not start: {why}; the refusal: {refused_all}")
    if not refused_all:
        crashed.append(f"stale3 {why}")
else:
    reads = {}
    for key in ("j1", "j2", "j3"):
        reads[key] = doc(n, key)
    for key in ("b1", "b2"):
        reads[key] = blob(n, key)
    shown = {
        k: (v[0], v[1] if not isinstance(v[1], bytes) else f"{len(v[1])} bytes, equal={v[1] == acked[k]}")
        for k, v in reads.items()
    }
    print(f"     reads: {shown}")
    w4, b4 = n.call("PUT", "/p_stale/j4", {"a": 4})
    w5, b5 = n.call("PUT", "/p_stale/j5?ack=none", {"a": 5})
    w6, b6 = n.call("PUT", "/p_stale/b3", blobs["b3"], ct="application/octet-stream")
    print(
        f"     writes: j4 {w4} {short(b4) if w4 >= 300 else ''}; j5 at ack=none {w5} {short(b5) if w5 >= 300 else ''}; b3 {w6} {short(b6) if w6 >= 300 else ''}"
    )
    if w4 < 300:
        acked["j4"] = 4
    if w5 < 300:
        acked["j5"] = 5
    if w6 < 300:
        acked["b3"] = blobs["b3"]
    g2 = blob(n, "b2")
    if isinstance(g2[1], bytes):
        same_b2, same_b3 = g2[1] == blobs["b2"], g2[1] == blobs["b3"]
        print(f"     GET b2 again: {g2[0]} {len(g2[1])} bytes, equal to b2={same_b2}, equal to b3={same_b3}")
        if not same_b2:
            lost.append(("b2 after b3's write", g2[0], "equal to b3" if same_b3 else "other bytes"))
    else:
        print(f"     GET b2 again: {g2[0]} {g2[1]}")
    for key, v in reads.items():
        if v[0] == 200 and v[1] != acked[key]:
            lost.append((key + " at the first open", v[0], "other content"))
    c, cb = n.call("COMMIT", "/p_stale/")
    print(f"     COMMIT: {c} {short(cb) if c >= 300 else ''}")
    after_writes = {k: (doc(n, k) if k.startswith("j") else blob(n, k)) for k in ("j4", "j5", "b3") if k in acked}
    print(
        f"     the new writes read: {{{', '.join(f'{k}: {v[0]}' + ('' if not isinstance(v[1], bytes) else f' equal={v[1] == acked[k]}') for k, v in after_writes.items())}}}"
    )
    print(f"     SIGTERM exit {n.stop()}")
    refused_all = all(v[0] >= 400 for v in reads.values()) and all(w >= 400 for w in (w4, w5, w6))
    print(
        f"     refused every request: {refused_all}; refusals: {[l[:220] for l in n.grep('refuses', 'behind', 'holds no group')][:3]}"
    )

n = Node(data, "stale4")
if n.up:
    final = {}
    for key, expected in acked.items():
        got = doc(n, key) if key.startswith("j") else blob(n, key)
        final[key] = got
        if got[0] != 200 or got[1] != expected:
            lost.append((key, got[0], f"{len(got[1])} bytes" if isinstance(got[1], bytes) else got[1]))
    print(f"  4. after a restart, acknowledged writes not read back (with the first open's wrong reads): {lost}")
    n.stop()
else:
    again, why = n.refused()
    print(f"  4. the node did not start again: {why}; the refusal: {again}")
    if not again:
        crashed.append(f"stale4 {why}")
after = snapshot(data, journals)
changed = sorted(k for k in before if k in after and before[k] != after[k])
removed = sorted(k for k in before if k not in after)
added = sorted(k for k in after if k not in before)
print(
    f"  files outside the journal ({len(before)}, {sum(k.startswith('p_stale') for k in before)} the index's): changed {changed[:8]}, removed {removed[:8]}, added {added[:8]}"
)
untouched = not changed and not removed and not added
refused = bool(refused_all) and untouched and not crashed
served = n.up and not lost and not crashed  # a node that never starts again served nothing
if crashed:
    print(f"  starts that were no refusal: {crashed}")
print(f"  refused with the index untouched: {refused}; every acknowledged write served: {served}")
print(f"RESULT stalejournal: {'ok' if refused or served else 'FAIL'}")
sys.exit(0 if refused or served else 1)
