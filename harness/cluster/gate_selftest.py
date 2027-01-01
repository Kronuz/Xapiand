# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

"""The gate's verdicts against seeded bad runs: each mode plants one defect and requires its check to fire.

Judgments on planted inputs (no binary):
  leaders    two nodes lead one index in one term, in the product's own line format -> a split; one leader -> none
  minority   a cut node acknowledges a write, or answers a `linearizable` read, inside its cut -> flagged; outside
             the cut, or unanswered, -> not
  answers    a 500 of an unknown kind, or `blob-locator`, fails the seed; 503, 504 and `superseded` do not
  verdict    each result field (a crash, a non-zero SIGTERM exit, an index with no acknowledged write, a bound, a
             nemesis exception, no healed fault, a vacuous cut side) gives its exit
  buildkey   gate.sh's build key covers its builders: `gate.sh bin linux` differs between 0798ac914^ and 0798ac914
             (gate_linux.sh's fix alone); with git failing, `gate.sh bin host` exits non-zero and prints no path
Runs against --bin (3 processes, 30 s seeds):
  control    a kill9 seed passes (the checks do not fail a good run)
  crash      node2 aborts mid-run, not by the nemesis -> FAIL naming the exit
  nowrites   every write after the first fault answers 503 -> FAIL
  nemesis    the nemesis raises at its second fault -> not a pass
  stuck      node2 stopped for good before converging -> FAIL within the converge deadline
  budget     a seed longer than what --budget leaves -> FAIL, the next seed not run, inside the budget
  stalejournal  A13's probe with a binary that exits 70, or aborts, at the stale start -> not a refusal

gate_selftest.py [--bin XAPIAND] [--harness DIR] [--out DIR] [MODE...]
--harness imports gate_faults.py, cluster.py and gate_stalejournal_probe.py, and runs gate.sh, from DIR (an older commit's, to show
each mode fails there). Prints `SELFTEST <mode>: PASS|FAIL <detail>`; exit 0 when every mode passes, 1 otherwise.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from types import SimpleNamespace
from typing import Any

HERE = Path(__file__).resolve().parent
PURE = ("leaders", "minority", "answers", "verdict", "buildkey")
RUNS = ("control", "crash", "nowrites", "nemesis", "stuck", "budget", "stalejournal")
LINE = "\u258d20261231125718 The index '{uri}' leads its group in term {term}: its ready point runs (last in term 6)\n"


def good() -> dict[str, Any]:
    """A result that passes: every mode below changes one field."""
    return {
        "violations": [],
        "converge": {"keys": 12, "equal": True, "digests": {}, "stale": []},
        "leaders": {"leaderships": 2, "split": []},
        "acknowledged": {"gate": 10, "gate_blobs": 3},
        "failing_5xx": {},
        "faults": {"begun": 8, "healed": 8, "late": []},
        "raised": [],
        "closed": {"node1": 0, "node2": 0, "node3": 0},
        "crashes": [],
    }


def pure(mode: str, gf: Any) -> tuple[bool, str]:
    if mode == "leaders":
        nodes = {f"node{i}": "" for i in (1, 2, 3)}
        nodes["node1"] = LINE.format(uri="xapiand://node1/gate", term=7)
        nodes["node2"] = LINE.format(uri="xapiand://node2/gate", term=7)
        split = gf.leaders(nodes) if hasattr(gf, "leaders") and callable(gf.leaders) else None
        if split is None:  # an older harness: its method over node logs
            split = leaders_by_method(gf, nodes)
        nodes["node2"] = LINE.format(uri="xapiand://node2/gate", term=8)
        control = gf.leaders(nodes) if callable(getattr(gf, "leaders", None)) else leaders_by_method(gf, nodes)
        ok = bool(split["split"]) and not control["split"] and control["leaderships"] == 2
        return ok, f"one term, two nodes: {split}; two terms: {control}"
    if mode == "minority":
        if not hasattr(gf, "minority"):
            return False, "no cut-side judgment"
        t = iter(range(1, 100))

        def op(client: str, kind: str, key: str, value: str | None, outcome: str, **extra: Any) -> list[str]:
            level = "quorum" if kind == "write" else "linearizable"
            invoke = {"client": client, "op": kind, "key": key, "value": value if kind == "write" else None}
            done = invoke | {"value": value, "outcome": outcome}
            return [
                json.dumps(invoke | {"level": level, "outcome": "invoke", "time": next(t)} | extra),
                json.dumps(done | {"level": level, "time": next(t)} | extra),
            ]

        def cut(phase: str) -> str:
            return json.dumps({"fault": "partition", "time": next(t), "node": "node2", "phase": phase})

        histories: dict[str, tuple[list[str], int]] = {
            "acknowledged write": ([cut("cut"), *op("cut-w", "write", "gate/k0", "v1", "ok"), cut("healing")], 1),
            "linearizable read": (
                [cut("cut"), *op("cut-r", "get", "gate/k0", None, "ok", node="node2"), cut("healing")],
                1,
            ),
            "refused write": ([cut("cut"), *op("cut-w", "write", "gate/k0", "v2", "fail"), cut("healing")], 0),
            "after healing": (
                [cut("cut"), cut("healing"), *op("cut-w", "write", "gate/k0", "v3", "ok")],
                0,
            ),
            "majority write": ([cut("cut"), *op("w0", "write", "gate/k0", "v4", "ok"), cut("healing")], 0),
        }
        seen = {name: len(gf.minority(lines)["answered"]) for name, (lines, _) in histories.items()}
        ok = all(seen[name] == want for name, (_, want) in histories.items())
        inside = gf.minority(histories["refused write"][0])["inside"]
        return ok and inside == 1, f"flagged per case {seen}, refused write counted inside: {inside}"
    if mode == "answers":
        if not hasattr(gf, "answers_5xx"):
            return False, "no 5xx judgment"
        entries = [
            {"status": 500, "error": "A stored blob's record ends before its locator's size"},
            {"status": 500, "error": "another term's entry committed at the placement"},
            {"status": 500, "error": "Unknown exception!"},
            {"status": 503, "error": "no leader"},
            {"status": 504, "error": "deadline"},
            {"status": 200},
        ]
        every, failing = gf.answers_5xx(entries)
        want = {"500 blob-locator": 1, "500 Unknown exception!": 1}
        return failing == want and sum(every.values()) == 5, f"every {every}; failing {failing}"
    if mode == "verdict":
        cases: dict[str, tuple[dict[str, Any], int]] = {
            "good": ({}, 0),
            "crash": ({"crashes": ["node2 launch 1 exited -6 unasked"]}, 1),
            "sigterm": ({"closed": {"node1": 0, "node2": -9, "node3": 0}}, 1),
            "no writes": ({"acknowledged": {"gate": 0, "gate_blobs": 4}}, 1),
            "5xx": ({"failing_5xx": {"500 blob-locator": 1}}, 1),
            "raised": ({"raised": ["RuntimeError: x"]}, 2),
            "no heal": ({"faults": {"begun": 0, "healed": 0, "late": []}}, 2),
            "vacuous cut": ({"minority": {"cuts": 3, "inside": 0, "answered": []}}, 2),
            "cut answered": ({"minority": {"cuts": 3, "inside": 9, "answered": ["node2 answered"]}}, 1),
            "bound": ({"bound": "past its 100 s bound, in phase converge"}, 1),
        }
        got = {}
        for name, (change, _) in cases.items():
            result = good() | change
            if name == "bound":
                result = {"bound": change["bound"], "closed": dict[str, int](), "crashes": list[str]()}
            got[name] = gf.verdict(result)[0]
        ok = all(got[name] == want for name, (_, want) in cases.items())
        return ok, f"exits {got}"
    raise SystemExit(f"unknown mode {mode}")


def git(repo: Path, *args: str) -> str:
    return subprocess.run(
        ["git", "-C", str(repo), *args], capture_output=True, text=True, check=True, env=no_git_env()
    ).stdout.strip()


def no_git_env(**extra: str) -> dict[str, str]:
    return {**{k: v for k, v in os.environ.items() if not k.startswith("GIT_")}, **extra}


def buildkey(harness: Path, out: Path) -> tuple[bool, str]:
    """DIR's gate.sh keys a commit's build: run in an empty repository whose HEAD is that commit, sharing objects."""
    repo = HERE.parents[1]
    objects = (repo / git(repo, "rev-parse", "--git-path", "objects")).resolve()
    paths = {}
    for rev in ("0798ac914^", "0798ac914"):
        sha = git(repo, "rev-parse", "--verify", f"{rev}^{{commit}}")
        root = out / sha[:12]
        shutil.rmtree(root, ignore_errors=True)
        git(out, "init", "-q", str(root))
        (root / ".git/objects/info/alternates").write_text(f"{objects}\n")
        git(root, "update-ref", "HEAD", sha)
        (root / "harness/cluster").mkdir(parents=True)
        shutil.copy(harness / "gate.sh", root / "harness/cluster/gate.sh")
        r = subprocess.run(["bash", str(root / "harness/cluster/gate.sh"), "bin", "linux"],
                           capture_output=True, text=True, check=False, env=no_git_env())  # fmt: skip
        paths[rev] = (r.returncode, r.stdout.strip())
    (a, pa), (b, pb) = paths.values()
    rekeyed = a == b == 0 and bool(pa) and bool(pb) and pa != pb
    r = subprocess.run(["bash", str(harness / "gate.sh"), "bin", "host"],
                       capture_output=True, text=True, check=False, env=no_git_env(GIT_DIR="/nonexistent"))  # fmt: skip
    loud = r.returncode != 0 and not r.stdout.strip()
    return (
        rekeyed and loud,
        f"bin linux (exit, path): {paths}; bin host with no git: exit {r.returncode}, {r.stdout.strip()!r}",
    )


def leaders_by_method(gf: Any, logs: dict[str, str]) -> dict[str, Any]:
    """An older harness's Run.leaders over node logs written to disk."""
    import tempfile

    with tempfile.TemporaryDirectory(dir=os.environ.get("JOB_OUT")) as d:
        nodes = {}
        for i, (name, text) in enumerate(logs.items(), 1):
            log = Path(d) / name / "node.log"
            log.parent.mkdir()
            log.write_text(text)
            nodes[i] = SimpleNamespace(name=name, log=log)
        return gf.Run.leaders(SimpleNamespace(cluster=SimpleNamespace(nodes=nodes)))


def seed_result(out: Path, tier: str, seed: int) -> dict[str, Any]:
    path = out / tier / f"seed-{seed}" / "result.json"
    return json.loads(path.read_text()) if path.exists() else {}


def run(mode: str, gf: Any, cluster: Any, binary: Path, out: Path, harness: Path) -> tuple[bool, str]:
    args = ["--seconds", "30", "--out", str(out)]
    if mode == "control":
        status = gf.main(["--tier", "kill9", "--seeds", "911", "--bin", str(binary), *args])
        return status == 0, f"exit {status}: {summary(seed_result(out, 'kill9', 911))}"
    if mode == "crash":
        mark = out / "abort.mark"
        wrapper = out / "xapiand-abort-node2"
        wrapper.write_text(
            "#!/bin/bash\n"
            f'case " $* " in *" --name node2 "*) if [ ! -e "{mark}" ]; then : > "{mark}"; pid=$$; '
            f'( sleep 12; kill -ABRT $pid && echo aborted >> "{mark}" ) </dev/null >/dev/null 2>&1 & fi ;; esac\n'
            f'exec "{binary}" "$@"\n'
        )
        wrapper.chmod(0o755)
        status = gf.main(["--tier", "sigstop", "--seeds", "912", "--bin", str(wrapper), *args])
        result = seed_result(out, "sigstop", 912)
        aborted = mark.exists() and "aborted" in mark.read_text()
        named = any("unasked" in c for c in result.get("crashes", []))
        return aborted and status == 1 and named, f"aborted {aborted}, exit {status}: {summary(result)}"
    if mode == "nowrites":
        from faultlab import history

        faulted = {"on": False}
        real_fault = history.Recorder.fault

        def fault(self: Any, kind: str, **kw: Any) -> None:
            faulted["on"] = True
            real_fault(self, kind, **kw)

        history.Recorder.fault = fault  # type: ignore[method-assign]
        real_request, real_blob = gf.request, gf.blob_call

        async def request(port: int, method: str, path: str, body: Any = None, timeout: float = 30.0) -> Any:
            if method == "PUT" and not path.endswith("/") and faulted["on"]:
                return cluster.Response(503)
            return await real_request(port, method, path, body, timeout)

        def blob_call(port: int, method: str, path: str, body: Any = None, timeout: float = 10) -> Any:
            if method == "PUT" and faulted["on"]:
                return cluster.Response(503)
            return real_blob(port, method, path, body, timeout)

        gf.request, gf.blob_call = request, blob_call
        status = gf.main(["--tier", "kill9", "--seeds", "913", "--bin", str(binary), *args])
        return status == 1, f"exit {status}: {summary(seed_result(out, 'kill9', 913))}"
    if mode == "nemesis":
        real_kill9 = cluster.Cluster.kill9
        calls = {"n": 0}

        async def kill9(self: Any, node: Any) -> None:
            calls["n"] += 1
            if calls["n"] == 2:
                raise RuntimeError("selftest: the nemesis's second fault raises")
            await real_kill9(self, node)

        cluster.Cluster.kill9 = kill9
        status = gf.main(["--tier", "kill9", "--seeds", "914", "--bin", str(binary), *args])
        return status != 0, f"exit {status}: {summary(seed_result(out, 'kill9', 914))}"
    if mode == "stuck":
        real_converge = gf.Run.converge
        began: dict[str, float] = {}

        async def converge(self: Any) -> Any:
            self.cluster.pause(self.cluster.nodes[2])  # never resumed: node2 stops serving for good
            began["t"] = time.monotonic()
            try:
                return await real_converge(self)
            finally:
                began["took"] = time.monotonic() - began["t"]

        gf.Run.converge = converge
        status = gf.main(["--tier", "sigstop", "--seeds", "915", "--bin", str(binary), *args])
        took = began.get("took", -1.0)
        limit = getattr(gf, "CONVERGE_SECONDS", 90.0) + 15
        return status == 1 and 0 <= took <= limit, f"exit {status}, converge {took:.1f} s (limit {limit:.0f} s): {summary(seed_result(out, 'sigstop', 915))}"  # fmt: skip
    if mode == "budget":
        real_converge = gf.Run.converge

        async def slow(self: Any) -> Any:
            self.cluster.pause(self.cluster.nodes[2])  # converging takes its whole deadline, past the seed's bound
            return await real_converge(self)

        gf.Run.converge = slow
        start = time.monotonic()
        try:
            status = gf.main(["--tier", "kill9", "--seeds", "916-917", "--bin", str(binary), "--budget", "2.8", *args])
        except SystemExit as exit:  # an older harness has no --budget
            return False, f"argparse exit {exit.code}"
        took = time.monotonic() - start
        result = seed_result(out, "kill9", 916)
        rest = json.loads((out / "kill9/summary.json").read_text()).get("917", {})
        ok = status == 1 and "bound" in result and rest.get("exit") == 2 and took < 168
        return ok, f"exit {status} after {took:.1f} s of a 168 s budget; seed 917 {rest}: {summary(result)}"
    if mode == "stalejournal":
        return stalejournal(binary, out, harness)
    raise SystemExit(f"unknown mode {mode}")


def stalejournal(binary: Path, out: Path, harness: Path) -> tuple[bool, str]:
    """A13's probe on a binary whose third and fourth starts (the stale journal's) exit 70 or abort."""
    probe = harness / "gate_stalejournal_probe.py"
    seen = {}
    for how, act in (("exit70", "exit 70"), ("abort", "kill -ABRT $$")):
        work = out / how
        work.mkdir(parents=True, exist_ok=True)
        count = work / "starts"
        stub = work / "xapiand"
        stub.write_text(
            "#!/bin/bash\n"
            f'n=$(( $(cat "{count}" 2>/dev/null || echo 0) + 1 )); echo $n > "{count}"\n'
            f'[ $n -ge 3 ] && {{ echo "selftest: start $n {how}"; {act}; }}\n'
            f'exec "{binary}" "$@"\n'
        )
        stub.chmod(0o755)
        r = subprocess.run([sys.executable, "-I", str(probe), str(stub), str(work / "work")],
                           capture_output=True, text=True, timeout=600, check=False)  # fmt: skip
        (work / "probe.txt").write_text(r.stdout + r.stderr)
        claims = "refused with the index untouched: True" in r.stdout
        seen[how] = (r.returncode, claims)
    ok = all(code != 0 and not claims for code, claims in seen.values())
    return ok, f"(exit, claims a refusal) per stub: {seen}"


def summary(result: dict[str, Any]) -> str:
    keep = ("exit", "bound", "harness", "crashes", "closed", "acknowledged", "failing_5xx", "raised", "faults")
    text = {k: result[k] for k in keep if k in result}
    if isinstance(result.get("converge"), dict) and "error" in result["converge"]:
        text["converge"] = result["converge"]["error"]
    return json.dumps(text)[:600]


def main(argv: list[str]) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("modes", nargs="*", default=[*PURE, *RUNS])
    p.add_argument("--bin", type=Path, help="the host xapiand the run modes start")
    p.add_argument("--harness", type=Path, default=HERE)
    p.add_argument("--out", type=Path, default=Path(os.environ.get("JOB_OUT", HERE.parents[1] / "build/selftest")))
    p.add_argument("--one", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args(argv)
    if args.one:  # one mode in this process: its patches die with it
        sys.path[:0] = [str(args.harness)]
        import gate_faults

        import cluster

        mode = args.modes[0]
        out = args.out / mode
        out.mkdir(parents=True, exist_ok=True)
        try:
            if mode == "buildkey":
                ok, detail = buildkey(args.harness, out)
            elif mode in PURE:
                ok, detail = pure(mode, gate_faults)
            else:
                ok, detail = run(mode, gate_faults, cluster, args.bin, out, args.harness)
        except Exception as error:  # a mode the harness cannot run fails, with why
            ok, detail = False, f"{type(error).__name__}: {error}"
        print(f"SELFTEST {mode}: {'PASS' if ok else 'FAIL'} {detail}", flush=True)
        return 0 if ok else 1
    failed = []
    for mode in args.modes:
        if mode in RUNS and args.bin is None:
            print(f"SELFTEST {mode}: FAIL no --bin", flush=True)
            failed.append(mode)
            continue
        cmd = [
            sys.executable,
            "-E",
            "-s",
            __file__,
            "--one",
            mode,
            "--harness",
            str(args.harness),
            "--out",
            str(args.out),
        ]
        cmd += ["--bin", str(args.bin)] if args.bin else []
        r = subprocess.run(cmd, capture_output=True, text=True, check=False)
        lines = [line for line in r.stdout.splitlines() if line.startswith("SELFTEST ")]
        print(
            lines[-1] if lines else f"SELFTEST {mode}: FAIL no verdict (exit {r.returncode}) {r.stderr[-400:]}",
            flush=True,
        )
        (args.out / f"{mode}.log").parent.mkdir(parents=True, exist_ok=True)
        (args.out / f"{mode}.log").write_text(r.stdout + r.stderr)
        if r.returncode != 0 or not lines:
            failed.append(mode)
    n = len(args.modes)
    print(f"selftest: {n - len(failed)} of {n} modes pass; {len(failed)} of {n} failed: {failed}")  # a runner's tally
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
