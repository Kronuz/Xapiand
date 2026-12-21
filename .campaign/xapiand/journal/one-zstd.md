# one-zstd: journal

State: blocked on lead: strata faf9d1ba does not build against src/cluster/membership_root.cc (leave rows); head holds the rest
Quest: .campaign/xapiand/quests/one-zstd.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-17 prerequisite check, at Xapiand:f3bc39df9 (branch base master dbe31b459):
  - Xapiand's CMakeLists.txt:453 declares compressors itself at compressors:53a5d46, before strata, so
    that pin governs the build (FetchContent: first declaration wins).
  - Xapiand's strata pin (CMakeLists.txt:764) is strata:85c64fb; it pins compressors:5c54128. strata's
    origin/main tip (strata:898efbf2) still pins compressors:5c54128.
  - compressors:5c54128 and compressors:53a5d46 both precede the pins: neither has 60161fd (honor pins),
    6adb7f5 (zstd 1.6.0 / LZ4 1.11.1), edf675b (startup version check) nor 4de3c20 (install nothing).
    compressors origin/main tip is 4de3c20.
  - Prerequisite fails; no code changed. Stopped per the assignment.

## Next

1. Lead rules on Blocked on (strata faf9d1ba does not build against src/cluster/membership_root.cc).
2. Then: commit the pin commit, push, `campaign verify one-zstd --for A2`, job for A1
   (`harness/one_zstd_check.sh`: otool -L/ldd, versions 1.6.0 and 1.11.1, install tree holds no zstd or lz4).
   A4 needs only the journal row (contrib/homebrew/xapiand.rb has no depends_on "zstd"). A3's bottles.yml
   dispatch is the lead's.

## Blocked on

Lead: moving strata to faf9d1ba breaks Xapiand's build, a source change outside this quest.
Probe at the working tree (pins: compressors 4de3c20, strata faf9d1ba, consensus f6bc278 as before;
system zstd find and lz4 v1.8.1 dropped), `ninja -k 0` over xapiand: two errors, both in
src/cluster/membership_root.cc, everything else compiles:
- :724 `sp::create_namespace(v, path, shards, rf)` now needs a `command_bound` (the root group's
  consensus command_bytes);
- :740 `sp::delete_namespace(v, path)` now needs `drop_memberships at_drop` (each shard group's membership
  at its drop) and a `command_bound`: strata's leave rows (strata:5429984e, strata-leave-rows landed
  2026-12-08), which the cluster quest adopts in Xapiand (cluster.md "the leave-row steps wait for
  strata-leave-rows' pin"; Xapiand's docs/design/shard-group-host/reconcile.md). Not a mechanical edit: a
  correct at_drop needs the membership read before the drop.
Step 3 (consensus 008482d) also breaks: its headers need a newer journal than Xapiand's pin a2f10bf
(`kronuz::journal::Unsupported`, `Format`, `judge`; journal is declared at CMakeLists.txt:766, completion
and reactor pins would move with it). Dropped from the commit as assigned; the cert-renewal quest must move
journal (and completion, reactor: pins_check A3 lists them) with it.
Options:
1. The cluster quest adopts the leave rows at the strata pin move; this quest takes the pin commit after it
   (or the cluster quest's pin commit carries compressors 4de3c20 and the zstd/lz4 drops from this branch).
   Recommended: the leave-row call sites are its design (reconcile.md), and a stub here would be wrong data.
2. This quest stays on strata 85c64fb: Xapiand moves :453 to 4de3c20 and sets COMPRESSORS_ZSTD_PINNED and
   COMPRESSORS_LZ4_PINNED itself (strata faf9d1ba sets them in its CMakeLists.txt). It builds without the
   leave rows, but strata 85c64fb's segment version (before strata:30d373e5's 0x8000000E bump) would write
   zstd 1.6.0 / LZ4 1.11.1 bytes under the old version: a format claim for the lead, not for me.
3. The lead cherry-picks strata:65388cb7 and 30d373e5 onto strata 85c64fb (a strata commit), and Xapiand
   pins that.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
