# root-close-answers-pending review: correctness

Commit: Xapiand:12859fef2
Verdict: CHANGES
Date: 2026-12-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

None had a result at review time: every evidence job was still queued (261230-010225-94014e,
-010228-435208, -010230-4e4f81, -010233-03b6f6, -010235-b2d2f8, -010309-0fdd5c, -010311-07a688,
-010627-71257d, -010625-b4daf7), and so was my probe. The verdict rests on reading the code at
12859fef2 (the branch head a13cf7de7 differs only in the journal). The one blocking finding is
deterministic from the code (file:line below); the probe confirms it once it runs. The jobs' designs
check out: the full-revert mutant Xapiand:9a22aa524 kills close-run, close-record, close-join and
unbind-bound by construction (master drops a held call's answer when `!alive`, and master's unbind
ignores the deadline), and 07a688 shows master's seed-rejoin fails a 500 ms save-to-reload window.

## What I checked myself

Read: membership_root.cc `run`/`record`/`close` and every `run` caller's fallback; joins.cc's hook
chain (`request` -> `issue` -> `cluster_record` -> Issuer -> `admit`, and `relay`); node.cc
`on_loop`/`drain`/`quiesce`/`unbind`/`stop`/`~Node`; server.cc `quiesce`/`unbind`; manager.cc's stop
from quiesce to `_Exit(EX_TEMPFAIL)`; deadline.h's WaitBound; the D16 docs (stop.md,
control-plane.md); the four new tests and the seed-rejoin change.

Q1, every held call answered once: yes, at an open node. `run` registers a fallback in `pending_` on
the home loop, and the completion's post and close's home step both run on the home loop, which is one
thread (groups.cc:127). Whichever runs first answers: `*alive && pending_.erase(call)` short-circuits,
so a late completion touches neither the answer nor `this`. `record` goes through `run`, so it uses
the same path. The fallbacks' own `Done`s call `refresh()`, which returns because `group_` is already
released. A call made after close finds `!group_` and posts its fallback, so the join hook's retries
through the Issuer end too. The relay path is bounded by its 10 s RPC.

Probe 261230-012151-24c9dc (scripts `.scratch/xapiand/review-root-close-answers-pending-correctness/`
`build.sh`, `run.sh`, `insert.py`, `probe_cases.cc`, `sleep500.py`; its own slot and an ASan
dependency tree) runs four things:

1. The four new tests under ASan.
2. `probe-close-race`: 16 runs whose chore gate opens 0 to 30 ms after the stop starts, so the work's
   completion races close's home step. It checks one answer per call and prints how often each order
   was reached.
3. `probe-closed-unbind`: F1.
4. seed-rejoin x12 with the head's test and the 500 ms window. It must pass where master's test fails.

Q2, the deadlines: `on_loop` bounds each wait on a loop, and `stopping_` and `draining_` make a
retry resume where the last call stopped. A retry's polls queue FIFO behind the abandoned ones on the
same loop, so nothing is destroyed under a leftover poll. `~Node` calls `stop()` with no deadline, so
it never destroys the transport under a live task. The manager leaves through `_Exit` with no
destructor in between. One hole: F1.

Q3, the bounds: the manager's unbind bound is `cluster::unrequested.deadline()`, one of WaitBound's
makers, and quiesce keeps D16's stop slice. `on_loop`/`drain` are poll helpers, not a second bound
mechanism. Is 30 s right? As a value, yes: it covers the longest transport task left once the root has
answered (a relay's 10 s RPC). But it starts at the call, outside D16's one bound (N2).

Q4, the tests: the seed-rejoin change fixes the test, not the product. The renewal saves node.pem on
the writer and reloads the context one post later, and the old context stays valid. Reading the two
until they match within 2 s still fails a reload that never lands (`dials->expires > first->expires`)
and a context stuck one renewal behind (it never matches). It does not mask the race. Run 4 of the
probe shows it tolerates the window.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | A closed node's `unbind(deadline)` does not end by its deadline. Before the drain it runs `root_->close()` with no deadline (src/cluster/node.cc:844). That waits for its home step on loop 0 with `f.wait()` (src/cluster/membership_root.cc:1632), then for the group's close and the work in flight, each bounded only by `max` (membership_root.cc:1672-1687). Holding loop 0 is unbind-bound's own scenario (tests/cluster/test_cert_renewal.cc), and a hung checkpoint disk does the same. Either way the manager's 30 s bound (src/manager.cc:1654) never fires for a closed cluster of one, the founder's configuration before its first token: the stop hangs instead of leaving through `_Exit(EX_TEMPFAIL)`. This breaks the Outcome and A3. node-teardown.md:38 says this step waits on "none". | Code path above. Probe 261230-012151-24c9dc `probe-closed-unbind`: a closed founder, quiesced, loop 0 held, `unbind(now + 500 ms)` not returned by 5 s (pending) | Pass unbind's deadline to the closed root's `close` (a fresh 30 s, so F2's spent-stop-deadline case in test_closed_unbind still closes). A close left at it sets `root_left_` and returns false, so the manager abandons. Fix the doc row. Test: unbind-bound's closed-node twin, failing without the fix | every wait in `unbind(deadline)` ends by its deadline | |
| N1 | no | gap | this branch | unbind-bound holds loop 0, not a Links task. Its first poll times out in `on_loop` whatever the transport holds, so the branch where a free loop keeps answering "not drained" until the deadline (node.cc:792) is never exercised. A mutant deleting that line survives every test. A3's "a test that holds a Links task past the bound" is shown only for a held loop. | node.cc:792; test_cert_renewal.cc `test_unbind_bound` | A case with a transport task that outlives the deadline on a free loop, or a mutant of node.cc:792 killed by a test | every wait in `unbind(deadline)` ends by its deadline | |
| N2 | no | gap | this branch | The unbind bound is 30 s from the call, outside D16's one bound. stop.md:6-15 and control-plane.md:43,74 say `Server::unbind` ends inside the 35 s, and node-teardown.md says 30 s past whenever unbind starts. The worst case is now about deadline + 30 s. Master was unbounded, then threw, so this is no regression of D16, but the docs disagree. | manager.cc:1654; stop.md:6; control-plane.md:74 | Lead or owner rules: keep 30 s and amend D16's docs (outside the file set), or clamp to D16's deadline with a floor, the shape quiesce uses (`max(deadline, now + SHUTDOWN_GRACE_MIN)`) | the stop's one bound | |
| N3 | no | gap | this branch | A5's TSan job 261230-010625-b4daf7 shares the quest slot's `$PWD/.deps` with the build-ninja and build jobs. FetchContent's `-build` dirs (libworkpool.a, libmsgpack.a, libzstd.a and 4 more) are then one tree for two flavors, against proof standard 5. Its first build rebuilds them, so this run is likely sound. A later non-TSan build in this slot can then link TSan archives. | job specs; .deps/*-build | Run it in its own slot or `-DFETCHCONTENT_BASE_DIR=$PWD/.deps-tsan`, as leader-none-bound-tsan did | sanitizer evidence isolation | |
| N4 | no | nit | this branch | node-teardown.md:20 calls the fallbacks the "did not commit" answer. Close answers before the work in flight ends, so the work can still commit. An admission retried after "unavailable" is a known pin, so the retry is harmless, but the doc should say "not known to commit". node-teardown.md:40 says "none" for the parts step, which waits on two rounds per loop and the writer join (node.cc:855,862). | node-teardown.md:20,40 | Wording | | |
| N5 | no | nit | this branch | "Never throws" holds only if the stops do not throw. `on_loop` with no deadline rethrows the stops lambda's exception (`answer.get()`), so `~Node` would terminate. The same was true of master's `at_home`. | node.cc:772-781 | Note it in the header, or catch and log in the stops lambda | | |

## Not run

- No result yet from any evidence job or from probe 261230-012151-24c9dc. When it ends, read its
  `probe-close-race`, ASan and seed-rejoin-500ms lines. A failure there is a new blocking finding
  until it is root-caused.
- No process-level test of the manager's abandoned exit after an unbind past its bound. It is read,
  not run (journal ruling 6).
- The cross-thread safety of `pending_` rests on every `run` caller being on the home loop. I checked
  this by reading (shard_map posts to home, as do joins, membership and departures), and TSan job
  b4daf7 is the run that checks it.
- The session is a subagent of the lead, not a session titled `xapiand · reviewer
  root-close-answers-pending correctness`.
