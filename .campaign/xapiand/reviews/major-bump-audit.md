# major-bump-audit review: design

Commit: Xapiand:00fadb0a7145c8308c9b63b1278281478e569088
Verdict: CHANGES
Date: 2026-12-09

Scope: D202, a plan-level audit rather than one quest's code. The question is whether the first release plus every
pending quest, plan item and "after release" hunt row fits one major version. Code was read at:

- Xapiand master 00fadb0a7.
- quest/xapiand/cluster c4c152363.
- quest/xapiand/indexing-restructure 563b90287.
- strata main 4fdfaa23, which is 209 commits past Xapiand's strata pin 7a4284c4.
- journal (the Kronuz/journal checkout), and consensus at Xapiand's pin (.deps).

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

No jobs were needed: this is a reading audit. I relied on:

- `campaign status`, which classifies the 46 unlanded quests.
- Every unlanded quest file in .campaign/xapiand/quests/.
- PLAN.md (Goals, "After the first release", Decisions D1-D202, Pending owner).
- RELEASE_MAP.md ("OUT" section) and hunt.md ("after release" rows and the Detent pin rows).
- Xapiand `docs/design/cluster-release.md` section 4 (on quest/xapiand/cluster).
- indexing-pipeline.md (on quest/xapiand/indexing-restructure).
- strata `docs/PLAN.md` (SYS-2, SYS-3, SYS-4, Track P, Track D, Phases 4-6).
- Detent PLAN D208 and D209.

Two forked readers (same context) settled the format and wire surfaces with file:line. I re-checked their load-bearing
citations myself:

- strata `include/strata/core/format.hh:77-79`.
- journal `include/journal/turn_log_format.h:448-452`.
- consensus `include/consensus/transport/node_hello.h:100-115`.
- Xapiand cluster branch `src/database/command.cc:318-350` and `src/cluster/rpc.h:55-77`.
- Xapiand `src/database/data.cc:411-447`.

## What I checked myself

No probe jobs; no script directory. Every finding cites the file:line or doc row it rests on. Per item: the surfaces
it touches, whether its planned shape breaks one, and an action:

- (a) fine after release;
- (b) move into release scope;
- (c) constrain to an additive form now;
- (d) owner decision.

### What the release has, and lacks, for additive evolution

- **Formats**:
  - Has:
    - strata segments carry a version and a reader range, with structure bits that add kinds and never renumber
      (format.hh:77-79, :132, :273, :410-420).
    - The manifest log already kept an old-version decoder once (manifest_log.hh:370-373).
    - Consensus storage keeps v1 and v2 magics side by side (storage.h:41-48).
    - Placement records keep formats 1 and 2 (records.hh:45, :62).
  - Lacks:
    - Numbered release versions (F1).
    - A turn-log version (F2).
    - A Data-record version (F4).
    - A value-encoding or analysis marker (F5).
- **Wire**:
  - Has:
    - The node hello `DTHL0003` carries `rpc_min/max` and `wire_min/max`, and disjoint ranges are refused
      (node_hello.h:27-28, :146-157).
    - Every shard RPC call carries its version. A server outside its range answers `version_refused` with its range
      (rpc.h:61-77, rpc.cc:466-472).
    - An unknown method answers `unknown_method` (rpc.cc:148, :190).
    - Envelopes ignore unknown map keys (rpc_methods.cc:30-38).
  - Lacks:
    - An extensible hello (F6).
    - A committed cluster feature level (F7).
    - A safe rule for unknown root commands (F8).
- **API**:
  - Has:
    - The server version in `GET /` (search_views.cc:770).
    - The query DSL refuses unknown operators (query_dsl.cc:328, :415), so new DSL keywords are additive.
    - Unknown schema reserved keys are ignored (feed.cc:79-85), so new schema properties are additive.
  - Lacks:
    - Any per-request API version, which additive evolution does not need (N3).
    - A refusal of unknown URL parameters (N4).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | gap | **Surface 1: formats ship as exact pre-freeze numbers.** strata segments accept only `pre_freeze` 0x8000000D (`version = min_read_version = pre_freeze`). The manifest log accepts only its pre-freeze number, and Xapiand's pin has 0x80000008 against main's 0x80000009. If the release ships these, the first byte change after it refuses every 1.0 index. strata's plan keeps the previous version only "for one major release" and "N − 1". Under D202 the read window must start at the release's number for the whole major. Merges never rewrite idle or cold segments, and the many-indexes workload is mostly idle. Carries: Track P (P3, P4, P5, P8, P12-P14, P18, P20, P21), phase4-gate (ordered numeric keys, key dictionary section, optional sections), hybrid steps 1-4 (structure bit 17), cold tier Q5(b), D135's catalog log state, library-issues A1 (termdict skip table). | strata `include/strata/core/format.hh:77-79`; `include/strata/core/files.hh:42-43`; `manifest_log.hh:794`; strata `docs/PLAN.md:22-25`; `format-13.md:156`; quests/format-freeze.md Contracts and A3 | (c) format-freeze A3 sets numbered versions for every format the release writes. `min_read_version` and its manifest equivalent stay at the release's number for the whole major. Each later change adds kinds or bits under F23's rule and keeps every decoder back to 1.0. Xapiand pins the strata that has them. format-freeze's "keep a format pre-freeze with the upgrade path" option is allowed only when that path reads in place, never by reindex. Test: a 1.0 fixture per format, read by every later build's suite. |
| F2 | yes | defect | **Surface 1: the turn log (node journal) has no version and no refusal rule.** Only the magic `RFTW0002` is checked. A wrong magic, or a nonzero reserved byte, on a sector with a good CRC reads as a gap: unwritten or torn. So a format mismatch reads as lost data, not as "unsupported". Later changes (rocksdb-parity tasks 3, 5, 14: the copy flag, per-fragment checksums, the roster; `memory` ack and forgetful voters; D148 Q3) are not additive. rocksdb-parity is recorded landed, yet none of tasks 3, 5 or 14 is in journal at the pin or at main. | journal `include/journal/turn_log_format.h:110`, `:448-452`, `:467`; PLAN D184; RELEASE_MAP.md:79-81 | (c) With Detent, since journal is shared and D209 is their same rule: add an explicit version that is refused when unknown, and keep the `RFTW0002` decoder for the major. Otherwise land tasks 3, 5 and 14 before the release (b). Either way, reconcile the rocksdb-parity state with the code. Test: a newer-version fixture is refused with "unsupported", not read as a gap. |
| F3 | yes | gap | **Surface 1: Detent's journal-append-one-barrier lands before Detent's tag with "no old-format reading"** (D208 Q3b). Xapiand's hunt row waits for "when Detent's pin moves". If Xapiand releases on the older journal pin, the later bump cannot read 1.0's journals. | Detent `.campaign/detent/PLAN.md:479` (D208), `:480` (D209); hunt.md "when Detent's pin moves" row (msg-796) | (b) Xapiand's journal pin includes journal-append-one-barrier before the release. The row becomes a cluster-gate or release prerequisite, run with its found-put and crash-loop checks on a branch. format-freeze waits for it. |
| F4 | yes | defect | **Surface 1: the Data record (stored document locators) has no version, and a parse failure silently empties the document.** A header 0x11 and footer 0x15 frame it, with no version byte. Any `SerializationError`, size mismatch or footer mismatch clears the locators and returns. indexing-restructure S3 already plans a locator change ("`Locator` keeps both types"), and a later version of either would read as an empty document on older code. | Xapiand `src/database/data.h:39-40`; `src/database/data.cc:411-447`; indexing-pipeline.md S3 item 1 | (c) Define 0x11 as version 1 and refuse an unknown version, or any parse failure, with a named error rather than an empty document. Keep the v1 decoder for the major. Test: a malformed and a future-version record each answer the error. |
| F5 | yes | gap | **Surfaces 1 and 4: value encoding and analysis output carry no per-index marker.** D87 ruled "no format marker or compatibility code before release". Today a later change to sortable bytes, a stemmer, the tokenizer or a built-in stopword list cannot be detected per index. Stopwords are the one guarded case: D137 fingerprints refuse the index, which is a hard break (stopper.cc:187-191). So any phase5 fix to an existing analyzer, and any codec change, forces a reindex for every index. | PLAN D87, D137; `docs/design/sortable-encoding.md:159`; Xapiand `src/.../stopper.cc:187-191` (format fork) | (d) Owner. Options: (1) Recommended: add a per-index encoding and analysis marker at the release, beside the D137 fingerprints. Later releases then ship a changed analyzer or codec as a new marker value, with the old one served for existing indexes. (2) Keep D87: freeze the value encoding, every built-in stemmer, tokenizer and stopword list at 1.0, so new behavior arrives only under new names (F14). (3) Accept that such a change waits for a major. |
| F6 | yes | gap | **Surface 2: the node hello cannot be extended.** `decode_node_hello` requires exactly 180 bytes and exactly `DTHL0003`, and refuses any reserved flag bit. A 1.0 node therefore cannot read a later hello's version range, which defeats cluster-release.md's "The hello carries a version range now; the next release reads N − 1". strata's peer-transport design required the opposite (D6, PT-R4: later versions keep the magic and the fixed part). | consensus `include/consensus/transport/node_hello.h:100-115`; strata `docs/design/peer-transport.md` D6; Xapiand cluster branch `docs/design/cluster-release.md:562`, `:1033` | (c) With Detent (consensus is theirs; D209): either declare the 180-byte `DTHL0003` permanent, with every later extension in frames that the negotiated wire version gates, or accept 180 bytes or more, ignore a trailing extension area and ignore unknown flag bits. Test: a 1.0 node links to a hello with an appended area or a new flag, and refuses a disjoint range. |
| F7 | yes | gap | **Surface 2: there is no durable cluster feature level.** Shard-group commands refuse an unknown version, kind or op as corrupt, and the replica fences. A 1.x leader proposing any new command shape therefore fences every 1.0 replica. Nothing records which level a cluster may emit, so a stale 1.0 node that rejoins after an upgrade also fences or misbehaves. The cluster record itself needs an exact version byte and refuses trailing bytes. Every after-release item that replicates new bytes depends on this level: track-d D3, D4 and D6; durability modes (`replicated`, `memory` ack, forgetful voters, segment mode); API tokens; the exactly-once write ids row; the copy flag; vector and Track P segment bits shipped by install. | Xapiand cluster branch `src/database/command.cc:318-350`; strata `include/strata/group/group.hh:960-990`, `:1869-1873`; cluster branch `src/cluster/tokens.cc:38`, `:104`; strata durability-modes.md:1700 ("refuse before activation", designed, unbuilt) | (c) Before the release: write `active_level = 1` into the cluster record. A node whose highest level is below the active one refuses to start or join, with a message naming both. Each node advertises its highest level in `keepalive` and its node record. Later writers emit a new command, record or segment bit only once the level is raised, and raising it needs every member to advertise it. The full D8 machinery stays after the release. Test: a node built with max level 1 refuses a cluster record at level 2. |
| F8 | yes | defect | **Surface 2: an unknown root command diverges the root group.** A root command that fails `decode_command` becomes an "invalid" transaction that writes nothing. A newer command format therefore applies on new replicas and is a no-op on old ones, and the root's state diverges silently. | strata `include/strata/placement/root.hh:43-55` (wire fork) | (c) An unknown format or version stalls or fences that replica, as shard groups do, and never answers "invalid". "Invalid" stays for malformed bytes of a known version. Test: an old-decoder replica given a v+1 root command stops applying, and its state is unchanged. |
| F9 | yes | gap | **Surfaces 1 and 2: id routing is a computed function, not a table** (`id_bucket`: numeric (id − 1) % 1024, else `key_placement_hash % 1024`; `bucket_shard = bucket % n_shards`). D85 said "a metadata table maps buckets to shards". Resharding later (D85, track-d D4) is additive only if today's hash and modulo never change, and if a missing table means the computed default. | Xapiand cluster branch `src/database/handler.cc:162-181`; PLAN D85; cluster-release.md section 4 row "Aliases, resharding by split" | (c) Freeze `ID_BUCKETS`, `key_placement_hash` and `bucket_shard` at 1.0 with golden vectors. A later per-index bucket table means "computed default" when it is absent, and it is written only after F7's level is raised. Test: golden id to bucket to shard vectors in the suite. |
| F10 | yes | gap | **Surfaces 1 and 2: single-version decoders of persisted or replicated records.** These are the strata command (v1), the group bundle, the install pin, the re-found marker, the Xapiand cluster record and the replica list. The replica list refuses another version, and the only remedy is the offline `xapiand replicas rebuild`. Each evolves additively only if the old decoder stays, the new writer waits for F7, and the replica list migrates itself. | strata `command.hh:54`, `:207`; `bundle.hh:53`, `:121`; `install.hh:77`; `refound_marker.hh:54`, `:115`; cluster branch `src/cluster/tokens.cc:38`, `:104`; `src/database/replica_list.cc:48`, `:349-367` | (c) Record the rule in format-freeze's review: every decoder shipped at 1.0 is kept for the major. The replica list upgrades in place at open, and `rebuild` stays for damage only. Test: fixtures of each 1.0 record read by later builds. |
| F11 | yes | gap | **Surfaces 1 and 2: format-freeze's ordering is stale.** The quest says it lands after sortable-encoding, "the last planned format change". Release-scope quests still change bytes: indexing-restructure S3 and O1 (record bytes, log bytes per document, phase 4 after cluster); strata-parallel-ingest option (a) (pre-inverted log entries, a replicated format); clean-close's journal table record (D186); F3's journal one-barrier. If any of them slips past the release, it becomes an after-release format or wire change. | quests/format-freeze.md Decisions; quests/indexing-restructure.md A4, A5 and Tasks; indexing-pipeline.md S3; quests/strata-parallel-ingest.md A1 (a); RELEASE_MAP.md:306, :333 | (c) format-freeze lands after every release-scope quest that changes bytes (`campaign set format-freeze after=...`). Alternatively, a quest that may slip takes a form with no format change: parallel-ingest option (b) or (c), and S3 behind F4's versioned record and F7's level. |
| F12 | yes | gap | **Surface 3: indexing-restructure's O1 and O2 are open owner decisions with user-visible effects.** O1 (a), not storing `_version`, moves `_version` to the end of reads, dumps and exports (N5). On disk it stays additive, because records with `_version` still read. O2 means a RESTORE answer no longer implies its documents are searchable. Decided after the release, O2 narrows a response guarantee. | indexing-pipeline.md:217-221, :407-416 (on 563b90287); reviews/indexing-restructure-design.md N2, N5; branch journal ("O1 and O2 do not block phase 1") | (d) Owner, before the release: O1 (a) or (b); O2 now, or after the release only as an opt-in parameter (for example `refresh=false` on RESTORE) that keeps today's default. |
| F13 | yes | gap | **Surfaces 4 and 6: `_ngram` is documented and accepted, but indexes nothing.** text-type.md says "Index character n-grams of the words". The schema stores the flag, but term generation receives only `cjk_ngram`. D48's #14 ("n-gram index and search") after the release would change term generation for every existing index that set `_ngram: true`, which means a reindex. | site `reference-guide/schemas/field-types/text-type.md:191`; Xapiand `src/database/schema/value.cc:528-578`; `src/database/schema/feed.cc:183-190`; PLAN D48 | (d) Owner, since this touches user-visible behavior. Options: (1) build #14 on `_ngram` before the release; (2) answer 400 to `_ngram: true` at the release, so #14 can arrive later additively; (3) leave `_ngram` a documented no-op and add #14 later under a new name; (4) keep it and accept that #14 waits for a major. Recommended: (2) or (3). |
| F14 | yes | gap | **Surface 4 and the DSL: phase5 can change existing parses and analysis.** A3 adds "the full grammar beyond Xapiand's 7a subset". Text queries get the PHRASE, LOVEHATE and FUZZY flags by default, so newly enabled syntax under those defaults reparses existing query strings. A1 (UAX #29, CJK n-grams, all Snowball languages) changes term generation if it replaces a default tokenizer or a served stemmer. A6 aligns stemmers with Xapian's. Built-in stopword lists are fingerprinted (D137), so an edit refuses existing indexes. | quests/phase5.md A1, A3, A6; Xapiand `src/query_dsl.cc:870-878`; `src/engine/text.cc:350-389`; PLAN D137, D69, D118 | (c) Constraint for phase5: new grammar only under new parser flags or where today's parse answers 400. New analyzers and languages only under new names. Default tokenizers, served stemmers and built-in stopword lists are frozen at 1.0 (F5 option 2), unless F5 option 1 gives them a marker. relevance-feedback is a new parameter. |
| F15 | yes | gap | **Surfaces 5 and 6: the renamed product's `XAPIAND_*` aliases "keep working for a stated period".** Ending that period inside the major removes config names. | quests/release.md Contracts and A1 | (d) Owner, in release A1's row. Options: keep the `XAPIAND_*` names and the old binary name for the whole major (recommended); drop them at the release, with no alias; or announce their removal for the next major. |
| F16 | yes | gap | **Surface 1: after-release durability modes assume a drained journal.** cluster-release.md says "a journal drains at a clean upgrade, so a version bump needs no long-lived reader". A crash or power cut before the upgrade leaves 1.0's journal for the new binary to replay. | cluster branch `docs/design/cluster-release.md:554` ("`memory` ack, forgetful voters" row) | (c) Later versions replay every journal record version back to 1.0's for the major, or refuse with a message telling the operator to restart 1.0 to drain. Silent loss and a reindex are excluded. |
| F17 | yes | gap | **Surfaces 3 and 5: API tokens arrive later** (D154, D157, D159). Until then, membership routes answer only on loopback or a 0600 socket, and the HTTP API needs no authentication. Requiring tokens by default later narrows access, which is a break. | PLAN D154, D157, D159; RELEASE_MAP.md "API tokens" | (c) API tokens arrive opt-in: authentication off by default, or loopback and the socket stay token-free, for the whole major. They also need F7's level, since tokens change the cluster record. |
| F18 | yes | gap | **Surface 6: track-d D2 drops multicast discovery.** Gossip replaces it ("Xapiand's UDP multicast discovery … not carried forward"), while D141 ships multicast as the seed source of the zero-flag LAN setup. | quests/track-d.md A3; strata `docs/PLAN.md` Track D D2; PLAN D141 | (d) Owner. Options: gossip runs beside multicast seeds, replacing only liveness, as cluster-release.md section 4 already says (recommended); drop multicast before the release; or remove it at the next major. |
| F19 | yes | gap | **Surface 3: the msgpack JSON-integer typing row.** JSON `5` decodes as NEGATIVE_INTEGER, while MessagePack `5` decodes as POSITIVE_INTEGER, so schema inference may type a new field differently by input format. With D92's strict values, changing the inference after the release changes which writes answer 400. | hunt.md row "after release / Kronuz/msgpack: a JSON integer such as 5 …" (msg-792, msgpack:f7f7403); PLAN D66, D92 | (b) Settle it before the release, with the parity check against v0.4.0's typing that the row names. Then freeze inference. |
| F20 | yes | gap | **Surface 1: Xapiand-side constraints on DataStorage blobs.** D7 ("blob volumes in the node or a service") and PLAN open question 6 (what `stored` becomes) can move blobs out of `DataStorage` volumes after the release. | quests/track-d.md A8; PLAN Non-goals, open question 6 | (c) Any later blob store keeps reading 1.0's `DataStorage` volumes in place, or migrates them online. It never requires a reindex. |
| N1 | no | nit | Additive as planned, constrained only by F1 and F7 where they write bytes: architecture-book (docs); closing-benchmark (measurement); coverage-database-t13 (tests; defect fixes are patches); split-xapiand-core (moves only, its Contracts); strata-close-join-now (internal close semantics; no format or wire change); xapiand-final-release (the separate Xapian line, alpha.11 shipped); drop-open-verify (A1 keeps today's status; a request that maps no bad segment now succeeds, which widens); library-issues A2-A5 (no surface; A1 under F1); phase6 (backends behind their own options); phase4-gate's API items (delete by query, `_percent`, collapse, exhaustive mode, estimate triples: new DSL keywords and response fields); hybrid DSL and vector types; result highlighting; D148 Q4 upsert; D156 cancellable wait; D184 placement RPC; D181 clean-detach marker; track-d D5 (new RPC methods under `Versions`); recovery-tooling (a new `strata` binary that writes only new indexes; it must not rename D158's `xapiand index salvage` and `cluster salvage` or D193's `replicas rebuild`); the msgpack test-asserts hunt row. | quest files named; PLAN rows named | (a) |
| N2 | no | nit | Defaults (phase6, library-issues, open question 3): defaults that bound requests may only widen within the major. That covers `--max-search-indexes`, `--max-clients`, idle and shutdown timeouts, query depth and expansion caps. Defaults that affect only performance (loops, pool size, caches) are free to change. Today nothing pending is known to narrow one. phase4-gate's "scored filters" must be a new keyword, not a change to how existing filters score. | Xapiand `src/opts.cc:149-157`; quests/phase6.md; quests/phase4-gate.md A3 | (a) Record the rule beside F1's in format-freeze's review, or in the release notes. |
| N3 | no | nit | The API's only version marker is `server.version` in `GET /`. That is enough for additive evolution, because unknown DSL operators already answer 400. The first release's `PACKAGE_VERSION` must be 1.0.0 or later for "one major" to mean anything: a 0.x makes every minor breaking under semver. Master still says 1.0.0-alpha.10. | Xapiand `src/server/search_views.cc:770`; `CMakeLists.txt:36` | Release A5 sets the version; no change needed otherwise. |
| N4 | no | nit | Unknown URL query parameters are ignored silently: master ignored `?nearest` that way (D40). A parameter added later therefore changes behavior for any client already sending that name, and a new client's parameter is silently ignored by an older server. Refusing unknown parameters at the release would narrow behavior, so this is the owner's call. | Xapiand `src/server/search_views.cc:2264-2449` (`query_parser.next` per known name); PLAN D40 | Optional, owner: refuse unknown parameters at the release, or keep ignoring them. |
| N5 | no | nit | D78's follow-up is still open: an index in a format this build cannot read answers a raw 500 runtime_error. Once F1 makes refusals a normal path across versions, map `unsupported_index` to a named error and status before the release, so that the status never changes later. | hunt.md:124; PLAN D78 | Small fix with a test, before the release. |
| N6 | no | nit | Consensus SPKI pins (Detent D208 Q3a) change no Xapiand wire or disk bytes: Xapiand already pins by `key_pin` and never by `certificate_fingerprint`. The hunt row "when consensus-peers-spki lands" should still bump before the release, so 1.0 ships the consensus Detent freezes. | cluster branch `src/cluster/node.cc:87`, `joins.cc:215` (wire fork); hunt.md msg-797 row | Bump on a branch with the cluster suite, before cluster-gate. |

## Not run

- No probe jobs: every finding rests on code and docs, not on an executed mixed-version cluster or an old-fixture read.
  Each blocking fix names the test that settles it.
- I did not read the full durability-modes, cold-tier or hybrid-search designs. Their format rows come from the format
  fork's citations.
- I did not enumerate every Xapiand node-state file's (`identity.cc:113-402`) evolution rule. They are plain text,
  some CRC-sealed, with no version: unknown, folded into F10's rule.
- I did not search exhaustively for turn-log, bundle or placement-record refusal fixtures. The format fork saw none
  beyond strata's segment and manifest families.
- I did not check whether `rocksdb-parity`'s landed record matches its tasks 3, 5 and 14 (F2 says the code lacks them).
  The lead reconciles that.
- This session is a subagent of the lead's session, not a session of its own titled
  `xapiand · reviewer major-bump-audit design`.
