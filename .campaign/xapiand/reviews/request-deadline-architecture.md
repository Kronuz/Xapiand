# request-deadline review: architecture

Commit: 119abc032
Verdict: rule and split: the grep gate is a regression net and says so; today's waits are listed by the compiler (a census job: 37 task waits, 15 of them a primitive the gate never matched); the class ends by types in quest typed-waits after the release (src waits only through an `Until` made from a `WaitBound`), with no task library change required
Date: 2026-12-27

Read: the quest file and its 2026-12-27 ruling, reviews/cluster-design.md "Converge ruling fourth check" (W4),
reviews/request-deadline-design.md (both rounds), reviews/request-deadline-correctness.md, the journal at
Xapiand:3bfa98c5d, `campaign status request-deadline`, PLAN.md D204-D211 and D233, the code at Xapiand:119abc032
(the gate, its self-test, the note's 113-row table, src/cluster/deadline.h, every site named below), the pinned task
library (task:477a7d3: task/sync.hh, task/cancel.hh, task/timing.hh, task_asio.hh), the reviewer's slip.py and
slip2.py with job 261227-142412-49aa90, and CI run 52148059944. The worktree's uncommitted edits were not read.

Probes (scripts in .scratch/xapiand/architecture-request-deadline/, all at Xapiand:119abc032, none is evidence):

| Job | What it ran | Result |
|---|---|---|
| 261227-145225-2d1e1a | census.py: a copy of the pinned task with each wait primitive marked `[[deprecated]]`, all 107 src units compiled `-fsyntax-only` against it; every use is a compiler warning at its file:line. 399 s on 4 cores | 37 task waits; the gate matches 22 and none of the 15 `task::await_asio` waits. 40 empty tokens made in 13 files. Its control (the spellings slip2 used) is reported in full |
| 261227-144303-9cb478 | typed_probe.py: wait_poc.h compiled against the pinned task and deadline.h; 16 unbounded shapes written against it | the control compiles; the compiler rejects all 16 |
| 261227-144701-dd6db6 | `harness/async_check.sh --strict`, the blocking-call gate CI already runs | exit 1: 1 unclassified hit, 4 allowlist rows over their count |
| 261227-145011-7ce57c | `xapiand_test_node waiting_for_its_turn`, plain RelWithDebInfo build | `FAIL ../tests/test_node.cc:1470`, as CI's ASan and TSan jobs |

261227-144442-a7790b is the census before `await_asio` was marked (22 waits, all matched); 261227-144135-7c2893 and
261227-144302-17042b are the census failing its own control (an include path, a duplicate count), fixed in the script.

## 1. The blocking rows

The class's three design rounds, with the correctness rows of the same commit, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| cluster-design fourth check (Xapiand:8e0ee6fac, before D211 moved the class here) | | 3: W1 consensus reads, W2 shared settings loads, W3 the pins' room, each a wait with no token | | 1: W4, the gate has no definition | |
| design and correctness at Xapiand:0bec7a579 | 1: R2, round 5's detached save outlives its gate | 1: R1, the commit join at shard.cc:943 | | 3: D1 and D2 (the gate passes 12 added waits), D3 (the state reads A3 and A4 met) | |
| design re-check at Xapiand:119abc032 | 1: D4, round 6's statement joiner hides a wait inside a lambda | | | 1: D5, `unrequested` and asio timers are outside the patterns | |

Totals: 2 introduced by the previous fix, 4 the same class at a new site, 0 new, 5 proof gaps, 0 already on main.

Every row that named a wait in src is closed with a fails-without test (W1 and W4 261227-084213-6cd402 with mutants
261227-084243-ef8acb and 261227-084228-5b8f8a, W2 261227-104100-d63c78, W3 261227-075305-7c8a9f, R1's join
261227-115156-e0e10d and 261227-115159-a16760, R2 261227-115146-825718 and 261227-115149-f420c7). The two rows that opened the item again,
D4 and D5, name no wait in src: both say what the gate cannot see. Since round 5 the loop runs on the instrument,
not on the product. The gate grew from 91 lines and 9 patterns (Xapiand:0bec7a579, 78 rows) to 171 lines and 14
patterns plus three name harvesters and a 118-line self-test (Xapiand:119abc032, 113 rows), and slip2 still passed
12 of its 15 new cases.

## 2. The invariant the current shape cannot hold

"A wait ends by its caller's bound" relates two values, the request's `WaitBound` and whatever the wait primitive is
handed to end it, and no type relates them: A6's type stops at the API, and from there the relation is a
convention at each site that only text can check.

- **The primitives have an unbounded form, and for two of them it is the only form.** `task::event` is awaited
  with nothing (task/sync.hh:123); `task::await_asio(init)` likewise (task_asio.hh:523). Every bounded event wait in
  src is the same hand-written idiom, a `cancel_callback` that sets the event and then the bare `co_await`
  (index_delete.cc:153-166, single_flight.h:120-121, shard.cc:949-957, wide_search.cc:66-67). The other 9 event
  awaits and 13 of the 15 `await_asio` waits end by another mechanism (an RPC call's deadline, a post, a timer, a
  lookup's callback), which nothing at the await states.
- **A token can be empty, and `{}` spells it with no name.** `task::cancel_token()` never fires (task/cancel.hh:296),
  and it is the default of `sleep_until` and `sleep_for` (task/timing.hh:217, :221), of `budget` and of `deadline`'s
  parent. So "takes a token" is not "bounded". The committed table shows it: three rows give "the request's token" as their source of time, and on
  every document write that token is empty by construction. The write views arm `task::budget script_budget(
  REQUEST_SLICE, {}, ...)` (search_views.cc:1335, :1443, :1906), `turn_token()` returns the budget's token
  (handler.h:196), and it is the only end of the script state's lock (lua/processor.cc:908-910), of a schema
  flight's joiner (schemas_lru.cc:568, :820) and of the proposal's placement (the design re-check's N9). The gate
  passes all three rows, and must: no regular expression follows a token to where it was made.
- **The bound becomes a token by hand, seven times, under three rules.** `task::deadline<engine::Host>` is armed
  from a `WaitBound` at index_delete.cc:72-79, index_resolver_lru.cc:527-531, pool.cc:399, :451-456 and :2218-2221,
  shard.cc:950-954 and handler.cc:1668-1671 (the census's eight `deadline::token()` sites; the eighth is the
  shutdown's, pool.cc:2065). With no host, six of the seven arm nothing; the gates arm on the control loop's
  timers. For `unrequested`, four arm nothing, the turn and the commit join take the turn timeout
  (pool.cc:378-386) and `caught_up` takes 30 s.
- **A fresh bound has a public name.** `cluster::unrequested` is named 37 times in 10 files, `WaitBound::deadline()`
  hands a raw time point back out 24 times, and the cluster headers still take 51 raw `time_point` deadlines.

A gate over this shape has to recover three facts from text: which expression waits (it depends on the operand's
type, so a reference, a pair of parentheses, a stored awaitable or a lambda hides it), whether its token descends
from a bound (data flow), and whether a request reaches it (the call graph). Each fix round added the spellings the
last probe used, and each probe was built from the same list of shapes, W4's. That list never had `await_asio`:
the census finds 15 such waits the gate does not match and the note does not name, 9 of them on a request's path
(shard_map.cc:573, :594, :610, :635, :650, :661, :743, :773, the root-record lookups every request makes, and
manager.cc:1871, a create's placement; the rest are the join's, the membership's and the signal loop's). By reading,
each of the 9 hands its bound or deadline to the lookup whose callback completes it, so this is a gap of the
inventory, not an unbounded wait. Three rounds of widening and two reviewers' probes did not see it; the compiler
listed it in under seven minutes, with the same marks that report all three spellings slip2 slipped past the gate
(a reference, parentheses, a stored awaitable; the census control).

So, to the first question: **no text gate over wait shapes ends this class.** It can only be a regression net. A
text check is sound in one case: when it matches a name a file must spell to get the capability at all (a type, a
maker), and the rule is "this name appears only in these files, this many times". That is the lexical shadow of a
type rule, and it is what remains once the types exist (section 3).

## 3. The design that ends it

**Deletion first: the claim.** The 2026-12-27 ruling's "so a new unbounded wait cannot land" is deleted, with the
note's and the gate's wording that implies it. The gate keeps its job as a net and claims exactly this: *every
statement of src the patterns match is named by one row, a row names as many as it states, and an `open:` row
fails; it says nothing about a wait written another way.* Under that claim a shape that slips the patterns is a
nit (the reviewer already rates N7's variants so), and a wait in src with no row stays blocking. The cost is the
forward guarantee, which moves to the types below; before the release (D233) little code is added under it.

The net is also not hung. Neither script is in tests/CMakeLists.txt or ci.yml (`git grep request_deadline_waits`
finds only the two scripts, the note and the journal), so a wait another quest lands never meets it, while the
ruling said "run in the suite". And it is a second copy of a mechanism CI already runs: harness/async_check.py
(rules, an allowlist of file, anchor, class and count, stale rows) covers condition variables, futures, sleeps and
locks with the same row shape. The two disagree at this commit: search_views.cc:1219's sleep has a row in the note
and is unclassified in the allowlist (261227-144701-dd6db6).

**What proves "every wait a request can reach ends by its bound" at the landed commit.** Three things, none of them
the patterns:

1. Each site's fails-without test, which A8 already requires and the correctness lens checked.
2. The inventory from the compiler. The census lists every use in src of task's event await, lock, sleep and
   `await_asio`, and every place an empty token is made, in any spelling. Committed as
   tests/test_request_deadline_census.py with its expected counts by file and kind, and run as A8's job at the
   head, it fails on any new site until that site has a row with its source of time. It needs no change in src or
   in task. What it cannot see: a use made inside a standard template (an `optional::emplace`), a library's own
   waits (strata's `propose` and `read_applied`, the catalog's pin, consensus's driver, http's `read` and `push`),
   the standard library's blocking waits (async_check's rules, in CI) and time points built by hand.
3. The closure-first reading of the table (A4), with its rows true: the three rows above say what really ends them.

**The mechanism that ends the class: typed waits.** No existing mechanism holds the invariant, since A6's
`WaitBound` stops at the API. One header, `src/wait.h`, becomes the only place src touches a task wait primitive:

| Type | What it is | What it removes |
|---|---|---|
| `Until` | a `WaitBound` armed as a token: made only from `(timers, bound, cancel)`, or with a cap (a turn's timeout, a nudge's 5 s); no default constructor, none from a time point; `token()` for library calls, `expired()` for busy against cancelled | the seven hand-armed deadlines and their three rules for `unrequested` and two for "no host": each rule becomes a named constructor, so no behavior changes silently |
| `Event` | `task::event` with no `co_await` of its own: `wait(until)`, or `settled(settler)` where another mechanism ends it, the settler an enumerated name (`rpc_call_deadline`, `loop_post`, `timer`, `client_body`) | the hand-written cancellable waits (the gates' waiter keeps its own leave, which swaps the entry's event under `mtx_`, index_delete.cc:153-165); the nine unlabeled completions get a name a row can cite |
| `Mutex` | `task::async_mutex` whose `lock` takes an `Until` | `lock(cancel_token{})`, `lock({})`, `lock()` |
| `sleep(d, until)`, `completed<Sig>(settler, init)` | the same for `task::sleep_for` and `task::await_asio` | a fixed sleep; the 13 token-less `await_asio` waits get their settler |

The probe 261227-144303-9cb478 compiles this shape (all but `completed`) against the pinned task: the bounded forms
compile, and the compiler rejects all 16 unbounded shapes, among them every case slip2 slipped that concerns a task primitive (an
event through a member, a reference or parentheses; a wait inside a lambda; a stored lock awaitable; a lock given
`task::cancel_token{}` or `{}`; an `Until` from `now() + 5 s` or from a saved `now()`; a sleep with no end).

What the types do not do, and what holds it instead:

- A raw `task::event` is still spellable in any file that includes task.hh. A names rule holds it: `task::event`,
  `task::async_mutex`, `task::sleep_`, `task::await_asio`, `task::deadline<` and `cancel_token{}` appear only in
  src/wait.h, and `unrequested` and `settled(` appear with a count per file. This is text, but closed: a file must
  spell the type to make one. It goes into async_check's rules, which CI runs, and
  tests/test_request_deadline_waits.py, its self-test and the 113-row table are deleted. The census then expects no
  site outside src/wait.h.
- A request path that names `unrequested` (D5): the count per file, each row naming its runner. No type can tell a
  request's function from a chore's, because the same APIs serve both.
- Raw time points in the cluster's RPC signatures (51 parameters): out of scope; a later step only if a finding
  needs it.

Size, from the census: 37 waits (13 event awaits in 7 files, 5 locks in 3, 4 sleeps in 3, 15 `await_asio` in 5),
8 hand-armed deadlines in 5 files, 4 cancel callbacks, 7 defaulted token parameters (pool.h:833, :838, :847, :851,
:873, index_delete.h:211, single_flight.h:164) and the 9 empty tokens that feed a wait with no bound beside them
(handler.h:196 and its three sources, schemas_lru.cc:568 and :820, lua/processor.cc:908, http_relay.cc:89,
shard.cc:999): about 65 sites and 55 type mentions in 25 files of src, plus src/wait.h. The `(bound, cancel)`
parameter pairs stay, so the tests' 81 mentions in 16 files move only where a default goes.

**The task library** (shared with Detent; only the owner approves a change): nothing above needs one. Two changes
would make it better, and both can follow:

- T1, additive: `event::wait(cancel_token)`, a cancellable wait that unlinks its own waiter. Today a cancel can only
  set the whole event, which is why each waiter owns a `shared_ptr<task::event>` (an allocation per wait). The
  waiter list is a lock-free stack whose `unlink` is teardown-only (task/sync.hh:126-140), so this is real work in a
  lock-free primitive with its own tests.
- T2, opt-in per consumer: a macro under which `event::operator co_await()`, `async_mutex::lock()`, the token-less
  `await_asio` and the default `cancel_token()` are deprecated, so every build of Xapiand does what the census does
  in a job. It must be opt-in: Detent names `task::event` 14 times and strata awaits a token-less `lock()` twice
  (by grep, not built).

**Tests that prove it ends** (typed-waits): a compile test beside A6's (tests/test_request_deadline.cc: `requires`
expressions that `Event` has no `co_await`, `Mutex::lock` takes no token, `Until` has no default and no time-point
constructor), with a mutant that gives `Event` an `operator co_await`; the census with no expected site outside
src/wait.h, whose fails-without is this commit (37 sites); async_check's names rule with a self-test case per name;
and the existing site tests and their mutants (G1, W1-W4, R1's join, R2, R3), unchanged and still killing.

## 4. What lands now and what splits

**Lands in request-deadline**, as one increment on Xapiand:119abc032 with no change in src:

1. The claim: the note's gate section, the gate's docstring and the quest's ruling say what section 3 says.
2. The census, committed with its expected counts, run at the head as A8's inventory job. Rows for what it lists
   and the table lacks: the 15 `await_asio` waits (9 on a request's path, each with the lookup's bound as its
   source) and http_relay.cc:89, a relayed body's `push` that waits for room with an empty token until the view
   reads or abandons.
3. Three rows made true: lua/processor.cc `resident_lock.lock(token)` (on a write the token is empty: the holder is
   a script under its instruction limit, an exclusion), the schemas_lru joiners (on a write they end with the
   leader's load, by the leader's bound) and the proposal (N9).
4. D4 and D5 (a), as the reviewer specified them: every pattern match counted by its own line; `unrequested`,
   `await_asio` and the asio timer names matched, each with rows and a self-test case. These are names, and after
   them the patterns are frozen until typed-waits deletes the gate.
5. The quest's known remainders: A3 N-g (the consensus pin) and A4's two open rows.

Three things block the landing and are not of this class:

- **A master test fails at this code on every build.** tests/test_node.cc:1470,
  `test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time`: 261227-145011-7ce57c (plain build,
  "MISSING the write that was waiting at the shutdown: HTTP/1.1 404") and CI 52148059944 (ASan and TSan). The
  child's log has the cause: the PUT arrives at 14:51:08.39 and is answered a 5xx at 14:51:16.392, 8.0 s later.
  That is W4 (Xapiand:d226bc053, pool.cc:378-405): the turn wait now ends at the request's deadline, where master
  waited the 30 s turn timeout and applied the write at 14 s. The test asserts clean-close's guarantee that a write
  admitted before a stop is let finish while the shutdown's budget has time. W4 narrows it, so it is the owner's
  call. Options: (a) the request's deadline holds during a stop too; the test's turn comes at 5 s, and a second
  case shows a write past its deadline answers 503 and the node still exits 0 with nothing abandoned
  (recommended: one deadline, one rule); (b) a write admitted before a stop waits by the shutdown's budget
  instead, a second source of time for one wait, against A6; (c) keep master's behavior for writes, against A8.
- **async_check fails**: search_views.cc:1219 `engine::sleep_for` is unclassified, and four rows are over their
  count (single_flight.h, write_route.cc, index_delete.cc twice). harness/async_allowlist.tsv is in
  cert-ca-replace's file set, so the lead widens this quest's set or lands the rows himself.
- **CI has never been green on this branch.** Of its last three runs, 52130645283 and 52139372665 were cancelled
  and 52148059944 is red on the two items above; its plain job stopped at async_check (ci.yml:74), before its
  ctest step (ci.yml:83).

**Splits: quest typed-waits**, after request-deadline lands and after the release unless the owner pulls it in
(D233; it is no v0.4.0-parity bug). Criteria: A1 src/wait.h with the types of section 3 and the compile test and
its mutant; A2 every site the census lists moved, the census expecting none outside src/wait.h; A3 the names rule
in async_check and the regex gate, its self-test and its table deleted; A4 the site tests and their mutants still
pass and still kill; A5 [ci]. Its file set is request-deadline's plus harness/ and tests/CMakeLists.txt.

**For the owner:**

1. The shutdown guarantee W4 narrows (options above; default (a)).
2. typed-waits before or after the release (default: after, D233).
3. The task changes T1 and T2 (default: neither now; typed-waits does not wait for them).

**The ruling to record** (`campaign converge request-deadline --ruling`):

> The class is one: a wait a request or RPC can reach that does not end by that request's bound. Its sites at this
> code are A4's table, and their completeness is shown by the compiler, not by patterns: the census
> (tests/test_request_deadline_census.py; reviews/request-deadline-architecture.md, job 261227-145225-2d1e1a) lists
> every task wait and every empty token in src, and each has a row. The wait gate is a regression net: it fails
> when the table and the tree disagree on a statement its patterns match and claims nothing about a wait written
> another way; "a new unbounded wait cannot land" is withdrawn. One increment lands here with no change in src: the
> claim restated, the census committed, rows for the 15 `await_asio` waits and the relay's push, three rows made
> true, D4 and D5 (a) fixed with their self-test cases. After it a shape that slips the patterns is a nit; a wait
> in src with no row is blocking. The design that ends the class is quest typed-waits (after the release, D233):
> src waits only through src/wait.h, whose waits take an `Until` made from a `WaitBound`, so the compiler rejects
> a wait with no bound; it deletes this gate. Remaining here: A3 N-g, A4's two open rows, the allowlist rows, and
> the owner's call on test_node.cc:1470.

## 5. Process causes

| What let the loop run | The change that stops it |
|---|---|
| The ruling made an absolute claim for a regular expression ("cannot land"). Any probe refutes it and none confirms it, so each design round was certain to find a row | A ruling claims for a text gate what its self-test lists. "Cannot" needs the compiler: a type, or a census |
| The instrument was reviewed as the product. Since round 5 the blocking rows named no wait in src | A row against a gate blocks when it names a site in src, or a claim a criterion makes. Otherwise it is a nit or a hunt row |
| Every probe came from the same list of shapes as the gate (W4's), so three rounds agreed on a list that lacked a whole primitive, `await_asio` | An inventory is taken from an independent source once: the compiler, here |
| The fix round added mechanism to the gate (a statement joiner, name harvesters, counts) and the joiner introduced D4 | A gate's fix round adds its negative self-test cases first, and they run before the review |
| Reviews ran on a head that was never green. No CI run had completed, the round's "suite" was the `^cluster_` check and `xapiand_test_node settings`, and a master test that W4 breaks (round 4 by reading, not bisected) was found by nobody | One whole-suite job, or one completed CI run, per round before a review launches |
| Two text gates over one class, in two tables, one of them in no suite and the other's allowlist in another quest's file set | One gate. A quest that adds waits holds the allowlist |
| A8 read met on unit tests while its own gate job failed (N8) | The gate's job, and now the census, are cited under A8 |

Not run: no site was moved to the typed shape, and `Event::wait` is three of the four sites' idiom by reading, not
by a test. The bounds of the 9 request-path `await_asio` waits were read, not probed. What the client was answered in
261227-145011-7ce57c is read from the child's log (a 5xx, 8.0 s after arrival), not from the socket. Detent's and
strata's uses of the unbounded forms are counted by grep. Session: a subagent of the lead, not titled
`xapiand · architect request-deadline`.

## Converge confirmation (Xapiand:157341a98)

Commit: 157341a98
Verdict: APPROVE
Date: 2026-12-29

The ruling of Xapiand:338bfad99 stands as recorded: the class, its sites and its design are unchanged by rounds
8-10, and what remains is evidence with no code change. Scope: this one question. Correctness is another reviewer's.
No job was run.

Read: sections 3 and 4 above, the ruling in the quest file (line 82), PLAN D238 and D241, `campaign status
request-deadline`, the design lens's "Re-check (rounds 8-10, Xapiand:157341a98)", `git log --no-merges
c806f3fa7..HEAD` on the quest branch (head Xapiand:d5fb61132) with the diffs of its four code commits
(9999c01c8, 194a29c88, 9b45b6660, 157341a98), and both mutants' diffs against 157341a98.

### 1. The blocking rows since the ruling

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| design check of the increment (Xapiand:6c0caedb5, round 7) | | 1: D6, the root leader's read behind the 9 request-path `await_asio` rows | | | |
| design re-check (Xapiand:157341a98, rounds 8-10): APPROVE | | | | | |

One blocking row in four code rounds, and it is the ruling's instrument working: the census forced a row for each
`await_asio` wait, and the row's source of time was false on the leader. D6 named a wait in src, so it blocked as the
ruling says. Nothing since names the gate. The design lens's nine open rows are nits (N15-N19, N1-N3, N6, N7).

### 2. What rounds 8-10 changed, against the ruling

Each code commit closes a remainder the ruling lists, and none adds one:

| Ruling's remainder | Commit | What it did |
|---|---|---|
| A3 N-g | 194a29c88 | consensus pin at 1f288fc; `rpc_entry(call)` takes the served call's deadline, which deletes a fresh bound |
| A4's two open rows | 9999c01c8, 194a29c88, 157341a98 | the leader's lookup path (D6) and `cluster_record` read by `applied_until`; the gate has no `open:` row (261229-130803-c779c3) |
| the allowlist rows | 194a29c88 | `async_check --strict`: 0 unclassified, 0 owed (261229-130809-99ef2d) |
| the owner's call on test_node.cc:1470 | 194a29c88 | D238, option (a): `turn_deadline` has no branch for a stop (pool.cc:378-387), one deadline and one rule |

- **The class is still one, and its inventory is the same size.** The census at the code lists 37 task waits, as it
  did at Xapiand:119abc032 (261229-130808-bdfc86: 168 rows, 0 failures). The fixes add no wait primitive: they hand
  the asker's bound to waits that already existed. The census's expected counts gain one hand-armed deadline, in
  membership_root.cc (`applied_until`), under two of its kinds.
- **The gate is still a net and its patterns stayed frozen.** tests/test_request_deadline_waits.py is byte-identical
  between 6c0caedb5 and 157341a98 (`git diff --stat` lists only the note, the census and two self-test anchors).
  Its docstring and the note (note:170) still claim the net and nothing more. `read_by(` and `applied_until(` were
  not added as patterns (the design lens's N7), which is the ruling held, not a gap: the census sees them.
- **No second mechanism.** `applied_until` (membership_root.cc:833-835) is the existing hand-armed idiom, a
  `task::deadline` under the loop's stop. `control_entry()` is the old argument-free `rpc_entry` body under an honest
  name, called once at the control head's arrival (control.cc:170). Every new bound parameter is required.
- **typed-waits is still the design that ends the class** (D241, after the release). Rounds 9-10 enlarge its work
  and do not change its shape (AN1, AN2 below).

### 3. Nothing after 157341a98 changes the code

`git diff --stat 157341a98..d5fb61132` lists one file, .campaign/xapiand/journal/request-deadline.md; the same diff
over `src tests harness docs CMakeLists.txt .github` is empty. The six commits after it (247992581, 287bd4f89,
024aa64d8, 3b47b8eb4, de560cf1b, d5fb61132) are journal entries. So the "6 evidence rounds since its last decision"
in `campaign status` counts job submissions at journal-only heads, not fix rounds. The ruling's own reset condition
is met: the design lens approved after it, accepted at Xapiand:fe1be0fdc.

The two mutants are honest reverts, each one commit whose parent is 157341a98:

| Mutant | Diff against 157341a98 | The fix it reverts |
|---|---|---|
| a6-default-r2, Xapiand:2c0eb5580 | src/manager.h:294, one line: `cluster::WaitBound bound = cluster::unrequested` | A6's required bound on `resolve_index_endpoints` (Xapiand:3aa85b810). The hunk is the same as a6-default's (Xapiand:14c685349) |
| a9-from-arrival-r2, Xapiand:ae71f9e55 | src/server/search_views.cc, three hunks: `deadline_of` returns `request.begins + request_budget`; the streamed blob's `part(bound_of(request))` and `read_chunk`'s `received` stamp are removed | All three src lines A9 added (Xapiand:1387941cb). The hunks are the same as a9-from-arrival's (Xapiand:2063c664d) |

Neither touches a test, the note or another file. They were rebuilt because tests/cluster/test_request_deadline.py
changed in round 9 (the control case), which staled the first pair's records, not because A6's or A9's code changed.

### 4. What remains, and the ruling to record

Remaining: the queued evidence at the head (A2, A5, A6, A9), CI (A7) and the correctness re-check of rounds 9-10
(accepted at 3bfa98c5d; eight files changed since). None is a design question. A blocking row from the correctness
lens that names a wait in src is a site of this class and is fixed under this ruling; it does not reopen it.

> Architecture confirmation at Xapiand:157341a98 (reviews/request-deadline-architecture.md, "Converge
> confirmation"): the ruling of Xapiand:338bfad99 stands unchanged. Rounds 8-10 closed its own remainders (A3 N-g,
> A4's two open rows, the allowlist rows, D238) with no new wait primitive (census 261229-130808-bdfc86: 37 task
> waits, 168 rows, 0 failures), no change to the gate's patterns and no second mechanism, and the design lens
> approved them (accepted Xapiand:fe1be0fdc). No commit after 157341a98 changes the quest's code: the "6 evidence
> rounds" are reruns at journal-only heads and two mutants rebuilt on 157341a98 (a6-default-r2 Xapiand:2c0eb5580,
> a9-from-arrival-r2 Xapiand:ae71f9e55), each the one-commit revert of its fix. That count is the tool's false
> positive (campaign-v3: only changes to the quest's code tree count). Remaining: evidence at the head, CI and the
> correctness re-check. A rerun is not a round; a finding that names a wait in src is a site of this class.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| AN1 | no | note for typed-waits | Rounds 9-10 add 15 `time_point until` parameters in src/cluster headers and a ninth hand-armed deadline built from one (`applied_until`). Section 3's `Until` has no constructor from a time point, and section 3 left the cluster's raw time points out of scope; at this site both cannot hold | membership_root.cc:833-835; `git show 194a29c88 157341a98 -- 'src/cluster/*.h'` | typed-waits A2 carries the `WaitBound` down these signatures (server.cc holds `r.bound`), or A1 gives `Until` a named constructor for a deadline received from a bound. Add the site to its inventory |
| AN2 | no | note for typed-waits | `control_entry()` is a fifth maker with no argument; the names rule of section 3 counts `unrequested` per file and not this | deadline.h:68, :92-95; control.cc:170; the design lens's N16 | Count `control_entry(` per file in typed-waits' names rule, or have it take the arrival |
| AN3 | no | process | The converge counter counted evidence submissions at heads that differ from the approved code only in the journal | section 3 above | campaign-v3's rule: a round is a change in the quest's code tree. Until it lands, the lead records the ruling above |

Not run and not checked: no job; the queued mutant jobs' outcomes (that each fails its test with a FAIL line is the
evidence's and the correctness lens's); CI at the head; correctness of rounds 9-10. `campaign status` shows only the
two 2026-12-27 rulings, so the lead's ruling naming the false count was not there to read. Session: a subagent of
the lead, not titled `xapiand · architect request-deadline`.
