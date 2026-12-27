# cert-ca-replace review: correctness

Commit: 1a52ffe93
Verdict: CHANGES
Date: 2026-12-27

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

Round 12, all at code 1a52ffe93 (journal 662de5d77), every one terminal and as expected:
- A1: 261227-070641-4a6518 (slow-stream), 261227-070647-0207e5 (rotate-stall x2),
  261227-070657-a77bab (stall-control), 261227-070909-fa1823 (ca_replace units),
  261227-070909-930033 (live, live-file), 261227-070704-36eef5 (build-test suite). The
  fails-without jobs 261227-070645-cdc274 (drain-by-long-r12), 261227-070651-727ebe
  (stall-drain-5s-r12) and 261227-070655-389e3e (settle-on-reports-r12) failed with FAIL lines.
- A2: 261227-070909-2356b6. A3: 261227-070910-c2dcd7, -3452ee, -0ac9b6.
- Round 11's unit and A2/A3 mutants (34db1d to 137db8, 4cc8e2), whose reverted product code round 12
  left unchanged. The round-7 stale-expiry mutant 261224-105752-614386 failed (exit 8), which
  covers `waits_` in Renewal::wait. I did not rerun any of these.
- CI run 52113412843 at 61151bfb4: ThreadSanitizer, TSan unit tests and ASan+UBSan passed. Functional
  E2E (docs) failed because the runner received a shutdown signal mid-build (exit 143, log in
  `ci/e2e.log` of my scratch directory), not because of the code. "Build + unit + smoke" and the ASan
  unit tests were still running when I wrote this.

## What I checked myself

I read the product diff in src/cluster: cert_renewal.*, ca_replace.*, node.*, server.cc,
membership_root.*, membership_node.*, identity.*, tokens.*, joins.cc, rpc_methods.cc and opts.cc. I
checked it against consensus 9093b49's `HostTransport::reload` and strata's `read_applied`.

1. **Rotation lifetime.**
   - No lock is held anywhere in the rotation path, so none is held across a suspension.
   - Every callback in Renewal and CaDriver that captures `this` is guarded by `alive_`.
   - The writer lambdas copy what they need and touch `this` only on home.
   - Leaves are held as up-referenced `shared_ptr<X509>`.
   - The `applied` callbacks of two reloads run in reload order: each loop is FIFO, and the counter
     makes the last loop post to loop 0. So a trust write racing a save cannot leave `loaded_bundle_`
     behind the transport's context. The transient `{0,0}` report in that race is corrected by the
     next `applied`.
   - `save_joined` refuses a leaf that does not chain to the bundle being saved. So no save writes a
     certificate from neither CA. A node that settle left behind narrows to [B] with an A leaf, and
     its invariant renews it at once. That is the designed failure row.
   - `ca_local`'s posted `packaged_task`s are kept alive by shared_ptr, so a 2 s timeout leaks
     nothing.
2. **Failure paths.**
   - A trust-write failure warns and retries on `trust_timer_`; unit `renewal` covers it at :600-605.
   - A save or CA-read failure goes to `failed`, which backs off and warns at the cap.
   - A damaged ca.pem at start throws, naming the file.
   - Ambiguous `ca_begin`/`ca_advance` outcomes are re-read by the next tick.
   - Mint is refused both at the route and in the root's prepare.
   - `ca_begin` re-checks settled inside prepare, so check-then-act is closed there.
3. **Tests.** The units and process cases check values: record CAs and signer, file bytes, the
   report pair, refusal text, and a dial of the A leaf refused. The mutant table covers each
   product clause I could map to a fix.
4. **Concurrency beyond TSan.** One check-then-act, C1, which I probed.

Probe (scripts under `.scratch/xapiand/review-cert-ca-replace-correctness/`):
- `run_stale_guard.sh`, which applies `patch_probe.py` and `stale_guard.cc` to the job's checkout.
  It adds a unit case `stale-guard`: a CaDriver on fake hooks whose record read is answered after
  `leads()` turned false and only this node is up.
- Job 261227-085358-9a8b31 at 1a52ffe93: `FAIL ../tests/cluster/test_ca_replace.cc:995:
  CHECK(advances == 0)`, then `stale-guard exit 1; driver exit 0`.
- Job 261227-082001-d96453 timed out on a bug in my probe (`run_one` with no `restart()`), so its
  result is void.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | CaDriver checks its guard at the tick (`leads()`, which needs Membership's liveness table, and `full_at`, ca_replace.cc:202-216) but acts on the record read's answer without checking it again (:217-228, then `decided` at :231-240). `read_applied` confirms the lead by a quorum probe and then waits for the chore (strata group.hh `read_applied`), so its answer can land after the lead moved. Membership drops the table when the lead moves (membership_node.cc:472). With no table, `ca_members` marks every other member not up (node.cc:594), and resigning skips members that are not up (ca_replace.cc:61). So `behind` is empty and the driver settles once `drained` has passed since the last progress. The commit needs this node to lead the root group again before Membership's next tick rebuilds the table, which is a narrow window, and an unsigned member then renews at once. Still, a settle while up members are under A refuses calls between nodes, which A1 forbids. | Probe job 261227-085358-9a8b31: `test_ca_replace.cc:995: CHECK(advances == 0)` FAILS (the probe case is `stale_guard.cc` in my scratch directory) | In the record callback, before `decided`, check `hooks_.leads()` again, plus `full_at` (a re-election moves it later), and skip when either fails. Add the probe as a unit `driver` row that fails without the fix. Also consider making `ca_members` with no table answer "undecidable" rather than "all down". | the driver acts only on a guard true when it acts | |
| C2 | no | gap | this branch | N33, judged: `read_ca_file` has no size cap and no regular-file check (ca_replace.cc:308-317; called at server.cc:433). A FIFO path blocks `open` on the control socket's thread with no end. `/dev/zero` reads until memory runs out. A `/dev/fd/N` path (for example from `--ca <(...)`) opens the server's own fd N, not the CLI's. The path comes from the local operator over the control socket, so I count this as hardening, not a correctness defect: there is no remote input, the cluster's own traffic keeps serving, and only the control routes stall. | file:line | Refuse anything but a regular file, and cap the read at about 64 KiB (one certificate plus one key is under 2 KiB), refusing past it as `does not read`. | operator input is bounded | |
| C3 | no | nit | this branch | Resigning's deadline branch settles while the last-signed member's old links still drain whenever `resigning` < `drained` (ca_replace.cc:71; unit `driver` asserts this at test_ca_replace.cc:849-858). Only the test switch XAPIAND_CLUSTER_CA_DEADLINE can set it that low; the release default is 10 min, above 35 s. | file:line | `max(resigning, drained)` in that branch, or leave as is. | settle after the drain | |
| C4 | no | nit | this branch | live's `rotated`/`unverified` sums count a node whose `--local` does not answer as 0 (test_ca_replace.py:483-485). So `unverified == 0` can pass with a node unread. | file:line | Check that each running node answered. | values, not counts | |

N32 (`drained` is a literal, not derived from `drain_by`), N27, N35 and N36 stay as the design lens
left them. I re-found N32 at ca_replace.h:307 and cert_renewal.h:76 and have nothing to add.

## Not run

- No cluster-level repro of C1's interleaving (a root-lead loss and regain during a record read). The
  unit probe shows the driver's behavior, not how often a cluster reaches it.
- The FIFO and `/dev/zero` behavior in C2 is not probed; it is standard `ifstream` semantics.
- No sanitizer or platform runs of my own; those are CI's.
- I did not wait for CI's remaining jobs or rerun the E2E job that the runner shutdown killed.
