#!/usr/bin/env python3
"""speed-floor's driver (closing_floor.py) with T4's latency phase timed by latclient (D224; README.md).

  floor_c.py SF CLIENT run|report ARGS...

SF is speed-floor's checkout (its `harness/closing_floor.py`), CLIENT the latclient binary; ARGS are closing_floor.py's.
The index phase, the order of rounds and arms, and the result files are the driver's own. Only `latency_phase` changes:
the harness builds every request as it would send it (warm-up pass, client floor, then each query's runs), latclient
sends them over one keep-alive connection and times each, and the same statistics come out in the same shape.
"""

from __future__ import annotations

import importlib.util
import os
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path
from types import ModuleType
from typing import Any

ENV_SF, ENV_CLIENT = "LATENCY_SF", "LATENCY_CLIENT"


def driver(sf: str) -> ModuleType:
    spec = importlib.util.spec_from_file_location("closing_floor", Path(sf) / "harness" / "closing_floor.py")
    assert spec is not None and spec.loader is not None
    cf = importlib.util.module_from_spec(spec)
    sys.modules["closing_floor"] = cf
    spec.loader.exec_module(cf)
    return cf


def write_plan(fh: Any, kind: str, req: Any) -> None:
    body = req.body or b""
    fh.write(f"{kind} {req.method} {req.path} {req.content_type} {len(body)}\n".encode() + body + b"\n")


def replay(
    client: str,
    port: int,
    plan: list[tuple[str, Any]],
    warm_secs: float = 0.0,
    headers: tuple[str, ...] = (),
    bodies: str | None = None,
    on_pause: Any = None,
    thread_cpu: bool = False,
) -> list[list[str]]:
    """Runs PLAN ((kind, request or pause label) in order) through latclient; one row per timed request:
    [status, ns, bytes, (cpu_ns,) *headers]. `on_pause(label)` runs at each pause, before latclient goes on."""
    with tempfile.TemporaryDirectory(prefix="latency-", dir=os.environ.get("LATENCY_TMP")) as tmp:
        plan_path, times_path = os.path.join(tmp, "plan"), os.path.join(tmp, "times")
        with open(plan_path, "wb") as fh:
            for kind, item in plan:
                if kind == "P":
                    fh.write(f"P {item} - - 0\n\n".encode())
                else:
                    write_plan(fh, kind, item)
        argv = [client, "-p", str(port), "-i", plan_path, "-o", times_path, "-w", str(warm_secs)]
        for h in headers:
            argv += ["-H", h]
        if bodies:
            argv += ["-b", bodies]
        if thread_cpu:
            argv.append("-c")
        proc = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        assert proc.stdin is not None and proc.stdout is not None
        for line in proc.stdout:
            if line.startswith("P "):
                if on_pause is not None:
                    on_pause(line[2:].strip())
                proc.stdin.write("\n")
                proc.stdin.flush()
        if proc.wait() != 0:
            raise SystemExit(f"latclient exited {proc.returncode}")
        with open(times_path) as fh:
            return [ln.split() for ln in fh]


def latency_plan(
    system: Any, index: str, schema: Any, queries: list[Any], runs: int, seed: int
) -> tuple[list[tuple[str, Any]], int, list[tuple[Any, tuple[str, str]]]]:
    """loadtest.latency_phase's requests in its order: one warm-up pass, the client floor, a pause (where the server's
    CPU is read), then each query's runs. Returns the plan, the floor's request count, and (query, class) per run."""
    plan: list[tuple[str, Any]] = []
    for q in queries:
        for cmd in ("search",) if q.agg else ("search", "count"):
            plan.append(("W", system.search_request(index, schema, q.as_command(cmd))))
    nfloor = max(runs * 10, 100)
    plan += [("T", system.floor_request(index))] * nfloor
    plan.append(("P", "timed"))
    keys: list[tuple[Any, tuple[str, str]]] = []
    for q in queries:
        for cmd in ("search",) if q.agg else ("search", "count"):
            for run in range(runs):
                plan.append(("T", system.search_request(index, schema, q.vary(run, seed).as_command(cmd))))
                keys.append((q, (q.cls, cmd)))
    return plan, nfloor, keys


def latency_phase(lt: ModuleType, client: str) -> Any:
    """loadtest.latency_phase with latclient timing the requests; the same requests in the same order on one
    connection, the same statistics and output."""

    def phase(
        system: Any,
        target: str,
        index: str,
        schema: Any,
        queries: list[Any],
        runs: int,
        seed: int,
        warm_secs: float = 0.0,
    ) -> dict[str, Any]:
        cg = system.cgroup()
        plan, nfloor, keys = latency_plan(system, index, schema, queries, runs, seed)
        cpu: list[int | None] = []

        def snapshot(_label: str) -> None:
            cpu.append(cg.snapshot()["cpu_usage_usec"] if cg else None)

        rows = replay(client, int(target.rpartition(":")[2]), plan, warm_secs, on_pause=snapshot)
        snapshot("end")
        floor = sorted(int(r[1]) / 1e6 for r in rows[:nfloor])
        timed_rows = rows[nfloor:]
        timed = 0
        best: dict[tuple[str, str], list[float]] = {}
        every: dict[tuple[str, str], list[float]] = {}
        errors: dict[tuple[str, str], int] = {}
        per_query: list[dict[str, Any]] = []
        for i in range(0, len(keys), runs):
            q, key = keys[i]
            times = [int(r[1]) / 1e6 for r in timed_rows[i : i + runs] if int(r[0]) < 300]
            errors_here = runs - len(times)
            if errors_here:
                errors[key] = errors.get(key, 0) + errors_here
            timed += len(times)
            stat = (statistics.median(times) if q.range else min(times)) if times else None
            if stat is not None:
                best.setdefault(key, []).append(stat)
                every.setdefault(key, []).extend(times)
            per_query.append(
                {"query": q.label, "command": key[1], "statistic_ms": lt.rounded(stat), "template": bool(q.range)}
            )
        classes: dict[str, Any] = {}
        for key in sorted(set(best) | set(errors)):
            allv = sorted(every.get(key, []))
            classes[f"{key[0]}/{key[1]}"] = {
                "queries": len(best.get(key, [])),
                "geomean_fastest_ms": lt.rounded(lt.geomean(best.get(key, [])), 4),
                "p50_ms": lt.rounded(lt.pct(allv, 50), 4),
                "p99_ms": lt.rounded(lt.pct(allv, 99), 4),
                "errors": errors.get(key, 0),
            }
        cpu0, cpu1 = cpu[0], cpu[-1]
        return {
            "client": "latclient",
            "runs": runs,
            "seed": seed,
            "warm_secs": warm_secs,
            "classes": classes,
            "per_query": per_query,
            "client_floor_ms": {
                "p50": lt.rounded(lt.pct(floor, 50), 4),
                "min": lt.rounded(floor[0], 4),
                "p99": lt.rounded(lt.pct(floor, 99), 4),
            },
            "server_cpu_us_per_query": lt.rounded((cpu1 - cpu0) / timed, 1)
            if cpu0 is not None and cpu1 is not None and timed
            else None,
        }

    return phase


def main() -> int:
    if sys.argv[1:2] == ["loadtest"]:  # closing_floor.py's run() starts each arm as `__file__ loadtest HARNESS ...`
        cf = driver(os.environ[ENV_SF])
        harness = sys.argv[2]
        cf.adapt(Path(harness))
        lt = importlib.import_module("loadtest")  # the closing harness's, first on sys.path after adapt()
        vars(lt)["latency_phase"] = latency_phase(lt, os.environ[ENV_CLIENT])
        sys.argv = [str(Path(harness) / "loadtest.py"), *sys.argv[3:]]
        lt.main()
        return 0
    sf, client, *rest = sys.argv[1:]
    os.environ[ENV_SF], os.environ[ENV_CLIENT] = os.path.abspath(sf), os.path.abspath(client)
    cf = driver(sf)
    cf.__file__ = os.path.abspath(__file__)
    sys.argv = [cf.__file__, *rest]
    return cf.main()


if __name__ == "__main__":
    sys.exit(main())
