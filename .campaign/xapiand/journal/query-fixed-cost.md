# query-fixed-cost: journal

State: design re-check CHANGES F7 fixed by the lead at e7c4c171e; confirm rerun of idcross queued; then accept and build changes 1-5 (lead)
Quest: .campaign/xapiand/quests/query-fixed-cost.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- T1 r1 (2026-12-24): the stage probe. Stamps (CLOCK_MONOTONIC, a mapped array, `XAPIAND_QFC_STAMPS`) at every stage
  boundary of the reply's path, in S and in X alike, joined with latstamp's per-request start (latclient plus the
  start's ns). S's points: probe branch `probe/query-fixed-cost-stamps` at Xapiand:992171d02 (src/qfc_probe.h,
  search_views.cc, handler.cc) plus `probe/http_lib-S.patch` (http_lib's connection loop); X's: `probe/x-probe.patch`
  over v1.0.0-alpha.11 (Xapiand:cfc2a5b80) and its http_lib. Scripts in `.scratch/xapiand/query-fixed-cost/`:
  `qfc_build.sh` (s, sp, xp), `stamp.sh` (load, four arms s/sp/x/xp in four rotated passes), `stamprun.py`,
  `stampread.py`, `latstamp.c`.
- r1 jobs: builds 261224-193614-609c6b (S at 639b81c20), 261224-193615-fb99ff (XP), 261224-193624-3bf0e1 (SP);
  strict stage probe 261224-193625-6f1c97 -> `.scratch/xapiand/query-fixed-cost/r1/table.md`.
- r1 read: the stage split and the design's first draft written (docs/perf, docs/design).
- r2 (2026-12-24, design revision per D231, review Xapiand:8908f7b79 F1-F6): master merged (Xapiand:78ffdecb2).
  `median.py` (r1 at the p40-p60 band, light 261224-204943-106a59 done); `stamp2.sh` (named arms; sp0 = SP, stamps
  off); `idcross.py`, `mutant.py`, `idproof.sh` (A2's cross-build identity). Strict: F2 s/sp/sp0 C-wiki
  261224-205457-8abc11; F6 agg cells S side 261224-205458-4210d3, X side 261224-205459-7816df. Light: F4 proof
  261224-205404-11cdfa. First submissions 261224-205018-4b5613, -205019-6724ac, -205021-3d2643 failed (exit 1:
  zsh passed the four binaries as one word); resubmitted.
- r2 read: F1 the split at the band (r1 and r2 agree within 1-2 us on fixed-cost rows); F2 the probe is not the
  overhead (r2: sp 6-42 us below s, sp0 between); F6 agg cells 99.5% engine, fixed cost 142-146 us; F4 proof failed
  once on MessagePack `took` (261224-205404-11cdfa), fixed, passed (261224-210820-5b1c3a). Docs rewritten.

## Next

1. Design-lens re-review of docs/design/query-fixed-cost.md (F1-F6 folded in); the lead rules on A3's agg cells.

## Blocked on

- Lead (not this round; A3's step): the C-logs agg cells cannot be moved by fixed cost (10-15 us of 60-80 ms, 0.02%).
  They miss at query-floor-table's strict median by 0.019 and 0.001 inside their rounds' spread and meet in its
  exclusive final and in r2 (0.675, 0.668). Options: (a) A3 reads them over more rounds under exclusive and states
  meets or misses as the spread decides; (b) they move with C-wiki's 0.8x to the engine quests. Recommend (a): S's
  agg engine is already 0.66-0.70x X's on every kept query.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | `docs/design/query-fixed-cost.md` (r2: median split, ranked fixed-cost changes, pass_gates fast path and resolver hit with lifecycle table, shares of each gap) and `docs/perf/query-fixed-cost.md`; strict 261224-193625-6f1c97 (r1), 261224-205457-8abc11 (r2 wiki: s, sp, sp0), 261224-205458-4210d3 and 261224-205459-7816df (r2 C-logs agg); light 261224-204943-106a59 and 261224-210822-d00c1e (median reads); builds 261224-193614-609c6b, 261224-193624-3bf0e1, 261224-193615-fb99ff; probe Xapiand:992171d02 |
| A2 (tool only) | `.scratch/xapiand/query-fixed-cost/idcross.py`, proof light 261224-210820-5b1c3a (A/A 0 differ with self-test, S against SP 0, one-byte mutant 1,042 differ, exit 1); no change exists yet, so A2 itself is open |

## Result

T1 r2: at the median the C-wiki misses are the engine (S/X per query 1.63-2.08); S's server fixed cost is 57-78 us
and changes 1-5 cut 10-15 us: 21-32% of and/count's gap, 15-23% phrase/count, 11-16% and/search, 14-22%
phrase/search, 6-9% phrase/count p99; under 1% and 10-16% of the agg cells' per-round gaps. Docs as A1's row.

T1 r1 (superseded by r2):
T1: fixed cost does not reach the 24-30% cuts. S's server fixed cost is 61-79 us per query; the ranked changes cut
21-30 us (10-15% on and/count and phrase/count). The phrase gap is S's engine stage, 120-128 us against X's 64-66.
S uses twice X's server CPU per request. Docs: docs/design/query-fixed-cost.md, docs/perf/query-fixed-cost.md.
Open: XP's 16-45 us probe overhead over plain X (cause not found); S's extra core by thread.

## Rulings I made

- S's split stands on SP (probe overhead 0.5-2 us, 12-22 on phrase); XP's handoff rows are upper bounds.
- The floor is not used as the query fixed cost: 56 of its 136 us are the not-found throw and error response.
- r2: the split is read over each pass's p40-p60 wall band (means kept beside), not per-stage medians, so the stages
  still add up to the band's wall.
- r2: "S now" in the reachability is query-floor-table's strict median on master (five rounds), not this probe's
  s arm (it moved 206.5 -> 250.5 us on phrase/count between r1 and r2).
- r2: the C-logs agg split ran S's and X's arms as two strict jobs (strict's 10 minutes); it is a split, not A3's
  table.
- r2: the identity tool's mutant is a binary patch of the one `aggregations` literal (re-signed ad hoc), not a
  source build: one response byte changes, nothing else.
- Failed jobs: 261224-205018-4b5613, 261224-205019-6724ac, 261224-205021-3d2643 (argument bug, resubmitted);
  261224-205404-11cdfa (MessagePack took not masked, fixed).
