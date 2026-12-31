#!/usr/bin/env python3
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

"""What the gate rows' drivers share (docs/gates/cluster-rows.md): keep-alive HTTP, percentiles, process samples,
the run's lifetime (timeout, signals, a dead parent) and its JSON result."""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import ctypes
import http.client
import json
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from collections.abc import Awaitable, Callable, Coroutine
from dataclasses import dataclass
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]


@dataclass
class Reply:
    status: int  # 0 when no response arrived
    body: Any = None  # the decoded JSON, or None
    error: str = ""
    seconds: float = 0.0
    retry_after: float | None = None  # a 503's Retry-After, in seconds


class Http:
    """One keep-alive connection per thread and endpoint, opened again after the server closes it."""

    def __init__(self, timeout: float = 30.0) -> None:
        self.timeout = timeout
        self.local = threading.local()

    def _connection(self, endpoint: str) -> http.client.HTTPConnection:
        pool: dict[str, http.client.HTTPConnection] | None = getattr(self.local, "pool", None)
        if pool is None:
            pool = {}
            self.local.pool = pool
        connection = pool.get(endpoint)
        if connection is None:
            host, _, port = endpoint.rpartition(":")
            connection = http.client.HTTPConnection(host, int(port), timeout=self.timeout)
            pool[endpoint] = connection
        return connection

    def _drop(self, endpoint: str) -> None:
        pool: dict[str, http.client.HTTPConnection] = getattr(self.local, "pool", {})
        connection = pool.pop(endpoint, None)
        if connection is not None:
            connection.close()

    def call(self, endpoint: str, method: str, path: str, body: object = None, raw: bytes | None = None) -> Reply:
        payload = raw if raw is not None else None if body is None else json.dumps(body).encode()
        kind = "application/x-ndjson" if raw is not None else "application/json"
        headers = {"Content-Type": kind, "Accept": "application/json"}
        started = time.monotonic()
        for attempt in (1, 2):  # a kept connection the server closed fails once before the request leaves
            connection = self._connection(endpoint)
            try:
                connection.request(method, path, payload, headers)
                response = connection.getresponse()
                data = response.read()
                if response.will_close:
                    self._drop(endpoint)
                try:
                    decoded = json.loads(data) if data else None
                except ValueError:
                    decoded = None
                retry = response.getheader("Retry-After")
                after = float(retry) if retry and retry.replace(".", "", 1).isdigit() else None
                return Reply(response.status, decoded, "", time.monotonic() - started, after)
            except (http.client.RemoteDisconnected, BrokenPipeError, ConnectionResetError) as error:
                self._drop(endpoint)
                if attempt == 2 or time.monotonic() - started > 1.0:
                    return Reply(0, None, f"{type(error).__name__}: {error}", time.monotonic() - started)
            except (OSError, http.client.HTTPException) as error:
                self._drop(endpoint)
                return Reply(0, None, f"{type(error).__name__}: {error}", time.monotonic() - started)
        raise AssertionError("unreachable")

    def call_retrying(self, endpoint: str, method: str, path: str, body: object, seconds: float) -> tuple[Reply, int]:
        """`call`, again after each 503 (an election in progress) for up to `seconds`, waiting its Retry-After (at most
        1 s, else 50 ms); the last reply, its seconds counted from the first attempt, and the retries."""
        started = time.monotonic()
        retries = 0
        while True:
            reply = self.call(endpoint, method, path, body)
            if reply.status != 503 or time.monotonic() - started >= seconds:
                reply.seconds = time.monotonic() - started
                return reply, retries
            retries += 1
            time.sleep(min(1.0, reply.retry_after if reply.retry_after is not None else 0.05))


def percentile(values: list[float], q: float) -> float | None:
    """The nearest-rank percentile (q in 0..100) of `values`, None when empty."""
    if not values:
        return None
    ordered = sorted(values)
    rank = max(1, -(-len(ordered) * q // 100))  # ceil(n * q / 100)
    return ordered[min(len(ordered), int(rank)) - 1]


def summary(values: list[float], unit: str = "s") -> dict[str, object]:
    return {
        "n": len(values),
        "unit": unit,
        "p50": percentile(values, 50),
        "p99": percentile(values, 99),
        "max": max(values) if values else None,
        "mean": sum(values) / len(values) if values else None,
    }


def fmt(stats: dict[str, object], scale: float = 1.0, unit: str = "s") -> str:
    def one(key: str) -> str:
        value = stats.get(key)
        return f"{float(value) * scale:.3f}" if isinstance(value, int | float) else "-"

    return f"p50 {one('p50')} {unit}, p99 {one('p99')} {unit}, max {one('max')} {unit} (n={stats.get('n')})"


# --- process samples -------------------------------------------------------------------------------


@dataclass
class Sample:
    rss: int  # bytes
    fds: int
    cpu: float  # user + system seconds


_libproc: ctypes.CDLL | None = None


def _darwin_fds(pid: int) -> int:
    global _libproc
    if _libproc is None:
        _libproc = ctypes.CDLL("/usr/lib/libproc.dylib", use_errno=True)
        _libproc.proc_pidinfo.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_int]
        _libproc.proc_pidinfo.restype = ctypes.c_int
    size = int(_libproc.proc_pidinfo(pid, 1, 0, None, 0))  # PROC_PIDLISTFDS: 8 bytes per fd
    if size <= 0:
        raise OSError(ctypes.get_errno(), f"proc_pidinfo({pid}) failed")
    buffer = ctypes.create_string_buffer(size + 8 * 64)
    used = int(_libproc.proc_pidinfo(pid, 1, 0, buffer, len(buffer)))
    return used // 8


def _ps_cpu(text: str) -> float:
    """`ps -o time=`: [[dd-]hh:]mm:ss.cc."""
    days, _, rest = text.strip().rpartition("-")
    parts = [float(p) for p in rest.split(":")]
    seconds = 0.0
    for part in parts:
        seconds = seconds * 60 + part
    return seconds + (int(days) * 86400 if days else 0)


def sample(pid: int) -> Sample:
    """The process's resident memory, open descriptors and CPU time, from the OS (any build answers the same way)."""
    if sys.platform.startswith("linux"):
        status = Path(f"/proc/{pid}/status").read_text()
        rss = re.search(r"VmRSS:\s+(\d+) kB", status)
        stat = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
        ticks = os.sysconf("SC_CLK_TCK")
        return Sample(
            int(rss.group(1)) * 1024 if rss else 0,
            len(os.listdir(f"/proc/{pid}/fd")),
            (int(stat[11]) + int(stat[12])) / ticks,
        )
    out = subprocess.run(["ps", "-o", "rss=,time=", "-p", str(pid)], capture_output=True, text=True, check=True)
    rss_kb, cpu = out.stdout.split()
    fds = _darwin_fds(pid) if sys.platform == "darwin" else -1
    return Sample(int(rss_kb) * 1024, fds, _ps_cpu(cpu))


def host() -> dict[str, object]:
    return {"host": platform.node(), "system": platform.system(), "machine": platform.machine(), "cpus": os.cpu_count()}


def commit() -> str:
    out = subprocess.run(["git", "-C", str(REPO), "rev-parse", "HEAD"], capture_output=True, text=True, check=False)
    return out.stdout.strip()


# --- a run's lifetime ------------------------------------------------------------------------------


def arguments(parser: argparse.ArgumentParser, binary: bool = True) -> None:
    """The options every row takes; `binary`: the one xapiand it starts."""
    if binary:
        parser.add_argument("--bin", type=Path, default=Path(os.environ.get("BIN", REPO / "build/bin/xapiand")))
    parser.add_argument("--out", type=Path, help="run directory (default build/cluster/rows-NAME-PID)")
    parser.add_argument("--timeout", type=float, default=1800.0, help="seconds for the whole run")
    parser.add_argument("--keep", action="store_true", help="keep the data directories of a passing run")


def run_dir(args: argparse.Namespace, name: str) -> Path:
    out: Path = (args.out or REPO / "build/cluster" / f"rows-{name}-{os.getpid()}").resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    return out


async def _orphaned(stop: Callable[[], None], main: asyncio.Task[object]) -> None:
    parent = os.getppid()
    while os.getppid() == parent:
        await asyncio.sleep(1)
    print("== rows.sh is gone: killing the nodes", flush=True)
    stop()
    main.cancel()


def run_main(
    body: Callable[[], Coroutine[Any, Any, int]],
    kill_now: Callable[[], None],
    close: Callable[[], Awaitable[None]],
    timeout: float,
) -> int:
    """Runs `body` under `timeout`, a signal and a dead parent (SIGKILLed rows.sh); `close` always runs.
    Exit 2 on a timeout or an interrupt, else `body`'s status."""
    if os.getpgrp() != os.getpid():
        os.setpgid(0, 0)  # the nodes join this group, and rows.sh kills the group

    async def bounded() -> int:
        loop = asyncio.get_running_loop()
        main = asyncio.current_task()
        assert main is not None
        for signum in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            loop.add_signal_handler(signum, main.cancel)
        watchdog = asyncio.create_task(_orphaned(kill_now, main))
        try:
            async with asyncio.timeout(timeout):
                return await body()
        finally:
            watchdog.cancel()
            await close()

    try:
        return asyncio.run(bounded())
    except TimeoutError:
        print(f"=== VERDICT: HARNESS ERROR (timeout after {timeout:g} s)", flush=True)
        return 2
    except (asyncio.CancelledError, KeyboardInterrupt):
        print("=== VERDICT: HARNESS ERROR (interrupted)", flush=True)
        return 2


def write_result(out: Path, row: str, result: dict[str, object]) -> None:
    payload = {"row": row, "commit": commit(), **host(), "time": time.strftime("%Y-%m-%dT%H:%M:%S%z")} | result
    (out / "result.json").write_text(json.dumps(payload, indent=1) + "\n")
    print(f"== result: {out / 'result.json'}", flush=True)


def remove_data(out: Path) -> None:
    for data in out.glob("**/data"):
        with contextlib.suppress(OSError):
            shutil.rmtree(data)
