"""Per-thread CPU of a process on macOS (proc_pidinfo PROC_PIDLISTTHREADS / PROC_PIDTHREADINFO)."""

from __future__ import annotations

import ctypes

PROC_PIDLISTTHREADS = 6
PROC_PIDTHREADINFO = 5


class ThreadInfo(ctypes.Structure):
    _fields_ = [("user", ctypes.c_uint64), ("system", ctypes.c_uint64), ("cpu_usage", ctypes.c_int32),
                ("policy", ctypes.c_int32), ("run_state", ctypes.c_int32), ("flags", ctypes.c_int32),
                ("sleep_time", ctypes.c_int32), ("curpri", ctypes.c_int32), ("priority", ctypes.c_int32),
                ("maxpriority", ctypes.c_int32), ("name", ctypes.c_char * 64)]  # fmt: skip


_lib = ctypes.CDLL("/usr/lib/libproc.dylib")


def threads(pid: int) -> dict[int, tuple[str, float]]:
    """Thread handle -> (name, user+system CPU in ms)."""
    buf = (ctypes.c_uint64 * 4096)()
    n = _lib.proc_pidinfo(pid, PROC_PIDLISTTHREADS, 0, buf, ctypes.sizeof(buf))
    if n <= 0:
        raise OSError(f"proc_pidinfo({pid}, LISTTHREADS)")
    out: dict[int, tuple[str, float]] = {}
    ti = ThreadInfo()
    for i in range(n // 8):
        h = buf[i]
        if _lib.proc_pidinfo(pid, PROC_PIDTHREADINFO, ctypes.c_uint64(h), ctypes.byref(ti), ctypes.sizeof(ti)) <= 0:
            continue
        out[int(h)] = (ti.name.decode(errors="replace"), (ti.user + ti.system) / 1e6)
    return out


if __name__ == "__main__":
    import os
    import sys

    for h, (name, ms) in sorted(threads(int(sys.argv[1]) if len(sys.argv) > 1 else os.getpid()).items()):
        print(hex(h), repr(name), f"{ms:.3f}")
