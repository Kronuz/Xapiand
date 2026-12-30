# indexing-table: journal

State: ready for review (D226: low risk, A6 [artifact]; raw outputs dropped, harness kept; set at this head)
Quest: .campaign/xapiand/quests/indexing-table.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Session titled by the lead's harness as a subagent (no own session title).
- Arms: after = Xapiand:e5864abe0436 (the landing), before = its first parent Xapiand:1f7e68553 (`--ref base`), X =
  v1.0.0-alpha.11 (macOS speed-floor/build-X; Linux ~/mf/build-X at Xapiand:cfc2a5b80, stamp-checked). Every job runs
  `--commit e5864abe0436`; SF Xapiand:37f4fec42, CH Xapiand:ec4e6d937. Drivers in `.scratch/indexing-table/` (copies of
  indexing-throughput's ab.sh, sx.sh, run.sh, capture.py, sx_summary.py and a6/linux, with the guest dir ~/itab, fresh
  FETCHCONTENT dirs per arm, a resumable build, and the peak per phase plus index bytes added).
- Smoke: macOS 261224-055222-66ed15 (build both arms, ab/aa/sx at 1,000 docs, 2 rounds, both corpora); Linux VM builds
  261224-055227-0cce1c (after) -> 261224-055234-b75961 (before) -> smokes 261224-055241-2daac8 (logs),
  261224-055242-d621d8 (wiki; queued without a chain to logs' smoke: if it meets the VM in use it fails, harmless).
- macOS smoke 261224-055222-66ed15 passed (186 s; both arms Mach-O x86_64, every mode and corpus summarized).
  Linux after build 261224-055227-0cce1c passed (291 s, 1.0.0-alpha.10, fresh ~/itab/deps-S).

- All rows ended exit 0; table, gap analysis and A/A reading written; gap probe 261224-104437-a6a11b passed (336 s).

## Next

1. Lead: review the final table and the gap analysis in docs/perf/indexing-restructure.md ("indexing-throughput: the
   final table (A6)"). Open, unverified, each with its settling check written there: T2 as the step whose
   per-document hop the VM amplifies (T2's one_ready probe on the VM with context switches and IPIs per arm), what
   C-wiki's 23% larger index at the settle point holds (segments against the group log, `du` in both arms), and how
   much of Linux's gain a bare-metal Linux keeps (no host available).

- msg (lead, the macOS rows): done; the six refused rows (prefix 261224-0657: 10eeff, e3f2f2, 0dea97, d324f9, 7af79f,
  9df90a, exit 125) were rerun in slot xapiand-indexing-table-mac after build 261224-073539-1a8a63 and those reruns
  are the table's macOS rows.
- Lead's resume brief (Linux rounds 4 and 5 refused, slot moved, exit 125: 261224-065748-26b8aa, -065751-8c2b12,
  -065753-36ebd7, -065756-f085cd): the table cites the reruns 261224-081443-c12fc5 (logs r4), -081443-ea2c8a (wiki
  r4), -081444-a09356 (logs r5), -081444-c7c13f (wiki r5) in their place.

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
| A6 | `docs/perf/indexing-restructure.md`: "indexing-throughput: the final table (A6)" |

Other jobs examined: smokes 261224-055222-66ed15 (macOS), 261224-055241-2daac8 and 261224-055242-d621d8 (Linux),
passed; refused before measuring (exit 125, the slot in use or moved, superseded by the reruns above): macOS
261224-065711-10eeff, -065713-e3f2f2, -065716-0dea97, -065718-d324f9, -065721-7af79f, -065723-9df90a; Linux
261224-065748-26b8aa, -065751-8c2b12, -065753-36ebd7, -065756-f085cd.
A6 measurement jobs (the table cites them; D226 tags A6 [artifact]): [artifact] `docs/perf/indexing-restructure.md`, "indexing-throughput: the final table (A6)", at the quest head. macOS (build 261224-073539-1a8a63): C-logs A/B 261224-073553-f1045b, A/A 261224-073556-d63348, S/X 261224-073559-321659; C-wiki A/B 261224-073602-e09cd8, A/A 261224-073605-571913, S/X 261224-073608-1a8651. Linux VM (builds 261224-055227-0cce1c, 261224-055234-b75961): C-logs r1-r5 261224-065734-115f23, 261224-065738-870e7f, 261224-065743-b4f718, 261224-081443-c12fc5, 261224-081444-a09356; C-wiki r1-r5 261224-065736-a5f449, 261224-065741-1fab3c, 261224-065746-dd275a, 261224-081443-ea2c8a, 261224-081444-c7c13f. Gap probe 261224-104437-a6a11b (dry run 261224-104434-d2fa66). All exit 0.

## Result

docs/perf/indexing-restructure.md, "indexing-throughput: the final table (A6)". Docs/s, after against before and X:
macOS C-logs 28,384 (2.23× faster than before, 3.51× faster than X, A/A 0.993); macOS C-wiki 10,849 (1.60×, 4.61×,
A/A 0.985); Linux VM C-logs 18,827 (9.42×, 5.81×, A/A 0.996); Linux VM C-wiki 8,082 (4.46×, 5.38×, A/A 0.956, per
round 0.800-1.117). The 2× X bar holds everywhere; no loss in docs/s or CPU anywhere. Losses against before: peak
memory +26%/+15% (macOS), +32%/+17% anonymous (Linux), S7's ruled transient; C-wiki index bytes at settle +23% on
both platforms (cause unverified). Linux's larger gain is before's slowness in the VM (6.4× and 3.7× slower than on
macOS, after only 1.5× and 1.3×), mostly kernel time, per document not per RESTORE (probe a6a11b); T2's per-write
hop by elimination, unverified directly. Drivers and rows committed under .scratch/indexing-table/.

## Rulings I made

- Peak memory per phase: the footprint (macOS, capture.py at 100 Hz) or the cgroup's memory.current (Linux, 20 Hz)
  split at the harness's phase times: start, load (create and send), after (commit, settle, stop); index bytes are the
  harness's disk_bytes after settle. The load runs no query phase (`--runs 0`), as speed-floor's rows did.
- macOS rows run in their own slot xapiand-indexing-table-mac; VM jobs in the quest's slot (they build in the guest).
- Jobs at `--commit e5864abe0436`, the landing itself: the quest head's src, CMakeLists.txt and cmake equal it.
- Gap probe: one job, before arm only, RESTORE batch size varied (4,000/1,000/4,000) on the VM's existing build, to
  split per-request (S7's checkpoint) from per-document cost without a new build; dry run first.
- Linux peak reported as the anonymous maximum, `memory.peak` (with page cache) beside it: macOS's footprint has no
  page cache, so only the anonymous one compares.
