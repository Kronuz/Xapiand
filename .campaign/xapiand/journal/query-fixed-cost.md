# query-fixed-cost: journal

State: working (design revision per D231; r2 jobs 261224-205457-8abc11 261224-205458-4210d3 261224-205459-7816df 261224-205404-11cdfa)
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

## Next

1. Read r2's jobs into docs/perf and docs/design; State "ready for review (design revision per D231)"; push.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | `docs/design/query-fixed-cost.md` (stages, ranked changes, verdict) and `docs/perf/query-fixed-cost.md` (the split); strict job 261224-193625-6f1c97 at Xapiand:db4e0616d, builds 261224-193614-609c6b, 261224-193624-3bf0e1, 261224-193615-fb99ff; probe commit Xapiand:992171d02 |

## Result

T1: fixed cost does not reach the 24-30% cuts. S's server fixed cost is 61-79 us per query; the ranked changes cut
21-30 us (10-15% on and/count and phrase/count). The phrase gap is S's engine stage, 120-128 us against X's 64-66.
S uses twice X's server CPU per request. Docs: docs/design/query-fixed-cost.md, docs/perf/query-fixed-cost.md.
Open: XP's 16-45 us probe overhead over plain X (cause not found); S's extra core by thread.

## Rulings I made

- S's split stands on SP (probe overhead 0.5-2 us, 12-22 on phrase); XP's handoff rows are upper bounds.
- The floor is not used as the query fixed cost: 56 of its 136 us are the not-found throw and error response.
