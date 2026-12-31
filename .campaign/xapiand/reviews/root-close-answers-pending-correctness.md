# root-close-answers-pending review: correctness

Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c
Verdict: APPROVE
Date: 2026-12-31

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Scoped re-review of fix round 1 (Xapiand:6a1869a9f, Xapiand:e26b3cd50, Xapiand:ef1a2307d) against round 0's
review at Xapiand:12859fef2. The branch head Xapiand:77bb76f16 differs from ef1a2307d only in the journal.

## Evidence I relied on

- 261230-083304-aa77ae (Xapiand:7785b3cc8, the same src and tests as the head): close-run, close-record,
  close-join, unbind-bound, unbind-bound-closed and cluster_server_closed_unbind pass. unbind-bound-closed takes
  1.81 s in all.
- 261230-073842-ab2100 (mutant Xapiand:43af7f428, the closed root's `close(deadline)` back to `close()`): fails
  with "the closed node's first unbind answered false in 5001 ms". This is F1's fails-without.
- 261230-073855-4c7971 (mutant fix-reverted-r1): unbind-bound fails. 979c10, 3f951b and 6d878a are the A1/A2
  mutants, which this round did not touch.
- 261230-073807-a652b6: the suite at Xapiand:a00e4c9d7, whose src and tests match the head (ef1a2307d changes
  only harness/async_allowlist.tsv).
- 261230-102256-9beb3e: seed-rejoin x100 at the head, 0 failures.
- Branch CI 52790724387 at ef1a2307d: success, including `async_check --strict` (ci.yml:74-77), which checks the
  new allowlist rows' counts.
- 261230-073837-c58d59 shows "failed", but it never ran: exit 125, the slot's build stamp was incomplete. It is
  not a test failure.
- 261221-193335-c8f3b3 (root-close-deadline's mutant: unbind closes the closed root with `now()`): an idle closed
  root's close with a spent deadline is left (fds 1 to 1). F2 below rests on this run.

## What I checked myself

No probe job: the one finding below follows from the code and from the c8f3b3 run. I read node.cc
`on_loop`/`drain`/`quiesce`/`unbind`/`stop`/`~Node` (772-886), membership_root.cc `RootRecords::close`
(1620-1690) and `~RootRecords` (1264), server.cc `~Server`/`stop`/`quiesce`/`unbind` (837-873), groups.cc's loop
threads (122-138) and `Groups::unbind` (403-416), and manager.cc's stop from quiesce to `_Exit` (1497-1690). I
also read the docs diff, the census and allowlist rows, unbind-bound-closed, closed_unbind
(test_cluster_node.cc:2008-2032), and root-close-deadline's review of its F2.

Q1. Does unbind(deadline) now end by its deadline? Yes for root_->close, the drains and on_loop, including on a
loop that does not run.
- `Server::unbind` calls `quiesce(deadline)` (server.cc:868). On a quiesced node that is `!running_`, which
  returns at once (node.cc:801).
- The closed root's close takes the deadline (node.cc:842). Every wait in `RootRecords::close` is bounded: the
  `changing_` spin by `past()`, the home step and the group's close by `wait_until`, and `inflight` by `past()`
  (membership_root.cc:1642-1685).
- A close left there sets `root_left_` and answers false before `transport_->stop()`. A later call answers false
  at node.cc:832, and the manager takes `_Exit` (manager.cc:1653, 1660-1666).
- The drains poll through `on_loop`, whose `wait_until(deadline)` returns nullopt on a held loop
  (node.cc:780-782). At most 5 ms of sleep runs past the deadline (node.cc:792-794).
- What stays unbounded runs only after every loop answered its drain poll, and the doc says so (N6).
- unbind-bound-closed holds loop 0 and gets false within 3 s. Its mutant ab2100 does not return by 5 s.

Q2. Do the fix's waits stay on the main thread? Yes.
- The only callers of `Node::quiesce`/`unbind` are server.cc:864/872. `Server::quiesce`/`unbind` are called
  from `XapiandManager::join` (manager.cc:1527, 1653). `~Server` runs through `cluster_server.reset()`
  (manager.cc:1686), and `~Node` through `~Server`.
- `join` runs on the main thread (manager.cc:1145-1149, "every path joins here, on the main thread"), as does
  `~XapiandManager`'s join (581).
- `on_retired` runs on the home loop but only raises SIGTERM (manager.cc:1208-1211).
- `make_node` runs only in the constructor (server.cc:829). No loop calls these, so `on_loop` cannot deadlock on
  its own loop. The allowlist rows' caller lists match.

Q3. Did the fix introduce a new defect?
- A deadline that throws or terminates in a destructor: none. With `max`, `on_loop`, `drain` and
  `RootRecords::close` skip time arithmetic (node.cc:777-778, membership_root.cc:1633-1636), and
  `past()`/`now() >= max` are false. `~Server` catches. N5 closed: the stops are now posted, so none rethrows
  through `answer.get()` into `~Node`. A throw from a stop would now terminate the loop's thread
  (groups.cc:127-130 has no catch), as any posted handler would. The stops are flag sets and timer cancels
  (departure.cc:60, membership_node.cc:420, ca_replace.cc:169, shard_map.cc:369).
- Lost answers: none. A close left at its home-step wait still answers every `pending_` fallback when the loop
  runs that step (membership_root.cc:1650-1664). A close left later has already answered them.
- A late lambda touching freed memory: none on the process path. A timed-out poll (`[this]`) and a left home step
  (`[this, quiet]`) run on loops whose Node and RootRecords are never destroyed: the manager reaches `_Exit`
  before `cluster_server.reset()`. unbind-bound-closed leaks its node in a child on purpose, and a later unbind's
  polls queue FIFO behind the abandoned ones (one thread per loop, groups.cc:127). Ordering after the unwaited
  stops: the root's close posts its home step to the same loop after them, so an open node's shard-map quiesce
  still runs before the root closes.
- A changed behavior: F2.

Q4. N2 and the docs.
- N2 changed: the manager passes the stop's own `deadline` (manager.cc:1653; D245).
- stop.md step 5, control-plane.md Stop 3, shard-groups.md, node-teardown.md's table and bounds, and
  request-deadline.md's four census rows (counts match node.cc: one `milliseconds(5)`, two
  `return answer.get()`) all match the code.
- Two places do not: closed_unbind's own comments (F2), and the manager's warning (N7).

Every state and event of the teardown, for an open and a closed node:
- running: `quiesce` posts the stops and drains the seeds, and false keeps the node running and stopping;
  `unbind` returns true when no quiesce began and false while stopping.
- quiesced (open root closed, or closed root kept): `quiesce` true; `unbind` closes a closed root, then stops
  and drains.
- draining (a drain left): `unbind` drains on; `quiesce` true.
- root left (by either call): both false, final.
- unbound: both true, and nothing polled (node.cc:834-838).

Each event leads to the state the table says. A root left is final in both calls, as documented.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | defect | this branch | Closed. The closed node's unbind is now bounded by its deadline: `root_->close(deadline)`, and a left close sets `root_left_` and answers false (node.cc:841-845). Server's quiesce inside unbind takes the deadline (server.cc:868). | aa77ae (passes), ab2100 (mutant fails: no return by 5 s); node.cc:841-850; membership_root.cc:1642-1685 | done | every wait in `unbind(deadline)` ends by its deadline | |
| F2 | yes | defect | this branch | D245 brings back root-close-deadline's F2: a closed cluster of one whose stop has little or no time left at unbind now exits 75, abandoned, where master exits 0. Stop 3's loop breaks on a successful `join` with up to 10 ms past the deadline (clamp at least 1 ms, manager.cc:1634-1637). The manager then passes that spent or nearly spent `deadline` to `unbind` (manager.cc:1653). The idle closed root's close is left at its home-step wait (membership_root.cc:1665; shown by c8f3b3: fds 1 to 1). Even when it closes, the drain's first `on_loop` `wait_until(past)` answers nullopt (node.cc:780-782). Either way `_Exit(EX_TEMPFAIL)` follows, Stop 4's staged closes do not commit, and the next open replays them. On master the root's close takes no deadline (root-close-deadline F2's closure, class "no caller passes an expired deadline to the root's close"), and round 0 gave unbind a fresh 30 s. closed_unbind still passes only because it calls `unbind()` with no deadline. Its comments (test_cluster_node.cc:48 "whatever time the stop has left", :2008-2009 "a stop whose deadline is spent by then still closes it") now state a property the process no longer has (journal Rulings 8). D245's text does not mention that it reverses that closure. | manager.cc:1634-1637, 1653; node.cc:842, 780-782; membership_root.cc:1665; 261221-193335-c8f3b3 | Pick one. (a) Keep the one bound strict and reserve unbind's share: Stop 3's join ends `SHUTDOWN_GRACE_MIN` before `deadline`, so unbind gets at least 250 ms. (b) Floor unbind's deadline at `max(deadline, now + SHUTDOWN_GRACE_MIN)`, at most 250 ms past D16; an idle close takes about 54 ms (b152cd). (c) Keep D245 as is: record in D245 that it reverses root-close-deadline F2 (exit 75 for a stop that spends its bound by Stop 3), fix closed_unbind's two comments, and add a test of the spent-deadline outcome. Test for (a)/(b): compute unbind's deadline in one helper (like `http_shutdown_grace`). closed_unbind then calls `quiesce(t0)` and `unbind(helper(t0))` and expects true and fds -1. It fails at this head, where the helper is `deadline` itself. | no caller passes an expired deadline to the root's close | round 1 (Xapiand:6a1869a9f) |
| N1 | no | gap | this branch | Carried. The free-loop branch of `drain` (node.cc:792-793) is still unexercised. The contributor's Rulings 9 argues the mutant is equivalent except for a race: past the deadline the next `on_loop` `wait_until` times out unless the loop already ran the poll. I agree; the lead accepts or rules a test hook. | node.cc:785-797 | Lead: accept (recommended) | every wait in `unbind(deadline)` ends by its deadline | |
| N2 | no | gap | this branch | Closed. The unbind bound is now the stop's one bound (D245), and the docs say so. Its side effect is F2. | manager.cc:1653; stop.md step 5; node-teardown.md bounds 2 | done | the stop's one bound | |
| N3 | no | gap | this branch | Closed. TSan job f5604d builds in `build-tsan` with `FETCHCONTENT_BASE_DIR=$PWD/.deps-tsan`. | f5604d spec | done | sanitizer evidence isolation | |
| N4 | no | nit | this branch | Closed. node-teardown.md: the fallbacks' outcome is unknown, and the parts step's waits are named. | node-teardown.md:19-23, 42 | done | | |
| N5 | no | nit | this branch | Closed. The stops are posted (node.cc:807-820), so none rethrows through `on_loop` into `~Node`. | node.cc:807-820 | done | | |
| N6 | no | gap | this branch | Waits in unbind with no deadline remain after the drains: `Groups::unbind` waits on every loop (groups.cc:403-416), plus the writer join and two rounds per loop (node.cc:854-866). The closed root's `g->index->close()` after its group's close (membership_root.cc:1688) is a fourth, which the journal's site list and the doc ("its own") do not name. Each runs only after every loop answered its drain poll, on local CPU or disk. No step that holds a loop then is known in the process (Stop 3 closed the groups). The doc's parts row says "not bounded". | groups.cc:403-416; node.cc:854-866; membership_root.cc:1688 | Name `index->close()` in node-teardown.md's unbind-stop row, or bound it with the rest | every wait in `unbind(deadline)` ends by its deadline | |
| N7 | no | nit | this branch | The quiesce warning still names "its stops", which quiesce no longer waits for. | manager.cc:1528-1529 | "(the seeds' drain or the root's close)" | | |

## Not run

- No probe at this head for F2. Its outcome rests on the code (wait_until on a spent deadline) and on
  root-close-deadline's c8f3b3 run of the same close. A process-level stop of a closed cluster of one that spends
  its bound by Stop 3 was not run.
- TSan 25x 261230-101820-f5604d (A5) was still running; I did not rerun it.
- The manager's abandoned exit after an unbind past its bound is read, not run (journal Rulings 6).
- The session is a subagent of the lead, not a session titled `xapiand · reviewer root-close-answers-pending
  correctness`.

## Re-check at 01d39ec9a (Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c)

Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c
Verdict: APPROVE
Date: 2026-12-31

The round above reviewed Xapiand:ef1a2307d and left F2. This one reviews its fix and every round since, against
`git diff ef1a2307d..01d39ec9a -- src tests docs` (src/manager.cc, src/manager.h, src/cluster/server.h, test_node.cc,
test_cert_renewal.cc, test_cluster_node.cc, the docs), and the stop in `XapiandManager::join` (manager.cc:1515-1700)
with Node's unbind behind it. test_ca_replace.py's one change in that range is master's 8f2e0a87e. The branch head
Xapiand:7e29102fc differs from 01d39ec9a only in the journal. The design lens reviewed the stop's table at the same
commit; I cite its re-check where it covers the same ground.

### Evidence I relied on

- 261231-062414-d7776a: the suite at fb590772c (code = 01d39ec9a), 347 of 347.
- 261231-062418-8379ce at 01d39ec9a: unbind-reserve (3.29 s), unbind-bound, unbind-bound-closed, close-run/record/
  join, cluster_server_closed_unbind and test_node (all its cases) pass.
- Mutants, each done with exit 1: 7e1224 (Xapiand:4c08857d1, no reserve: `before_unbind` returns the deadline;
  unbind-reserve and the table both counted), f98699 (unbind given `before_unbind`), b2a206 (pre-drain at master's
  bound), 3f55e5 (graces from D), 50717f (the cancel at `before_unbind`), 9528a3 (Stop 2 at `before_unbind`),
  242451 (wait and join at `before_unbind`), 50a13e (Xapiand:4aed84ec0, the cancel's false goes on: FAIL
  `CHECK(!destroyed)`).
- ASan+UBSan in its own tree: the chore-past-the-bound test passes 3x at fb590772c (261231-083516-2744ba) and
  fails at 4aed84ec0 with `use-after-poison` (261231-083518-c80873).
- The round above's F1 evidence (aa77ae, ab2100) for the closed root's bounded close at unbind.
- CI at 7e29102fc red only on cluster_ca_replace_process_cold-resigning, the hunt.md:877 recurrence.

### What I checked myself

No probe job: the question F2 left (does the manager hand unbind a spent deadline when the stop did its work in
time) is now answered by a pure function's unit test and a Node-level test that, together, cover the path; nothing
in between takes a bound of its own (point 2).

Q2, F2. Lead ruling 14 took the round above's option (a): keep D16's one bound and reserve its last slice for
unbind.
- Where every step ends by S = D - `unbind_reserve`, unbind gets at least 1.5 s: the steps that go on end by S by
  construction (`pre_drain` = S - http_stop, graces sized from S; manager.cc:418-420), the steps that abandon end
  when their work does, and unbind takes D (manager.cc:1679). The idle closed root's close takes 0.41-0.59 s, 0.74 s
  at worst (node-teardown.md:56-59, macOS). Master's exit 0 is kept there.
- Tests that fail without it: unbind-reserve quiesces by S, sleeps to S, then calls `unbind(D)` and expects true
  and the root gone (test_cert_renewal.cc:640-656); 7e1224 fails it. The stop_bounds unit test pins
  `pre_drain`/`graces` to D - reserve and `unbind` to D (test_node.cc:1468-1492); f98699, b2a206 and 3f55e5 fail it.
- 75 where a step abandoned: every abandon sets `abandoned_` before `_Exit(EX_TEMPFAIL)` (Stop 1 :1600-1606, cancel
  :1612-1618, Stop 2 :1636-1639, Stop 3 :1663-1670, quiesce and unbind :1678-1683), each row tested (the design
  re-check's point 2), the cluster's two at Node level only (C3).
- What is still not master's: an abandoning step (Stop 1's wait, the cancel, Stop 2, Stop 3) that finishes between
  S and D leaves unbind less than the reserve, and the stop may exit 75 where master exits 0. The converge ruling,
  the journal's Round 3 table and node-teardown.md:55-56 state it; D245 does not (C1). The ruling refused a floor
  past D, so this is the owner's call, not a defect of the fix.
- closed_unbind's two comments now say what it tests (test_cluster_node.cc:48, 2008-2010), and the warning names
  "the seeds' drain or the root's close" (manager.cc:1549, the round above's N7).

Q3, what the rounds introduced.
1. Use-after-free: none found. The cancel's false (round 3) now abandons: `close()`, `destroy_roots()`, Stop 2 and
   the control loop's `destroy_roots` are skipped, and `_Exit` precedes every reset (manager.cc:1611-1647,
   1686-1692). 2744ba vs c80873 shows the difference under ASan. Stop 3 still runs after it, as after Stop 1's
   abandon on master, and touches no HTTP task.
2. A step that overruns D: none past a poll. `cancel_all` polls each 1 ms (pool.cc:243-260), the drains 10 ms,
   Stop 3's join clamps to [1, 10] ms, and unbind's waits end by its deadline plus one 5 ms sleep (the round
   above's Q1). The bounds come from one function, read once per step (design re-check point 3).
3. An exit code that lies: none found. `abandoned_` is only ever set to true, and exit 0 follows only when Stop 1
   finished, `cancel_all` answered true, the drains left nothing running, Stop 3's join answered true and unbind
   answered true. One loss in the tests, not the code: test_root_close's "leaves no root close" checks look for
   round 0's old warning text (C2).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F2 | no | defect | this branch | Closed. Unbind keeps the last 1.5 s of the bound from the steps that go on, so a closed cluster of one whose steps end by S closes its root and exits 0, as on master. | unbind-reserve (8379ce pass, 7e1224 FAIL); test_node.cc:1468-1492 (f98699, b2a206, 3f55e5 FAIL); manager.cc:414-429, 1679; server.h:143-150 | done | no caller passes an expired deadline to the root's close | round 1 (Xapiand:6a1869a9f) |
| C1 | no | nit | this branch | An abandoning step that finishes in (S, D) leaves unbind less than the reserve: exit 75 where master exits 0. The converge ruling states it, but PLAN D245 does not record that it narrows root-close-deadline F2's closure. It narrows user-visible behavior, so it is the owner's call (the design lens's N5). | PLAN.md:445; node-teardown.md:55-56; manager.cc:1663, 1679 | Owner: keep it and record it in D245 (recommended), or floor unbind past D (refused by Rulings 14). | no caller passes an expired deadline to the root's close | |
| C2 | no | nit | this branch | `ROOT_CLOSE_LEFT` holds the quiesce warning's pre-c334b93bf text, so test_root_close.py:81 and :140 can no longer fail. run_case's DEADLINE_LINE still fails every case on the new line. cluster-membership.md:106 still says a closed root closes at unbind "with no deadline", which D245 changed. (Design N9, N10.) | test_cluster_process.py:398-400, 3711, 3943-3945; test_root_close.py:81, 140; cluster-membership.md:106; manager.cc:1549 | Update the constant, harness_selftest.py:46 and the doc row. | | |
| C3 | no | gap | main | The manager's exit 75 after a left quiesce or a false unbind is read, not run, in any process test; both lines are master's (Rulings 6). (Design N11.) | manager.cc:1544-1551, 1678-1683 | Hunt candidate. | every wait in `unbind(deadline)` ends by its deadline | |
| C4 | no | gap | this branch | `unbind_reserve` (1.5 s) is twice a worst case measured on loaded macOS only. Linux and FreeBSD closes are not measured. | server.h:143-145; node-teardown.md:56-59 | Measure the idle closed root's close on Linux and FreeBSD before release, or name the platform in the doc. | | |
| N1 | no | gap | this branch | Carried: `drain`'s free-loop branch, unexercised (lead's call, Rulings 9). | node.cc:785-797 | Lead: accept | every wait in `unbind(deadline)` ends by its deadline | |
| N6, N7 | no | gap, nit | this branch | Closed: node-teardown.md's unbind-stop row names the index's `close()` (line 39); the warning is reworded. | node-teardown.md:39; manager.cc:1549 | done | | |

### Not run

1. No process-level stop of a closed cluster of one whose steps run to S, or past it: F2's outcome rests on the
   unit and Node-level tests above, which cover each half of that path.
2. TSan 25x (261230-234241-7c2c0d, A5) is still queued at af0737909; this verdict does not stand in for it. Branch
   CI at 7e29102fc is red on the ca_replace flake only.
3. `unbind_reserve` on Linux or FreeBSD (C4).
4. This session is a subagent of the lead, not a session titled `xapiand · reviewer root-close-answers-pending
   correctness`.
