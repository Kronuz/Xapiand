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

"""The user a test that starts xapiand runs as: xapiand refuses root without --uid (main.cc demote).

Under euid 0 (FreeBSD CI runs ctest as root), `as_node_user(work, run)` gives `work` to `nobody` and runs
`run()` in a child that is `nobody`: the nodes it starts, its `xapiand` calls to their control sockets (which
answer the node's uid only) and the files it writes or copies in their directories all belong to one user.
The parent stays root to remove `work` afterwards. Any other user runs `run()` in place: nothing changes.
"""

from __future__ import annotations

import os
import pwd
import sys
import traceback
from collections.abc import Callable
from pathlib import Path


def as_node_user(work: Path, run: Callable[[], int]) -> int:
    """`run()`'s exit status, run as a user xapiand starts as, with `work` its own."""
    if os.geteuid() != 0:
        return run()
    nobody = pwd.getpwnam("nobody")
    os.chown(work, nobody.pw_uid, nobody.pw_gid)
    sys.stdout.flush()
    sys.stderr.flush()
    pid = os.fork()
    if pid == 0:
        code = 1
        try:
            os.setgroups([])
            os.setgid(nobody.pw_gid)
            os.setuid(nobody.pw_uid)
            code = run()
        except SystemExit as exc:  # a case's skip (77) or exit: the child ends with its status
            code = 0 if exc.code is None else exc.code if isinstance(exc.code, int) else 1
        # The child never returns into the parent's code: any other way out is reported and ends it.
        except BaseException:  # noqa: BLE001
            traceback.print_exc()
        finally:
            sys.stdout.flush()
            sys.stderr.flush()
            os._exit(code)
    return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
