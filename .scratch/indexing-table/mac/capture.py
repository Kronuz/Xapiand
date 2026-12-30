#!/usr/bin/env python3
"""capture.py OUT TAG MODE BIN [ARGS...] -- run BIN as the closing harness's server and capture its memory peak.

MODE plain: BIN as is.  MODE msl: BIN under MallocStackLogging=1 (full: every malloc and free with its stack).
MODE lite: BIN under MallocStackLogging=lite (live allocations with their stacks); each time its footprint passes the
last snapshot's by SNAP_STEP bytes (and SNAP_FLOOR), `malloc_history -allBySize` and `vmmap --summary` of the
suspended-while-read process go to OUT/TAG.snapN.{bysize,vmmap}.txt, at most SNAP_MAX of them.
While BIN runs, its phys_footprint (proc_pid_rusage, RUSAGE_INFO_V4) goes to OUT/TAG.footprint.tsv at 100 Hz.
On SIGTERM (the harness's stop) a finisher in its own session captures BIN, still running: `vmmap --summary` to
OUT/TAG.vmmap.txt and, in msl mode, a memory graph with the full stack history to OUT/TAG.memgraph; then it sends
BIN SIGTERM and writes OUT/TAG.done. BIN runs in its own session too, so the harness's killpg (and its SIGKILL after
120 s) reaches only this wrapper, and the capture completes either way.
"""

from __future__ import annotations

import ctypes
import os
import signal
import subprocess
import sys
import time

libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
U64 = 8
OFF_PHYS = 16 + 7 * U64  # ri_phys_footprint
OFF_LIFE = 16 + 28 * U64  # ri_lifetime_max_phys_footprint


def footprint(pid: int) -> tuple[int, int]:
    buf = ctypes.create_string_buffer(1024)
    if libc.proc_pid_rusage(pid, 4, buf) != 0:
        return 0, 0
    raw = buf.raw
    return int.from_bytes(raw[OFF_PHYS : OFF_PHYS + 8], "little"), int.from_bytes(raw[OFF_LIFE : OFF_LIFE + 8], "little")


def cpu_ns(pid: int) -> int:
    """User plus system time (ri_user_time, ri_system_time: mach ticks, nanoseconds on Intel)."""
    buf = ctypes.create_string_buffer(1024)
    if libc.proc_pid_rusage(pid, 4, buf) != 0:
        return 0
    raw = buf.raw
    return int.from_bytes(raw[16:24], "little") + int.from_bytes(raw[24:32], "little")


def alive(pid: int) -> bool:
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    return True


def watch(base: str, wrapper: int, pid: int) -> int:
    """Stops BIN when the wrapper dies without a finisher (a cancelled job's SIGKILL), so no server outlives it."""
    while alive(pid):
        if not alive(wrapper) and not os.path.exists(base + ".finishing"):
            os.kill(pid, signal.SIGKILL)
            break
        time.sleep(0.5)
    return 0


def finish(base: str, mode: str, pid: int) -> int:
    open(base + ".finishing", "w").close()
    t1 = time.monotonic()
    with open(base + ".vmmap.txt", "w") as fh:
        subprocess.run(["vmmap", "--summary", str(pid)], stdout=fh, stderr=subprocess.STDOUT)
    if mode == "msl":
        with open(base + ".leaks.log", "w") as fh:
            argv = ["leaks", str(pid), "--fullStackHistory", "--noContent", f"--outputGraph={base}.memgraph"]
            subprocess.run(argv, stdout=fh, stderr=subprocess.STDOUT)
    with open(base + ".summary.txt", "a") as fh:
        fh.write(f"capture_seconds {time.monotonic() - t1:.1f}\n")
    os.kill(pid, signal.SIGTERM)
    for _ in range(600):
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            break
        time.sleep(0.1)
    else:
        os.kill(pid, signal.SIGKILL)
    open(base + ".done", "w").close()
    return 0


def main() -> int:
    if sys.argv[1] == "--watch":
        return watch(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
    if sys.argv[1] == "--finish":
        return finish(sys.argv[2], sys.argv[3], int(sys.argv[4]))
    out, tag, mode, binary, *args = sys.argv[1:]
    if "--version" in args:
        os.execv(binary, [binary, *args])
    os.makedirs(out, exist_ok=True)
    base = os.path.join(out, tag)
    tools_env = {k: v for k, v in os.environ.items() if not k.startswith("Malloc")}
    env = dict(tools_env)
    if mode == "msl":
        env["MallocStackLogging"] = "1"
    if mode == "lite":
        env["MallocStackLogging"] = "lite"
    snap_step = int(os.environ.get("SNAP_STEP", 8 << 20))
    snap_floor = int(os.environ.get("SNAP_FLOOR", 32 << 20))
    snap_max = int(os.environ.get("SNAP_MAX", 12))
    snaps: list[int] = []
    stop = {"at": 0.0}

    def on_term(signum: int, frame: object) -> None:
        stop["at"] = stop["at"] or time.monotonic()

    signal.signal(signal.SIGTERM, on_term)
    signal.signal(signal.SIGINT, on_term)
    proc = subprocess.Popen([binary, *args], env=env, start_new_session=True)
    for stale in (".finishing", ".done"):
        if os.path.exists(base + stale):
            os.unlink(base + stale)
    subprocess.Popen(
        [sys.executable, os.path.abspath(__file__), "--watch", base, str(os.getpid()), str(proc.pid)],
        env=tools_env,
        start_new_session=True,
    )
    t0 = time.monotonic()
    peak = life = 0
    with open(base + ".footprint.tsv", "w") as fh:
        fh.write("t_s\tphys_footprint\tlifetime_max\n")
        while proc.poll() is None and not stop["at"]:
            cur, life = footprint(proc.pid)
            peak = max(peak, cur)
            fh.write(f"{time.monotonic() - t0:.2f}\t{cur}\t{life}\n")
            fh.flush()
            if mode == "lite" and len(snaps) < snap_max and cur >= max(snap_floor, (snaps[-1] if snaps else 0) + snap_step):
                n = len(snaps)
                snaps.append(cur)
                ts = time.monotonic() - t0
                snap = f"{base}.snap{n}"
                os.kill(proc.pid, signal.SIGSTOP)  # one instant: the zone totals and the sites agree
                held, _ = footprint(proc.pid)
                try:
                    with open(snap + ".vmmap.txt", "w") as so:
                        subprocess.run(["vmmap", "--summary", str(proc.pid)], stdout=so, stderr=subprocess.STDOUT, env=tools_env)
                    with open(snap + ".bysize.txt", "w") as so:
                        so.write(f"# t={ts:.2f} s phys_footprint={cur} stopped_at={held}\n")
                        so.flush()
                        subprocess.run(["malloc_history", str(proc.pid), "-allBySize"], stdout=so, stderr=subprocess.STDOUT, env=tools_env)
                finally:
                    os.kill(proc.pid, signal.SIGCONT)
                after = held
                fh.write(f"# snap{n} at {ts:.2f} s: {cur} before, {after} after, done at {time.monotonic() - t0:.2f} s\n")
                continue
            time.sleep(0.01)
        cpu_at_stop = cpu_ns(proc.pid) if proc.poll() is None else 0
        if proc.poll() is None:
            cur, life = footprint(proc.pid)
            fh.write(f"{time.monotonic() - t0:.2f}\t{cur}\t{life}\n")
    if proc.poll() is not None:
        open(base + ".done", "w").close()
        return proc.returncode
    with open(base + ".summary.txt", "w") as fh:
        fh.write(f"mode {mode}\nsampled_peak_phys_footprint {peak}\nlifetime_max_phys_footprint {life}\n")
        fh.write(f"stop_at_s {stop['at'] - t0:.2f}\ncpu_ns {cpu_at_stop}\n")
    subprocess.Popen(
        [sys.executable, os.path.abspath(__file__), "--finish", base, mode, str(proc.pid)],
        env=tools_env,
        start_new_session=True,
    )
    return proc.wait()


if __name__ == "__main__":
    sys.exit(main())
