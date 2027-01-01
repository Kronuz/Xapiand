# cluster-gate review: design

Commit: Xapiand:f0f89281647b4d112733efb20fad79c91656b4bb
Verdict: APPROVE
Date: 2026-12-31

Round 3, the design re-check of the converge ruling (Xapiand:11ea7c35f, per the architecture review
Xapiand:a6bd25bbb sections 3 and 4), over `git diff b2ad6664e..f0f892816 -- harness docs`. The head does what the
ruling says and no more. The report's verdict is gone (the Rows State column, "Gate sample", "Jobs", "Verdict"),
F10 is in its Findings, and no generator, classifier or table selftest was added. `BUILD_INPUTS` names `gate.sh`
and `gate_linux.sh`, `key()` fails when git cannot read the tree, `gate.sh inputs` prints the list, and selftest
mode `buildkey` checks both halves and fails at a93e42475's harness. The rest of the diff is the master merge
(`docs/mechanisms/request-deadline.md` and `harness/async_allowlist.tsv` equal master's), the selftest's tally
line (so the tool reads a failed mode), and the report's "The verdict run" section, which is procedure, not a
verdict. The ruling ends both halves of the class at `key()`. One site outside `key()`, the consensus fuzz
directory, is still keyed without its builder (G11, low consequence, non-blocking). The branch against master
touches only `harness/`, `docs/gates/cluster-release.md` and its journals, so the increment is safe to land early
once CI is green: its selftest, fails-without and `cluster` check passed.

## Evidence I relied on

- Fails-without 261231-213142-88c668 at 1ab032f68 (the head's code; f0f892816 adds journal text only), `buildkey`
  under a93e42475's harness: exit 1, "the test failed without the fix, as it must". Both halves fail there: linux
  key `b600bea670e7` at 0798ac914^ and at 0798ac914, and with no git `bin host` exits 0 with
  `host/e69de29bb2d1/xapiand`.
- Host build 261231-213104-51ba62: done, `host/1d98b343225e/xapiand`, the builder-keyed path.
- Selftest 261231-213135-7063f0 at 1ab032f68: exit 0, "12 of 12 modes pass"; `buildkey` PASS (linux keys
  `598397ca9912` at 0798ac914^ and `de02aa6d8f74` at 0798ac914; no git: exit 2, no path).
- The `cluster` check 261231-213149-7b69b5 at 1ab032f68 (`run.sh check` on 3 and 5 nodes): exit 0.

## What I checked myself

- `gate.sh:44-54`: `key()` keeps the status of `git ls-tree` (`local tree` on its own line) and refuses an empty
  tree; `bin_path` and `fuzz_dir` return 2 with no path; `bin`, `host`, `linux`, `fuzz-build` and `fuzz` exit 2.
  `gate_linux.sh:29-30`: the default OUT fails the script under `set -e`, so no key means no build.
- The key and the `--inputs` list are one list: `gate.sh inputs` prints
  `CMakeLists.txt,cmake/**,contrib/**,src/**,config.h.in,package_config.h.in,harness/cluster/gate.sh,harness/cluster/gate_linux.sh`,
  which is the journal's `B` and host build 51ba62's spec inputs. The tool matches inputs with `fnmatch`
  (campaign `jobs.py:281`), where `**` spans directories, and `ls-tree` of a directory hashes its whole subtree.
- Run in the worktree, no build: `GIT_DIR=/nonexistent gate.sh bin host` gives exit 2 and no path; `gate.sh bin
  linux` gives `linux/1d98b343225e/xapiand`.
- `gate_selftest.py` `buildkey`: it runs the harness's `gate.sh` in an empty repository whose HEAD is each
  commit, with the checkout's objects as alternates, so the key is a commit's tree under that `gate.sh`. It passes
  only when both halves hold.
- The verdict-run commands (journal, "Verdict run (not yet)") against the architecture's section 3:
  - one job per tier, kill9 and SIGSTOP seeds 1-20 at `--budget 73` in 75-minute jobs after the host build;
  - partitions exactly as 430b09 ran them (command, 30 minutes, inputs);
  - power loss seeds 3 and 4 in one job;
  - each declares `$B` plus the harness files it runs. The files each tier runs, from `gate.sh:109-135`,
    `gate_faults.py:69-72`, `:473`, `gate_vm.py:44-49` and `power_loss_check.sh:41-70`, are all declared.
  - They match.
- Residual hand-typed verdicts. Report and journal hold targets, procedures, findings and job ids. The one verdict
  still read by hand is the void rule: a voided tier attempt counts only when no attempt prints a seed `FAIL`.
  That is the architecture's named tool gap (campaign `jobs.py:611-616`), sent to campaign-v3 in the journal.
- Script: none kept; every check above is a read or a pure `gate.sh` call. No probe job.

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| G1 | no | gap | this branch | `harness/cluster/gate_faults.py:242-253`, `:282`, `:286`, `:143-164`, `:421-470` | **Closed.** (Round 2.) The cut side is sampled and judged: an `ok` inside a cut fails the seed, no operation inside a cut is a harness error. | 261231-193607-430b09; selftest `minority` | Done | minority side sampled | |
| G2 | no | defect | main | `state.json` checks `r2-kill9`, `r2-sigstop`; campaign `jobs.py:611` | The full tiers do not fit their 300-minute bounds (kill9 about 361 minutes at the measured mean). Still open, the owner's per the ruling; the architecture's default is option 1, ten `--later` checks per tier of section 3's 20-seed job. | round 2; architecture section 4 | Owner's | check fits its bound | |
| G3 | no | gap | this branch | `cluster.py:316-341` | A restart by SIGTERM under writes (`sigterm` tier) is unbuilt; the final SIGTERM's exits are judged (C2). Stands. | `file:line` | As round 1 | node lifecycle judged | |
| G4 | no | gap | this branch | `harness/power_loss_check.sh:22-37` | Power loss is one node; a whole-cluster power cut is never run. Stands. | `file:line` | Owner's call | | |
| G5 | no | gap | this branch | `gate_faults.py:116-133` | R2 and R3 judge get-by-id only, not search or aggregations after healing. Stands. | `file:line` | As round 1 | | |
| G6 | no | gap | this branch | `gate_faults.py:239` | No metadata change, join, leave or replacement under faults. Stands. | `file:line` | Owner's call | | |
| G7 | no | gap | this branch | | A full disk under writes is untested. Stands. | | Owner's call | | |
| G8 | no | gap | this branch | `src/cluster/tokens.h:94` | Clock skew and jumps are untested (the VMs share the host clock). Stands. | `file:line` | Owner's call | | |
| G9 | no | gap | this branch | `docs/gates/cluster-release.md:219-225`, `:256-257` | F6, a token join never asks multicast. The lead took option (a): quest `token-join-multicast` (Xapiand:e20efcb86, "F6, D247 parity"). The report's text still lags (G12). | state.json | None here | | |
| G10 | no | nit | this branch | `docs/gates/cluster-release.md` "R6", "R7" | A6 and A7 are open, and the report and journal say so. Stands. | | None here | | |
| G11 | no | gap | this branch | `harness/cluster/gate.sh:54` | `consensus_dir` is a gate build path outside `key()`. It is keyed by the consensus pin alone, not by its builder `gate.sh`, and a failing `git rev-parse` gives `fuzz/consensus-`, the fail-open that `key()` had. It carries low consequence today. `consensus-fuzz-build` always rebuilds (no reuse check, `:92-100`), and the run job follows its build. It takes two builds of one pin under different `gate.sh`s, or two checkouts with broken git, interleaved, to run a binary the job is not credited with. | `file:line` | Key it by the pin plus `gate.sh`'s blob, fail when `rev-parse` fails, and add the no-git half to `buildkey` | build path keyed by its builder | |
| G12 | no | nit | this branch | `docs/gates/cluster-release.md:228-231`, `:256-257`; journal "Hunt rows for the lead" | The report lands now, and two sentences claim more than any job shows. F8: "`blob-read-at-catchup` fixes this class" (the rerun at the gated code decides). F6: "a hunt row pending the owner", though `token-join-multicast` exists. | `file:line` | "is meant to fix this class"; name `token-join-multicast` as F6's quest, here and in the journal | report claims only what jobs show | |
| G13 | no | nit | this branch | journal "Verdict run (not yet)" item 7 | Items 1-6 declare `$B`; item 7 (selftest, VM checklist, R9 fuzz smokes) names no commands. The last fuzz smokes' inputs lack `gate_linux.sh` (spec of 261231-165041-370d66), so copying them would not hold "every job that runs a gate-built binary declares the list". `fuzz_dir` is keyed by `key tests`. | job spec | Write item 7's commands: fuzz `$B,tests/**`; the VM checklist as 7e9fe1 with `$B` | build path keyed by its builder | |

Non-blocking notes, for the lead:

- Keying by the whole `gate.sh` means any edit to it, even in a fuzz mode, rekeys every build and voids every
  tier job. That is the right side to fail on. Journal ruling 14's deferred `--out "$JOB_OUT/vm"` should ride
  with a round that reruns everything anyway.
- `key()`'s `printf | git hash-object | cut` has no pipefail. A `hash-object` failure after a good `ls-tree` would
  print an empty key. It is unlikely, and `[ -n "$k" ]` in `bin_path` would close it.
- Item 6's loop turns a seed's harness error (exit 2) into exit 1. It still fails closed, but it names a product
  failure where it should name a harness error.
- The void rule ("counts only when no attempt's log prints a seed `FAIL`") is the last verdict read by hand
  until campaign `jobs.py:611-616` reads voided attempts. The journal has the campaign-v3 case.
- This is a subagent, not a `claude -n` session, so there is no session title.

## Not run

- CI at f0f892816 was still running. Landing waits on it through the tool.
- No probe job and no build. G3 to G8 stay unprobed design gaps. G11 is shown by `file:line`, not run.
