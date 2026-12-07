# xapiand: release map

The release candidate (RC) is the first Xapian-free release: renamed, MIT, and clustered. There is no
single-node release: `release` lands after `cluster-gate` (D117, owner 2026-11-18; D91). The RC carries
every planned or agreed feature; nothing agreed is dropped or found missing at release (D187). The lead
keeps this map. State is as of 2026-12-01 (`campaign status`, `state.json`, `hunt.md`, PLAN.md D1-D187).
Detent keeps the same shape in `~/code/Kronuz/Detent/.campaign/detent/RELEASE_MAP.md` (not written yet).

## IN: what goes into the RC, by exit

### X1. Xapiand runs as a cluster (`cluster`, Phase 7b at release scope)

- Shards live as replication groups on `rf` nodes; `number_of_replicas` works again (D91, D113 Q3). Active.
- Any node takes any write, forwarding at most once to the group leader; 503 with `Retry-After` without
  quorum (D54, D106). Active; the write-path wiring waits on a file-set ruling (cluster journal B4, B30).
- Search from any node fans out with exact statistics and merged aggregations; index patterns come
  from the root's records, the directory walk is gone (D91, D22). Active; task `search` merged.
- Node-to-node shard RPC over consensus's request lane, streamed bodies (cluster A5). Active.
- Zero key configuration: plain `xapiand` founds a cluster; `token create` invites; `--token` joins and
  never founds; each founding is a new cluster (D150, D151, D157, D158). Active. Carrying a solo node's
  indexes into a cluster has no strata quest yet (cluster B13). Gap.
- Multicast finds seeds only; joining is always TLS with node certificates (D141, D149, D159). Active.
- A copied or stale disk never joins as a second copy of a node (D154, M7). Blocked: Detent's
  `consensus-links-boot-tiebreak` (our B29) is planned, not built.
- `node leave`, `node remove`, `cluster health`, `index salvage`, `cluster salvage` (D154, D158). Active.
- `ack=quorum` by default, `ack=none` for bulk loads; `?commit` means `ack=quorum&refresh=true`; one shard
  by default; read-your-writes from the leader (D113 Q1-Q2, D142). Active (inferred: built under A2/A6).
- An index moves between nodes by replication, and by DUMP/RESTORE; a copied directory is refused (D181).
  Partly landed (refusal, journal-replaces-wal); moves by replication come with B4's repair (inferred).
- One node with data grows into a cluster and shrinks back, stored blobs included (cluster A6). Active.
- Docs, `upgrade.md` and changelog describe the cluster; today three pages still say "single node"
  (`site/.../architecture.md:218-222`, `contributing.md:22-26`, `upgrade.md:9`). Active (cluster A6).

### X2. The cluster gate passes (`cluster-gate`)

- Rows R1-R10 on 3 and 5 processes and 3 to 5 local VMs: parity, no acknowledged loss, no split brain,
  simulation, failover, migration, journal cost, beating the Xapian-era cluster, every gate, scale
  statement (cluster-gate A1-A10; D113 Q4). Planned; runs once `cluster` lands.
- The stale-journal fix is in the release (D182, D183). Landed in strata (`strata-journal-behind`
  strata:a16bd14fa, `strata-applied-term`, `consensus-recover-gate`); master's strata pin (7a4284c4) lacks
  it, the cluster branch's pin has it.
- R8 needs the final Xapian-only release's binary (`xapiand-final-release`). Blocked: the owner's tag.
- Track C is recorded closed (D123, D125, D164). Blocked: the owner's `--no-ci` call (`track-c`).

### X3. Phase 7c's gate holds on master (T1-T13, D90)

- Its misses are fixed by Phase 8 quests (D90): light-share, wide-search-loop, lua-memory-bound,
  platform-rows, cheap-reopen, pool-from-memory all landed.
- T4, the 1 ms reactor stall bound: still a miss; light-share fixes T5 and T10, not T4 (light-share A1,
  D134). No quest. Gap and an owner question (D39 puts it before the release; `phase6` is parked after).
- T13 coverage of `src/database` (coverage-areas landed the rest). Blocked until `cluster` lands
  (`coverage-database-t13`, D127).
- FreeBSD rows: a stated miss at 7c (D86); arm64 and FreeBSD run as deferred checks that must be green
  before a milestone closes (D166).

### X4. What users get back is right (D39, D40)

- Phases 3-5's rows that a later release cannot undo (`release-rows`). Landed prospect:a938de6ce.
- `?nearest`, `?fuzzy` and document terms back as more-like-this (D40). Landed Xapiand:1e00bc4b7; a
  1-document index expands to nothing (hunt.md:610). Open, small.
- The clean-room number encoding, exact ids, American spelling (D44, D86-D88). Landed (sortable-encoding,
  exact-id-keys).
- One id per document and bucket routing (D84, D85). Landed (one-id).
- Strict values everywhere (D92, D94). Landed (strict-values); multi-index searches over differently
  typed fields answer 400 until checked per index (D93, hunt.md:161). Open.
- Stemmer names, stopword lists compiled in and fingerprinted (D69, D118, D137). Landed.
- Geo edge points, date operators, aggregation type rules, NaN range bounds (D129, D130, D167). Landed.
- RESTORE never answers 200 when it dropped data (D162). Landed (restore-stream).
- A delete never deletes nested indexes; a read never creates one (D173, D185). Landed (index-delete).
- `_cjk_words` and wildcards inside phrases (D43, D40). `cjk-words` landed; the prospect half of phrase
  expansion landed, its Xapiand half (query strings, `_synonym`) has no quest. See OUT.
- Half-closed HTTP clients get their answer (D126). Not in the RC: Xapiand pins http:eb08b59, which
  lacks http:ec273dd (quick fix Q5, `http-pin-halfclose` dropped as done). Gap.

### X5. The formats are frozen or kept open on purpose (`format-freeze`, D30)

- The freeze-readiness review of every format the release writes, every decoder fuzzed one CPU-hour,
  the owner's freeze per format (format-freeze A1-A3). Blocked until `cluster` lands (lead default hold).
- Journal binding and the record formats it waits for (D184): `strata-applied-term`,
  `rocksdb-parity` (strata:732c8a052) and `detent:consensus-quiescence` all landed.
- The clean-close journal table record (D186) changes a format, and `format-freeze` does not wait on
  it. Gap (inferred from D186).

### X6. Phase 8's build gate (strata `docs/PLAN.md` Phase 8; D18, D166)

- No Xapian anywhere; GPL code replaced (x1-delete-xapian, sortable-encoding). Landed.
- License audit clean, MIT source and binary (license-closure). Landed; rerun at the release commit
  (release A6).
- Every suite and CI green on every platform; master's arm64 run is red on three flakes (`arm64-flakes`).
  Blocked on `clean-close`.
- A clean shard close writes nothing, so a node stops within its 35 s bound (D186, `clean-close`).
  Blocked on Detent's `journal-clean-close` (active) and `consensus-lazy-noop-close` (planned).
- `--full-flush-ordering` and the barrier warning (D10, D16, D177). Landed (`site/.../options.md`).
- The open-index pool sized from RAM (D89). Landed (`options.md:281`).
- Every library pinned at the head the others pin, no overrides (D18). 23 stale pins inside libraries
  (hunt.md:33) and the strata pin wave (hunt.md:594, 599) have no quest. Gap (inferred).

### X7. The closing benchmark is run once and published (D1, D12, D23)

- Xapiand on strata against the final Xapian-only release, Elasticsearch and Quickwit, and strata
  against Xapian 2.1.0 (`closing-benchmark`). Blocked: the owner names the host (open question 4).
- The final Xapian-only release, v1.0.0-alpha.11, its backports and CI green (D34,
  `xapiand-final-release`). Blocked: the owner approves the tag at Xapiand:cfc2a5b80.

### X8. The release itself (`release`; strata `docs/PLAN.md` Phase 8)

- The new name everywhere, the old one redirecting, HTTP routes unchanged (release A1-A4). Blocked: the
  owner picks the name (open question 1).
- Changelog cut, tag, Homebrew bottles, RPMs, docs site published, CI green on the tag (release A5,
  A8). Bottles name a retired macos-14 runner and a deprecated tap-trust flag (hunt.md:362, 363). Open.
- The server shape the owner chose for Prism, Detent and Xapiand alike: `--max-clients` replaces
  `--tls-max-connections`, idle timeout, `--shutdown-timeout-ms`, QUIT and `FLUSH?clients` semantics,
  the three-signal stop (D71-D77, D132, D133). Prism and Detent adopt; Xapiand has no quest (hunt.md:202).
  Gap.
- Portable Linux RPMs on the static-OpenSSL recipe (D160). No quest; `release.yml` builds RPMs on
  rockylinux:9. Gap (inferred).
- The docs site's final pass inside the release (D45). No release criterion names it. Gap.
- The owner's review of the behavior-changes audit's agent-decided changes (#4, #14, #25, #29b, #43;
  `docs/status/behavior-changes-audit.md:28-55`). Pending owner (reserved decision).

### Platform audit fixes (D187; `.scratch/xapiand/platform-audit/`, verified by the lead)

- The delete intent syncs with a raw `fsync` (no device flush on macOS) and its reader has no
  checksum (`index_delete.cc:296`). `delete-intent-sync`, active. Exits X1, X8.
- A second node on the same port binds silently on Linux: `SO_REUSEPORT` and an unused
  `http_tries` (`manager.cc:921`). Cluster B31 (msg-9), active. Exits X1, X2.
- `system` reports current RAM as 0 on Linux, and total RAM ignores cgroup limits and `mem_unit`;
  the open-index pool is sized from it (D89). `system-memory-linux`, active. Exit X6.
- The HTTP half-close fix (`http:ec273dd`) is pinned in cluster's next pin move (msg-8). Exit X4.

## OUT: discussed or planned, not on a path to the RC

Recommendation per row: bring in, keep out, or ask.

### Agreed, no quest

- Hybrid AI retrieval steps 1-4 (D128, D144, D155): go, sequenced after the cluster gate; no quest and no
  RC exit. Ask: inside the RC or after it.
- Phrase wildcards and `_synonym` over expanded words in Xapiand (D40, replan F8 C3): the prospect half
  landed; the Xapiand half has no quest. Bring in (small, one repository).
- Result highlighting (#21) and n-gram index and search (#14): quests "after the document gate" (D48);
  the gate landed 2026-11-20, no quests. Ask.
- Resharding by moving buckets (D85): its own quest after 7c; cluster-release section 4 places it after
  the release. Keep out.
- The many-index harness, marked high priority (D51; hunt.md:45, 206). Ask (cluster-gate R10 covers part).
- Pipelined replication, strata's half: `strata::group` sets `Flow{4, 4 MiB, 256 KiB}` (D161,
  hunt.md:374). Consensus's half landed. Ask (it may move R8's ingest row).
- A process-wide switch that relaxes every sync for tests and benchmarks (D119, hunt.md:204). Bring in
  (small library quest).
- Catalog speedups: fstatat sizes, the 16-partition cap, a closed index's log state kept in the catalog
  (D135, hunt.md:208). Keep out (speed follows the release, D39).
- A cancellable `quorum` write wait (D156). Keep out.
- API tokens; membership routes stay on a 0600 Unix socket until then (D154, D157, D159). Keep out.
- A clean-detach marker for offline index copies (D181; hunt.md:592). Keep out (owner: later).
- Placing a moved index on a chosen node (D184). Keep out (follow-up after `cluster`).
- One `.hh` extension across the Kronuz space (D64, hunt.md:90). Keep out (maintenance).
- faultlab steps 9-10, storage and io (D160, hunt.md:205). Keep out.
- `strata` unversioned upsert (D148 Q4, rocksdb-parity task 11): not found in strata `include/`.
  Ask the lead to confirm against rocksdb-parity's gate table (unverified).

### Planned or blocked quests with no RC exit

- `drop-open-verify`: 22-31% off an eager index open; waits for `cluster` to free `CMakeLists.txt`.
  Bring in.
- `split-xapiand-core`: moves only (owner 2026-11-21). Ask: after `cluster`, before the tag, or after.
- `phase4-gate`, `phase5`, `phase6` (D39, D121), `track-d` (D35, D91), `recovery-tooling` (D28),
  `library-issues` (owner 2026-11-02), `architecture-book` (owner 2026-10-27). Keep out, as ruled.
  Exception: T4 sits in `phase6`; see X3.
- Scale gates at 30 and 300 nodes, beating Elasticsearch at scale, T6 fsyncs at 1,000 groups (D35, D91,
  D125). Keep out (no hardware).
- After-release durability modes: `replicated`, `memory` ack, `all`/`session`/`bounded`, scrubber, SWIM,
  placement groups, fan-out trees, object storage, rolling upgrades (D113 Q2; `docs/design/
  cluster-release.md` section 4). Keep out.
- `stored` blobs in strata, Q4 (PLAN non-goals, open question 6). Keep out.

### Dropped or superseded quests

All 34 have a home or a ruling (see "Dropped quests"). One did not happen: `http-pin-halfclose` (quick
fix Q5); see X4. Bring in.

### Doc promises with no quest

- `_fuzzy`'s `_fuzziness`, `_max_expansions`, `_prefix_length` are "planned"
  (`site/.../text-queries/fuzzy.md:79-90`). Elasticsearch serves them and `automata` fits (D40's rule).
  Bring in.
- Aggregations marked unimplemented: date histogram, date range, geo distance, geo trixels, missing, IP
  range and geo IP buckets; geo bounds, geo centroid, percentiles, percentile ranks and scripted
  metrics; deep ordering, include/exclude filtering, collect mode, missing value, `_meta` and scripted
  value sources (`site/.../aggregations.md:96,122`; `bucket.md:27-37,244,422,434,449`;
  `metrics.md:37-43`). Ask: name the ones that return (D40), drop the rest from the docs (D7).
- `OPEN` and `CLOSE` answer 501 (`close-api.md:5`). Ask: serve or remove (D7, remove-not-refuse).
- An empty `_stopwords` set is "unimplemented" (`stop-words.md:110-116`). Keep out; drop the hint.

### Parked review follow-ups (hunt.md)

`campaign status` counts 46 open; the table holds 138 rows whose status starts with "open" plus
dated notes. Rows go stale (hunt.md:3-7); the ones below were read, not re-checked at master.

- User-visible defects. Bring in: a racing PUT answers 500, not 409 (:54); a numeric `_id` search
  converts instead of refusing (:142); a path id still goes through `Cast::cast`, `PUT /idx/1.5` (:157,
  :158, D94); strict-values C5/C6 and strict-text nits (:165, :166, :173); a repeated nested key in
  RESTORE answers 500 (:176); negative text wraps to a huge unsigned value (:182); a truncated dump
  exits 0 (:376); `_n._0`, `_scale_weight`, boolean sort keys (:194); a geo ring cover leaks into its
  hole (:198); the readable `_schema` shows internal keys (:217); `_lua` value message and non-point
  exact geo queries (:237); `?spelling`, `?synonyms`, `?icase` and bucket `_missing` parsed and ignored
  (:58, D7); stopword gaps (:218, :219, :222, :223); a failed or cancelled DELETE completes at the next
  start (:621, :626); an `ack=none` write missed by a following update (:542).
- Durability on the cluster path. Bring in before cluster-gate R2/R3 (inferred): strata `install()`
  into a logged index takes the source's UUID, and a crash before the next commit fails reopen (:494);
  a damaged replica has no path back (:500, :508); leadership churns when every replica is damaged
  (:476); journal forgets rule-5 damage after a power cut between epoch open and table commit (:397).
- Owner calls. Ask: an empty restore creates no index (:40); a single value's variance is NaN (:101);
  `--uuid-partition` cannot open UUID-named indexes (:232); `-0` (:236); journal `bounded` made loud by
  construction (:398); COMMIT after `commit_blocking` (:585); serve documents beside a damaged blob
  volume (:587); per-search time limit, issue #18 (:36); accent folding (:38); task-lifecycle R3/N4
  (:216); `raise_open_files` (:228); logger fork child (:229); tools CI `fnsizes` (:401).
- Flakes that keep a release platform red. Bring in through `arm64-flakes` and X6: :63, :84, :174,
  :175, :407, :495, :619.
- Speed and memory (Track P P3-P21 :239-:247; catalog, cold tier, warm heap :76, :83, :86, :87, :383,
  :396; msgpack :160; journal flushes :535, :541). Keep out (D39: speed follows the release).
- Docs nits, tooling and test hygiene. Keep out.

### Platform audit: measurements and asks (D187)

- Every deciding number comes from the i9 Mac or its VMs; there is no bare-metal Linux and almost
  no arm64 data (all three audits). Ask: a Linux and an arm64 host for the closing measurements
  (the closing-benchmark host question; no AWS). Blocks X7's published numbers.
- No Linux device crash evidence: the power-cut tests model macOS ordering only. Bring in: a
  `dm-log-writes` replay in the local Linux VM over commit, rollover and install (strata). Its
  files (`test/**`) are held by `format-freeze` and `recovery-tooling`. Exits X1, X2.
- The sync-grouping wait is tuned to a 21 ms flush; D6's Linux floor never ran. Measure first. X7.
- TSan and the memory-ordering litmus run on x86_64 only. Ask (a CI change): an arm64 TSan job.
  Recommendation: yes. Exit X6.
- No Xapiand CI job tests macOS, though Homebrew bottles ship it. Ask (a CI change): a macOS
  ctest job on master pushes. Recommendation: yes. Exit X8.
- FreeBSD likely accepts on one reactor (plain `SO_REUSEPORT`, not `_LB`, in reactor). Measure
  with one FreeBSD dispatch, then fix in reactor (Detent's library). Exit X8.
- Geo trixel ids may differ between x86_64 and arm64 (fused math in `cartesian.cc:339-346`).
  Measure first (the lat/lon grid test on both); a quest if ids differ. Exit X4.
- Linux `vm.max_map_count` at many indexes never run at scale. Measure first in the Linux VM. X3.
- Small fixes, to the hunt list: traceback's `name` race, datetime `isdigit(char)`, warning and
  doc drift (`xapiand-on-strata.md:353`, `reader-views.md:72`). Bring in.

## RC exits

| Exit | Passes when | Source | Quest(s) | State |
|---|---|---|---|---|
| X1 | `cluster` lands: A1-A14 with evidence, the security review, CI | D91, D117, D113 | `cluster` | active, 0 of 14 criteria with evidence at Xapiand:7efa39510 |
| X2 | `docs/gates/cluster-release.md` holds R1-R10 and A13, reviewed (system lens) | D113 Q4, D182, strata `docs/PLAN.md` Phase 7 | `cluster-gate` | planned |
| X3 | Phase 7c's T1-T13 met on master, misses fixed (D90) | PLAN Goals; D39; D90 | `x7-gate` (landed), `coverage-database-t13` | T4 open, no quest; T13 blocked |
| X4 | D39's and D40's user-facing rows hold at the release pins | D39, D40 | `release-rows`, `more-like-this` (landed) | landed, open follow-ups |
| X5 | Freeze-readiness review and the owner's freeze per format | D30, D39, D91, D184 | `format-freeze` | blocked until `cluster` |
| X6 | Clean build without Xapian, every suite and CI green on every platform, license audit | strata `docs/PLAN.md` Phase 8; D18, D166 | `arm64-flakes`, `clean-close` | blocked |
| X7 | The closing benchmark run once and published, losses as losses | D1, D12, D23, D34 | `closing-benchmark`, `xapiand-final-release` | blocked on owner |
| X8 | Name, rename, changelog, tag, bottles, RPMs, docs site | strata `docs/PLAN.md` Phase 8; PLAN open question 1 | `release` | blocked on owner |

`release` waits on `x7-gate`, `sortable-encoding`, `license-closure`, `closing-benchmark`,
`docs-upgrade-page`, `direct-pins`, `postings-fuzz-memory`, `release-rows`, `format-freeze`,
`more-like-this` and `cluster-gate` (state.json); eight have landed.

## Feature table

| Feature | Source | Exit | Quest(s) | State |
|---|---|---|---|---|
| Shards as groups on `rf` nodes, `number_of_replicas` | D91, D113 Q3 | X1 | `cluster` A1, A6 | active |
| Write routing, one forward, 503 `Retry-After` | D54, D106 | X1 | `cluster` A2 | active; blocked: wiring (journal B4, B30) |
| Fan-out search, exact stats, merged aggs, root patterns | D91, D22 | X1 | `cluster` A3 | active |
| Shard RPC, streamed bodies, version range | cluster-release D9 | X1 | `cluster` A5 | active |
| Seeds, TLS, pins, multicast seeds | D141, D149, D159 | X1 | `cluster` A4 | active |
| Zero key configuration, tokens | D150, D157, D158 | X1 | `cluster` A7, A8 | active |
| `--token` join; solo node carries its indexes | D157, M3 | X1 | `cluster` A9 | active; last clause blocked: strata re-founding, no quest (B13) |
| Founder not special | D151 | X1 | `cluster` A10 | active |
| Admission, copied-disk protection | D154, D159 | X1 | `cluster` A11 | blocked: `detent:consensus-links-boot-tiebreak` (B29) |
| `node leave` / `node remove` | D154, D158 | X1 | `cluster` A12 | active, in parts (B20-B23) |
| `cluster health`, salvage | D158 | X1 | `cluster` A13 | active, no evidence |
| Join caps under load | M4 | X1 | `cluster` A14 | active |
| `ack` default, `?commit`, one shard, RYW at leader | D113 Q1-Q2, D142 | X1 | `cluster` A2, A6 (inferred) | active |
| Index moves by replication; copies refused | D181 | X1 | `journal-replaces-wal` (landed), `cluster` B4 (inferred) | partly landed |
| Grow one node into a cluster and back | cluster A6 | X1 | `cluster` A6 | active |
| Cluster docs, `upgrade.md`, changelog | cluster A6; D47 | X1 | `cluster` A6 | active |
| Cluster gate R1-R10 | D113 Q4; cluster-gate | X2 | `cluster-gate` A1-A10, A12 | planned |
| Stale-journal fix in the release | D182, D183 | X2 | `strata-journal-behind`, `strata-applied-term`, `consensus-recover-gate` (landed); `cluster-gate` A13 | landed; pinned on the cluster branch only |
| Track C closed | D123, D125, D164 | X2 (inferred) | `track-c` | blocked: owner `--no-ci` |
| X arm for R8 and X7 | D34 | X2, X7 | `xapiand-final-release` | blocked: owner tag (A6) |
| T4 reactor stall at most 1 ms | D39, D90, D134 | X3 | none | gap |
| T5, T10 light latency | D90, D134 | X3 | `light-share` (landed Xapiand:1895749a1) | landed (gate rerun not recorded, inferred) |
| T13 database coverage | D90 | X3 | `coverage-database-t13` | blocked until `cluster` |
| SR3, S1, S2, A16 | D89, D90 | X3 | `wide-search-loop`, `lua-memory-bound`, `cheap-reopen`, pool-from-memory (Q7) | landed |
| C5 FreeBSD rows | D86, D166 | X3 | `platform-rows` (landed) | stated miss, deferred check |
| Release rows of Phases 3-5 | D39 | X4 | `release-rows` | landed |
| More-like-this | D40 | X4 | `more-like-this` | landed; 1-doc bug open (hunt.md:610) |
| Number encoding, exact ids, spelling | D44, D86-D88 | X4 | `sortable-encoding`, `exact-id-keys` | landed |
| One id, bucket routing | D84, D85 | X4 | `one-id` | landed |
| Strict values | D92-D94 | X4 | `strict-values`, `strict-text` | landed; D93 (:161) and D94 (:157, :158) open |
| Stemmers, stopwords | D69, D97, D118, D137 | X4 | `stemmer-names`, `stopword-lists` | landed |
| Geo, dates, aggregation rules | D50, D129, D130, D167 | X4 | `htm-edge-points`, `geo-correctness`, `dsl-date-operators`, `empty-aggregation`, `nan-range-bound` | landed |
| RESTORE errors, integer inference | D66, D162 | X4 | `restore-stream`, `restore-mixed-sign-integers` | landed |
| Lua rules | D145 | X4 | Xapiand:2c406ec53 and lua quests | landed |
| Index delete, reads never create | D173, D185 | X4 | `index-delete` | landed; N5/N6/C3/C4 open (:621, :626) |
| `_cjk_words` | D40, D43 | X4 | `cjk-segmenter`, `cjk-words` | landed |
| Phrase wildcards, `_synonym` over them | D40, replan F8 | none | `phrase-expansion` (prospect half) | Xapiand half: not a quest |
| Half-closed clients answered | D126 | X4 (inferred) | `http-halfclose` (http) | gap: Xapiand's http pin lacks it |
| Freeze-readiness review | D30, D39 | X5 | `format-freeze` | blocked until `cluster` |
| Journal binding formats | D183, D184 | X5 | `strata-applied-term`, `rocksdb-parity` | landed |
| Closed-group bytes | replan section 4 | X5 | `detent:consensus-quiescence` | landed |
| Clean-close table record | D186 | X5, X6 | `clean-close` | blocked: Detent; not in `format-freeze`'s after list |
| No Xapian, GPL replaced | strata Phase 8 | X6 | `x1-delete-xapian`, `sortable-encoding` | landed |
| License audit, MIT release | D97-D101 | X6 | `license-audit`, `license-closure` | landed; rerun at release (release A6) |
| CI green on every platform | D166 | X6 | `arm64-flakes` | blocked on `clean-close` |
| Bounded graceful stop | D186 | X6 | `clean-close` | blocked: `detent:journal-clean-close`, `detent:consensus-lazy-noop-close` |
| Barrier warning, `--full-flush-ordering` | D10, D16, D177 | X6 | quick fix Q6, `journal-sync-mode` | landed |
| Pool sized from memory | D89 | X6 | quick fix Q7 | landed |
| Library pins at one head | D18, D187 | X6 | `direct-pins` (landed) | 23 stale pins and the strata pin wave: no quest |
| Closing benchmark | D1, D12, D23 | X7 | `closing-benchmark` | blocked: host (open question 4), tag |
| Product name and rename | strata Phase 8; open question 1 | X8 | `release` A1-A4 | blocked: owner |
| Changelog, tag, bottles, docs site | strata Phase 8 | X8 | `release` A5, A8 | blocked; bottles fixes open (:362, :363) |
| Server composition in Xapiand | D71-D77, D132, D133 | X8 (inferred) | none | gap |
| Portable RPMs | D160 | X8 (inferred) | none | gap |
| Docs site final pass | D45, D47 | X8 | none in `release` | gap |
| Hybrid retrieval steps 1-4 | D128, D144, D155 | none | none | not a quest |

## Gaps

Agreed features with no quest:

1. Xapiand's server composition (D71-D77, D132, D133; hunt.md:202). Prism and Detent adopted; Xapiand
   still serves `--tls-max-connections` (`src/opts.cc:193`) and has no `--shutdown-timeout-ms`.
2. strata re-founds a group from its checkpoint as a lone voter of another cluster (cluster B13, M3;
   D154, D157). Blocks `cluster` A9's last clause, so X1.
3. T4, the reactor stall bound (D39, D90, D134). Its fix lives in parked `phase6`. Blocks X3.
4. The http pin with half-close (D126; quick fix Q5 never done). Xapiand pins http:eb08b59, without
   http:ec273dd or `http-limits`.
5. `format-freeze` after `clean-close`: D186 changes the journal table record (inferred).
6. The pin wave: 23 stale in-library pins (hunt.md:33), strata's wave (hunt.md:594, 599) (inferred,
   D18).
7. Portable RPMs (D160) and the docs site's final pass (D45): no criterion in `release`.
8. The Xapiand half of phrase expansion (D40, replan F8 C3).
9. Hybrid steps 1-4 (D128, D144, D155); highlighting and n-grams (D48); many-index harness (D51);
   strata's Flow half (D161); the relax-sync switch (D119).

Quests with no RC exit: `drop-open-verify`, `split-xapiand-core`, `phase4-gate`, `phase5`, `phase6`,
`track-d`, `recovery-tooling`, `library-issues`, `architecture-book`. The last seven follow the
release by ruling; the first two need a call (see OUT).

Records out of date (the lead's, not the owner's):

- `clean-close`'s reason says it waits on the owner's yes; D186 records it (2026-12-01).
- `cluster-gate` A11 says Q4 is pending; D113 Q4 answered it (3 to 5 local VMs).
- PLAN "Pending owner" holds P1 and P2 of 2026-11-13; D86 answered both.
- The cluster quest's file set is one file after `campaign set` replaced it (cluster journal B30).

## Owner decisions pending that block an exit

| Decision | Blocks | Source |
|---|---|---|
| The product name, after a trademark search | X8 | PLAN open question 1; `release` A1 |
| How long `XAPIAND_*` names keep working | X8 | `release` Contracts |
| Authorize the tag and publishing | X8 | `release` Decisions |
| Tag v1.0.0-alpha.11 at Xapiand:cfc2a5b80 | X7, X2 (R8) | `xapiand-final-release` A6 |
| The closing benchmark's host | X7 | PLAN open question 4; `closing-benchmark` |
| Freeze, or keep pre-freeze, each format | X5 | `format-freeze` A3; lead default hold |
| Land `track-c` with `--no-ci` or fix the action | X2 (inferred) | `track-c` reason |
| T4 before the release, or carried with `phase6` | X3 | D39 against D121 and replan section 4 |
| The agent-decided behavior changes #4, #14, #25, #29b, #43 | X8 (inferred) | PLAN Reserved decisions; behavior-changes audit |
| Hybrid inside the RC or after | none yet | D128, D155 |

## Dropped quests

| Quest | Where its behavior went |
|---|---|
| `agg-validate-tree` | Quick fix Q4 (replan section 3); D167's one-type rule landed with `empty-aggregation`; the whole-tree check is unverified |
| `barrier-warning` | Quick fix Q6: `--full-flush-ordering` and the warning, in `site/.../options.md` |
| `cluster-api` | `cluster` A6, A13 |
| `cluster-membership` | `cluster` A4, A7-A14 |
| `cluster-migration` | `cluster` A6 |
| `consensus-hello-limits` | `consensus-rpc-lane` (consensus:e1f249d8d) |
| `consensus-join-token` | Already on consensus main (166327d, 45f2309, 0dce2e1); `consensus-join-v2` |
| `distributed-search` | `cluster` A3 |
| `drop-replicas` | Removed by D91: `number_of_replicas` returns (`cluster` A6) |
| `evidence-by-inputs` | campaign-v3 (tooling) |
| `gate-prep-followups` | Quick fixes Q8-Q11; its `:wal` streams item went with the WAL |
| `group-install` | `group-heal` (strata:04e523125) |
| `group-sim` | `group-heal` |
| `http-pin-halfclose` | Quick fix Q5: not done (Gaps 4) |
| `hunt-tls-expiry` | lifecycle-adoption quest 8 (server-limits), which has no quest (Gaps 1) |
| `index-subobjects` | `index-restructure` (strata:cfa20b419) |
| `journal-bound-first-open` | `detent:journal-bound-first-open` (journal:a2d65da45), D171 |
| `loop-yield-tsan` | `loop-yield-race` (Xapiand:9d56c48f8) |
| `open-mix` | Removed by D60c |
| `phase3r` | `group-heal` |
| `phase7b` | `cluster` (A1-A3, A7); its A4-A5 scale rows after the release (D91, D113 Q4) |
| `placement-repair` | `placement` (strata:e9f0fafde) |
| `placement-root` | `placement` |
| `pool-from-memory` | Quick fix Q7, landed (`options.md:281`) |
| `read-only-open` | Removed by D60c; `sync-at-first-commit` (strata:cb5294b8a) |
| `restore-exit-status` | Quick fix Q1: `failed-restore-exit` (Xapiand:bedd54e67) |
| `shard-groups` | `cluster` A1, A2, A6 |
| `shard-rpc` | `cluster` A5 |
| `sort-cast-not-wrap` | Quick fixes Q2 (qf/sortcast) and Q3 (Xapiand:f4b9edff8) |
| `strata-nospace-position` | `group-core` (strata:51dcff1e2) |
| `task-inbox-starvation` | `task-inbox-first` (task:b7e2449) |
| `task-lifecycle-rename` | `task-lifecycle` (task:27028a038) |
| `track-p-research` | hunt.md rows P3-P21 (:239-:247) |
| `v2-replay` | campaign-v3 (tooling) |

## Needs from shared libraries

| Library | Need | Provider (state) | Blocks |
|---|---|---|---|
| consensus | A link held for another boot yields to the newcomer the boot check admits (B29) | `detent:consensus-links-boot-tiebreak` (planned; after `detent:consensus-fetch-off-group-loops`) | X1 (`cluster` A11) |
| consensus | A TimeoutNow reserves a quorum-1 win (B28) | `detent:consensus-timeoutnow-reservation` (landed consensus:3a2904cec; in the cluster branch's pin 6f7d92db) | X1 (`cluster` A12) |
| consensus | A lone voter's election NoOp waits for its first write (D186) | `detent:consensus-lazy-noop-close` (planned; after `journal-clean-close`, `consensus-fetch-off-group-loops`) | X6, X5 |
| consensus | Fetch replies off the group loops | `detent:consensus-fetch-off-group-loops` (review) | X1, X6 (gates the two above); X2 R6 (inferred) |
| consensus | A replica that leaves deletes its state (B4) | `detent:consensus-replica-delete` (landed consensus:901b67701; pinned on the cluster branch) | X1 |
| consensus | Join identity files synced durably on every platform | `detent:consensus-join-identity-sync` (planned) | X1 A9-A11 (inferred) |
| consensus | Window and data queue count wire bytes | `detent:consensus-transport-budgets` (planned; from our msg-190) | X2 via `track-c` (inferred) |
| consensus | Flow on Worker and Driver options; pipelined proposals | `detent:consensus-driver-flow` (landed consensus:e58ea966e), `detent:driver-pipeline` (landed consensus:81de52e39) | none until strata's half (D161) |
| consensus | Closed groups' bytes, quiescence | `detent:consensus-quiescence` (landed consensus:5ebf83431) | X5 |
| consensus | Request lane, admission, join v2, recover gate, multicast seeds, request install | `consensus-rpc-lane`, `node-admission`, `consensus-join-v2`, `consensus-recover-gate`, `multicast-seeds`, `consensus-request-install` (ours, landed) | X1 |
| consensus | A fenced row parks its inbox instead of waking every 1 ms | no quest (hunt.md:598) | none (many-indexes CPU) |
| journal | The table record carries the closed hard state; a stop's closes commit once (D186) | `detent:journal-clean-close` (active) | X6, X5 |
| journal | Caller-chosen flush mode | `journal-sync-mode` (landed journal:fc5c59b49), D177 | landed |
| journal | Lost bound survives a first-open power cut | `detent:journal-bound-first-open` (landed journal:a2d65da45), D171 | landed |
| journal | Delete a left group's journal | `journal-group-delete`, `journal-delete-released` (ours, landed) | landed |
| journal | Rule-5 damage kept across a power cut at epoch open | fixed (journal-bound-first-open, landed journal:a2d65da; 0 of 17 cuts at journal:0163834, 0 of 1,656 in full mode); the crash loop (17 operations x 18 endings, by value) and its mutant guard the order in journal's CI since journal:c5260a6 (journal-rule5-power-cut); `docs/mechanisms/lost-bound.md` has the cut table (plain mode's 262 of 3,312) | X2 R2: cite journal:a2d65da |
| journal | A `FUZZ_DECODER` pin for C2's CPU-hour | landed (journal:9cdaa34); Xapiand's journal pin moves with `cluster` | X2 R9 |
| strata | Stale-journal refusal and applied term (D182-D184) | `strata-journal-behind` (strata:a16bd14fa), `strata-applied-term` (landed) | X2 A13: pin moves with `cluster` |
| strata | Field ids checked at every map | `field-check-at-map` (landed strata:539fa10e5); needs Xapiand's strata pin at strata:c7debe2f+ (the cluster branch's has it, master's not) and prospect at prospect:abfeeda+ (neither pin has it) | `drop-open-verify` (no exit) |
| strata | Re-found a group as a lone voter of another cluster (B13, M3) | no quest; ours (strata), next after `cluster`'s current round | X1 (A9) |
| strata | `install()` into a logged index keeps its own identity across a crash | no quest; ours (strata) | X2 R2; not X1 |
| strata | A damaged replica has a path back | no quest (hunt.md:500, 508) | X2 (inferred) |
| strata | `Flow{4, 4 MiB, 256 KiB}` in `strata::group` (D161) | no quest (hunt.md:374) | X2 R8 (inferred) |
| strata | Pins moved to the heads (task, completion, journal, faultlab, crc32c) | no quest (hunt.md:594, 599) | X6 (inferred) |
| strata | RocksDB parity; unversioned upsert | `rocksdb-parity` (landed strata:732c8a052); task 11 unverified | none |
| prospect | `min_should_match` for more-like-this's OR | prospect:885f786 (landed), not in Xapiand's pin eef601dc | none (hunt.md:615) |
| prospect | `check_fields` forwarded | `prospect-check-fields` (landed prospect:abfeedab4), not in Xapiand's pin | `drop-open-verify` |
| task | `lifecycle`/`component` service shape | `task-lifecycle` (landed task:27028a038) | X8 via Gaps 1 |
| task | TSan flake in `asio_test.cc:758`; `inline_scheduler` ODR hazard | no quest (hunt.md:147, 221; Detent first) | X6 (inferred) |
| reactor | Server composition, `set_connection_limit`, phased stop | `reactor-server-composition` (landed reactor:6fdd45fb7), not in Xapiand's pin reactor:886131ba | X8 via Gaps 1 |
| reactor | `wait_requests` sees a just-accepted connection | no quest (hunt.md:225) | X8 via Gaps 1 (inferred) |
| http | Half-close (D126), limits struct and idle close (D72) | `http-halfclose` (http:ec273dd4d), `http-limits` (http:aed0314db), both landed; Xapiand pins http:eb08b59, which has neither | X4, X8 |
| http | A TLS cancel never lost; KeyUpdate under a cancel | no quest (hunt.md:105, 378) | none (inferred) |
| completion | Flush mode; read-only opens | `completion-flush-mode` (landed); Xapiand's IO subclasses at the repin (hunt.md:98) | X6 (pin) |
| completion | One switch relaxing every sync for tests | no quest (hunt.md:204, D119) | none |
| faultlab | faultfs in Xapiand, strata, prospect | `faultlab-adopt-*` (landed) | landed |
| logger | Abandon and fork-child leaks | no quest (hunt.md:178, 179, 229, 230) | none |

## Counting on, not yet a quest

Another campaign's work we depend on with no quest in that campaign:

1. Detent's journal: rule-5 damage across a power cut: fixed at journal:a2d65da (msg-515); Detent's
   crash-loop test in CI follows.
2. Detent's journal: a `FUZZ_DECODER` pin, so C2's decoder fuzzing reaches its CPU-hour: landed at
   journal:9cdaa34 (Detent, msg-512).
3. Detent's journal: call a sealer again with the room left until it returns nothing (D108, asked
   2026-11-17); strata then lifts its one-record cap. No Detent quest found (inferred).
4. Detent's consensus: a fenced row parks its inbox (hunt.md:598).
5. Detent's consensus: `check_boot` given both hellos, so a member can answer a copy (cluster journal
   B29, second symptom; "Detent's call").
6. Detent's task: the `asio_test.cc:758` TSan flake (hunt.md:147).
7. Detent's docs runner, to replace `docs_to_postman.py` and newman (hunt.md:34). No RC exit.

Detent quests we depend on that exist but are not built: `consensus-links-boot-tiebreak`,
`consensus-lazy-noop-close`, `consensus-fetch-off-group-loops`, `journal-clean-close`,
`consensus-join-identity-sync`, `consensus-transport-budgets` (Needs table). `authority-spki-pins` and
`worker-pump-removal` are Detent's own; they change consensus surfaces we pin (D159 F11), with no RC
exit of ours (inferred).
