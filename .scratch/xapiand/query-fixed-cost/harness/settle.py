#!/usr/bin/env python3
"""query-fixed-cost r4: open a loaded data dir with BINARY, read INDEX once (a missing-id GET opens it) unless
INDEX is -, keep the server idle for SECS, stop it gracefully (SIGTERM).

  settle.py HARNESS SF LATDIR BINARY DATA PORT SECS INDEX

The speed-floor driver starts and stops it, as stamprun.py does; the caller checks the dir with loadstate.sh after.
"""

from __future__ import annotations

import sys
import time
import urllib.error
import urllib.request
from pathlib import Path


def main() -> None:
    harness, sf, latdir, run, data, port, secs, index = sys.argv[1:9]
    sys.path.insert(0, latdir)
    import floor_c  # pyrefly: ignore[missing-import]

    sy = floor_c.driver(sf).adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{port}")
    t0 = time.monotonic()
    system.start(sy.Launch(run, data, int(port), cpus=4, shards=1, keep=True))
    try:
        if index != "-":
            try:
                with urllib.request.urlopen(
                    f"http://127.0.0.1:{port}/{index}/qfc-settle-missing", timeout=30
                ) as r:
                    status = r.status
            except urllib.error.HTTPError as e:
                status = e.code
            print(f"settle: GET /{index}/qfc-settle-missing -> {status}")
        time.sleep(float(secs))
    finally:
        system.stop()
    print(
        f"settle: {run} open on {data} for {secs} s, stopped after {time.monotonic() - t0:.1f} s"
    )


if __name__ == "__main__":
    main()
