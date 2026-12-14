# Compatibility within one major version

The first release, and every quest after it, fits one major version (PLAN D202; Detent's D209 is
the same rule for its libraries). This design gives each surface one mechanism: a version every
reader judges by one window rule, a two-step rule for writers, and one durable cluster level that
keeps a writer from emitting replicated bytes some member cannot read. It covers the D202 audit's
findings F1-F20 (`.campaign/xapiand/reviews/major-bump-audit.md`) and names the quests that build
it, one per repository, all before `format-freeze`.

Code is cited at these commits, each checked for this design:

- Xapiand master `8bdb5e002` (this branch's base) and the cluster branch `c4c152363`
  (`quest/xapiand/cluster`, not landed).
- strata main `4fdfaa23`. Xapiand master pins `7a4284c4`, the cluster branch `85c64fba`.
- journal main `c0e0e75`, the turn log unchanged at the cluster branch's pin `a2f10bfd`.
- consensus `f6bc2785` (the cluster branch's and strata main's pin), and `6a6f679`
  (consensus-peers-spki, in review; msg-984).
- Detent `docs/design/release-candidate.md` D5 and D9 on `quest/detent/rc5-release-candidate`.

## Decisions

### D1. One window rule for every format and record

Every persisted or replicated byte sequence belongs to a *format* with a *family magic* and an
integer *version*, read separately. Each build has, per format:

- `min_read`: the version the first release (1.0) writes. It never moves within the major.
- `max_read`: the highest version this build decodes.
- `write`: the version this build writes (D2, D3).

A reader answers one of three things, in this order, before it changes any byte:

| Bytes | Answer | Path |
|---|---|---|
| Family magic wrong, or a check (CRC, length) fails | damage | the format's existing damage path (repair, quarantine, gap for an unwritten or torn turn-log sector) |
| Magic right, version outside `min_read..max_read`; or an unknown kind, structure bit, locator type, write kind, key family or record format inside a known version | **unsupported** | a named error naming the format, the version or kind found, and the window this build reads; the bytes stay unchanged |
| Known version, checks pass, bytes malformed | corrupt | the format's existing corrupt error |

Unsupported is never damage (it must not trigger repair or quarantine), never a gap, never an
empty result, never a no-op.

The magic and the version are separate fields even where today's bytes join them, so most formats
change no byte: `RFTW0002` is family `RFTW`, version 2; `DTHL0003` is `DTHL`, version 3;
`STGBND\0\2` is `STGBND`, version 2. strata's segments already work this way
(`include/strata/core/format.hh:72-79`, `:266-276`, `:410-420`), and so does its manifest log,
which already reads two versions (`manifest_log.hh:370-373`, `:794`). This design extends that
shape to every other format.

Kinds are additive: section kinds, structure bits, codecs, locator types and command kinds take
new numbers and never renumber (format.hh:117, :149-155 already state it for strata). A reader
refuses a kind it lacks as unsupported (format.hh:418-419 does).

*Alternatives.* One N − 1 window, strata's `docs/PLAN.md:22-25` ("readers keep the previous
version for one major release, and merges rewrite old segments forward"), loses: merges never
rewrite idle or cold segments, and the many-indexes workload is mostly idle, so an N − 1 reader
would refuse 1.0 indexes after two releases. That line is superseded within a major (strata's
quest, I3). Lucene's rule is the same as this one: an index from the same major reads, while an
index two majors back is refused by name (`IndexFormatTooOldException`). Elasticsearch reads
indexes from the previous major and refuses older ones. Neither ever reads unknown bytes as empty.

### D2. Writers change format in two steps (Detent's D5, adopted)

A format change from F to F' spans two releases:

1. Release K reads F and F' and writes F.
2. Release K+1 writes F' and still reads F.

One-release rollback follows: K reads what K+1 wrote. A rollback past the window refuses as D1's
unsupported, with the bytes unchanged. A change to how recovery *interprets* existing bytes
counts as a format change too, as journal-append-one-barrier does (it stops naming batches).

This is Detent's D5 table as written, applied to every Xapiand surface. One clarification
for a host without a storage stamp: Detent's alternative for pinned libraries ("or bumps
`storage_format`, so the old release refuses at the stamp") does not exist in Xapiand. Xapiand has
no node-wide stamp, and adding one would be a second mechanism beside the per-format version.
So in Xapiand the format's own version does the stamp's work: a pinned library that changes stored
bytes or a recovery rule raises that format's version, so the old release refuses that format
before it writes anything (D1). Request R1 asks journal for exactly this.

### D3. The cluster level gates replicated writes

Wire bytes negotiate per connection (D4). Bytes a receiver *persists or applies* cannot negotiate:
log entries, root commands, segments shipped by install, bundles, install pins, placement records
and the Data record inside stored fields. For these, a cluster-wide level decides what a writer
may emit.

**What each build declares.** Two constants in Xapiand (`src/cluster/levels.h`, new):

- `max_level`: the highest level whose bytes this build reads.
- `write_level`: the highest level it writes, which is the previous release's `max_level` (D2).

1.0 has `max_level = write_level = 1`. A release that adds a reader raises `max_level`. The release
after it raises `write_level`. One table maps each level to the write version of every replicated
format. At 1.0 it has one row.

**Where the level lives.**

- The *active level* is a field of Xapiand's cluster record, the root directory record's
  attributes (`src/cluster/tokens.cc:38`, `:74-75`, `:99-104` on the cluster branch), which raises its
  `record_version` from 2 to 3 before the release.
- Each node's `max_level` and `write_level` are fields of its admission record, the node record's
  attributes (`src/cluster/membership_admission.h:46-58`). That record gains a format byte (F10).

**Admission refuses.** Every process start is admitted by a root-leader command
(`membership_admission.h:72-76`; consensus `docs/mechanisms/hello.md`, "The boot check"). The
booting build presents its two levels:

- If `max_level < active`, the leader refuses with a reason the node reports before opening any
  group: `cluster level error: the cluster is at level A; this build reads levels up to M; run a
  release that reads level A (nothing was changed)`.
- Otherwise the leader records both levels in the admission record.

A joiner is checked the same way. Under D2, rollback by one release always passes this check,
because K's `max_level` is at least K+1's `write_level`.

**Raises are automatic and monotonic.** The root leader raises the active level to the minimum
`write_level` over every node record that is not retired, whenever that minimum is above the
active level. It writes the directory record with the expected version it read.

Every node change rewrites the directory record (strata `docs/mechanisms/placement-root.md:76`;
`include/strata/placement/root.hh:291`, `:306` set `directory_version` from it). So the raise
conflicts with any join, admission or node update committed after its read, and the leader
re-reads. The invariant "every non-retired member's `max_level` ≥ active" therefore holds at every
committed version of `D`. The level is never lowered. A node that is down still counts by its
record, so the level waits for it, or for its removal.

**Writers.** Each node writes at `min(active it knows, write_level)`. A node that has not yet
heard of a raise writes lower, which is always readable. Library writers take their write version
from the host:

- strata: segment version and structure bits, group command, bundle, install pin, placement
  records and commands.
- consensus: the replicated entry encodings, request R2.
- Xapiand: its own replicated formats, through the level table.

A library change that writes a new replicated version brings that knob with it. 1.0 needs only the
level's storage, admission and raise.

**Readers keep refusing.** The level makes D1's refusal unreachable in a correct cluster. The
refusal makes a bug visible instead of divergent (D5).

*Alternatives.*

- An operator-set level (Kafka's `metadata.version`, CockroachDB's finalization) lost: D2 already
  gives a one-release rollback after any raise, so a manual step buys nothing.
- A level owned by strata's root (a field of `D` or `S`) lost: the level gates Xapiand's own
  formats too, and admission is Xapiand's (M1). strata, as a library, takes write versions from
  its host, as journal and consensus do from Detent.
- Advertising the level in `keepalive` (the audit's F7 sketch) lost: the admission record is
  durable and is already read where the decision is made.
- Skipping the level and relying on the one-release skew rule lost: the skew rule alone lets a
  skip upgrade, or a stale node rejoining after two releases, meet bytes it cannot read.

### D4. The wire negotiates per connection

The wire needs no level, because each connection negotiates:

- The node hello carries `wire_min..wire_max` and `rpc_min..rpc_max`, and a disjoint wire range is
  refused (consensus `node_hello.h:27-28`, `:143-150`).
- The RPC lane runs at `min(max_a, max_b)` (`:154-157`).
- Xapiand's service carries a version per call, and a server outside its range answers
  `version_refused` with its range (`src/cluster/rpc.h:61-66`, `:76` on the cluster branch).

The rule for every wire message after 1.0: a change raises the range's `max`, and the build keeps
encoding and decoding every version down to 1.0's for the major.

## Findings: mechanism, files, test, when

"Before" means it lands before the release, and before `format-freeze`. "Constraint" binds later
work and needs no code at 1.0 beyond what the row says. The tests are defined under Tests.

| F | Mechanism or constraint | Repository: files | Test | When |
|---|---|---|---|---|
| F1 | strata's formats get release numbers. `format::min_read_version`, the files family's version, and every other strata format's `min_read` are 1.0's numbers for the whole major (D1). Later changes add kinds or bits and keep every decoder back to 1.0 (D2), and a replicated one writes under D3. The rule replaces strata `docs/PLAN.md:22-25`'s N − 1 for the major. format-freeze's "pre-freeze with an upgrade path" option is allowed only for a path that reads in place. Xapiand pins the strata that has them. | strata: `include/strata/core/format.hh`, `include/strata/core/files.hh`, `include/strata/core/manifest_log.hh`, `docs/PLAN.md`, `tests/compat/**`. Xapiand: `CMakeLists.txt` pin | T1 (segment, manifest log), T3 | Before |
| F2 | Turn log: `RFTW` is the family and `0002` the version (D1). A sector that passes its CRC (the CRC covers the segment number, so it is the current one), with a matching identity, the `RFTW` family and an unknown version, is unsupported before recovery writes anything, never a gap. A malformed header under a known version on a current sector is corrupt (R1 asks journal's owner to confirm, against `gap(true, ...)` at :467-469). Decoders are kept for the major. rocksdb-parity's tasks 3, 5 and 14 land later as versions 3 and up, under D2. The lead reconciles rocksdb-parity's landed record with the code (absent at `c0e0e75`). | journal (Detent's): `include/journal/turn_log_format.h:110`, `:448-453`, `:467-469`, its tests. Xapiand: pin | T2 (turn log), T4 | Before (R1) |
| F3 | journal-append-one-barrier is in Xapiand's journal pin before the release (Detent D208 Q3b lands it before Detent's tag), so 1.0's turn log is already one-barrier and no rollback truncates. The pin bump runs with its found-put and crash-loop checks on a branch, and `format-freeze` follows it. | Xapiand: `CMakeLists.txt` (journal, consensus, strata pins) | the cluster suite at the bumped pin, T3 | Before |
| F4 | Data record: header byte `0x11` is version 1. A header byte that is not `0x11`, or a locator type that is not one of the six (`src/database/data.cc:329-347`), is unsupported. Any other parse failure is a named corrupt error. Neither ever clears the locators (`data.cc:411-447` clears them today). The v1 decoder is kept for the major. A new version writes under D2 and D3, since the record is replicated inside stored fields. | Xapiand: `src/database/data.h:39-44`, `src/database/data.cc`, `tests/` | T1 (Data record), T2 (future header and future locator type answer the error through GET) | Before |
| F5 | The owner's: Q1 | Xapiand (if (1)): schema metadata, `src/stopper.cc` | T1 (marker) | Before, if (1) |
| F6 | The hello: settled under "Settled from code". | consensus: `include/consensus/transport/node_hello.h`, `docs/mechanisms/hello.md`, tests (R2). strata: `docs/design/peer-transport.md` D6 note | T2 (hello), T4 | Before (R2) |
| F7 | The cluster level (D3). | Xapiand: `src/cluster/levels.h` (new), `src/cluster/tokens.{h,cc}`, `src/cluster/membership_admission.{h,cc}`, `src/cluster/membership_root.cc`, `tests/` | T2 (admission refusal), T4 | Before |
| F8 | Unknown root or group commands fence: settled under "Settled from code". | strata: `include/strata/placement/records.hh`, `include/strata/placement/root.hh`. Xapiand: `src/database/command.cc` | T2 (root, shard) | Before |
| F9 | Id routing is frozen: settled under "Settled from code". | Xapiand: `src/database/handler.{h,cc}`, `src/database/utils.cc`, `tests/` | T5 | Before (golden vectors); constraint (table) |
| F10 | Every single-version decoder follows D1 and is kept for the major. The list is under "Records". | strata, Xapiand: listed there | T1 and T2 per record | Before |
| F11 | `format-freeze` comes after every release quest that changes bytes: the implementation quests below; indexing-restructure (S3 locators, O1); strata-parallel-ingest, if it takes option (a); clean-close (D186's journal table record); the journal and consensus pin bump with append-one-barrier and consensus-peers-spki; and consensus-append-answer-overlap and consensus-completion-asio if either changes rpc-lane or DTC2 bytes (msg-984). A quest that may slip takes a form with no byte change, or lands later under D2 and D3. | lead: `campaign set format-freeze after=...` | none: an ordering | Before |
| F12 | The owner's: Q2 | Xapiand | indexing-restructure's | Before |
| F13 | The owner's: Q3 | Xapiand | T2 (if refused: `_ngram: true` answers 400) | Before |
| F14 | phase5 constraint: new grammar only under new parser flags, or where today's parse answers 400. New analyzers and languages only under new names. Default tokenizers, served stemmers and built-in stopword lists are frozen at 1.0, unless Q1 (1) gives them a marker value. relevance-feedback is a new parameter. | `quests/phase5.md` (the lead copies it in) | phase5's: each change keeps a 1.0 query and analysis corpus byte-identical (T1's corpus) | Constraint |
| F15 | The owner's: Q4 | Xapiand: config and aliases | T6 | Before |
| F16 | Journals replay across versions: settled under "Settled from code". | journal, consensus (R1, R2); Xapiand: `src/database/replica_list.cc` | T1 (each journal), T3 | Before (version fields), then constraint |
| F17 | API tokens arrive opt-in for the whole major. Authentication stays off by default, and the loopback and the 0600 socket stay token-free. Tokens change the cluster record, so their writer waits for D3's level. | `quests/` for D154, D157, D159 | the token quest's: an unconfigured node answers as 1.0 did | Constraint |
| F18 | The owner's: Q5 | strata `docs/PLAN.md` Track D | track-d's | Constraint |
| F19 | JSON versus MessagePack integer typing is settled before the release, by the hunt row's parity check against v0.4.0, then inference is frozen: a later change to inferred types is a new schema keyword. | Kronuz/msgpack, Xapiand schema (the hunt row's) | the row's parity test, kept in the suite | Before |
| F20 | Any later blob store reads 1.0's `DataStorage` volumes in place, or migrates them online. It never needs a reindex. | `quests/track-d.md` A8 | T1 (a `DataStorage` volume fixture) | Constraint |

The audit's nits, folded in:

- N2: defaults that bound requests only widen within the major.
- N3: release A5 sets `PACKAGE_VERSION` to 1.0.0 (`CMakeLists.txt:36` says `1.0.0-alpha.10`).
- N5: `unsupported_index` and every D1 unsupported error map to one named error and status before
  the release, so the status never changes later. This is the Xapiand quest's.
- N6: consensus-peers-spki's `key_pin` changes no Xapiand byte (msg-984; see R2).
- N4 is the owner's optional question Q6.

### Records (F10)

| Record | Today | At 1.0 |
|---|---|---|
| strata group command | `command.hh:54` v1; unknown kind or version is `unsupported_index` (`:207`) | already D1; keep v1 |
| group bundle | magic `STGBND\0\2`, any mismatch `corrupt_bundle` (`bundle.hh:53`, `:121`) | family `STGBND`, version u16: unknown version unsupported |
| install pin | `STGINS\0\1`, `corrupt_pin` (`install.hh:77`, `:304`) | the same split |
| re-found marker | `STRF` + version 1; an unknown version is `corrupt_refound_marker` (`refound_marker.hh:53-54`, `:114-115`) | unknown version unsupported |
| placement records and root commands | `record_format` 1 and 2; unknown is `corrupt_record` (`records.hh:45`, `:62`, `:271`, `:395`, `:538`) | unknown format, write kind or key family unsupported (F8) |
| Xapiand shard command | `VERSION` 1; unknown is `errc::corrupt` (`src/database/command.cc:51`, `:320-322`, `:350`) | unknown version or kind unsupported (F8) |
| Xapiand cluster record | `record_version` 2, exact, as a `runtime_error` (`src/cluster/tokens.cc:38`, `:99-104`) | version 3 with the level (D3); unknown unsupported |
| admission record | four u64s, no version; short reads as none; a decode and re-encode drops trailing bytes (`membership_admission.cc:38-47`; `membership_root.cc:770-778`) | a format byte, then the fields and both levels; unknown unsupported. Never "trailing bytes ignored", since an older node's rewrite would drop them |
| replica list | journal identity `XRPL` 2; another format throws `Damaged` with "`xapiand replicas rebuild`" (`src/database/replica_list.cc:48`, `:349-355`) | identity family `XRPL` with a version window: older versions read and are rewritten at the next checkpoint; newer ones unsupported. `rebuild` stays for damage |
| node-state files | plain text, some CRC-sealed, unversioned (`identity.cc:113-402`, per the audit; not re-read here) | format-freeze A1 lists each one with its rule. A change is two-step, or adds a new file |

## Settled from code

### F6. The hello: DTHL0003 stays, and extensions are frames

`read_hello` reads exactly `node_hello_size` (180) bytes, then the stream carries frames
(consensus `include/consensus/transport/connection.h:136-143`). A 1.0 reader therefore cannot skip
a longer hello. It would read the extension as a frame length.

Accepting a hello of 180 bytes or more (the audit's option b) is impossible without changing 1.0's
reader to read a length first. That is a new hello, which is how strata's own design shaped it:
`DTHL0002` with a length at offset 8 (`docs/design/peer-transport.md:548-549`, PT-R4). consensus
built the fixed 180 bytes instead.

Settled:

1. `DTHL0003` and its 180 bytes are permanent for the major, every field included. The version
   range a later release needs is already there: `wire_min..wire_max` and `rpc_min..rpc_max`
   (`node_hello.h:27-28`, `:86-89`).
2. Flag bits stay reserved: `decode_node_hello` refuses them (`:107-108`), and the dialer sends
   first, so it cannot know whether its peer reads a new bit.
3. Anything a later release adds to the handshake goes in a frame sent after the hellos, and only
   when the negotiated wire version is at least the one that defines it.
4. consensus adds `negotiate_wire` beside `negotiate_rpc` (`:154-157`), and `Link` keeps the
   result as it keeps `rpc` (`links.h:497`). 1.0 negotiates 1 with everyone, and a later release
   encodes each frame at the link's version.
5. The decoder reads `DTHL` and the four digits separately. A version other than 3 is refused as
   unsupported, naming it ("node hello version 4; this build speaks 3"), not as
   `Corruption("not DTHL0003")` (`:99-100`).

consensus-peers-spki (`6a6f679`, msg-984) leaves `node_hello.h` unchanged against `f6bc2785`, so
none of this moves. It does change DTC2's Append request (+32 bytes) and Append response (+8),
at wire version 1 (`include/consensus/transport/codec.h`, `control_frame_bound` 76 → 108). That is
free before 1.0, and after 1.0 it is exactly what rule 3 and R2 govern. strata's peer-transport
D6 and PT-R4 are amended to match: a note in strata's quest.

### F7. The level and how it is raised

D3 settles it.

- **Starting value.** 1.0 writes `level = 1` in the cluster record at bootstrap. Every 1.0 build
  has `max_level = write_level = 1`.
- **Raise.** Raised only by the root leader, to the minimum `write_level` over non-retired node
  records. The write carries the directory record's expected version, and every join, admission
  and node update rewrites that record, so a raise and a change of membership never both commit
  on the same read.
- **Refusal.** A build below the active level is refused at admission, before it opens a group,
  with a message that names both levels.
- **Rollback.** A one-release rollback passes the check by construction (D2).
- **Test (T2).** A node built with `max_level = 1` is refused against a cluster record at level 2,
  and its directory is unchanged.
- **Mixed-version test (T4).** Two nodes at `write_level = 2` and one at 1 keep the level at 1 and
  write level-1 bytes. Once the third upgrades, the level becomes 2.

The implementing quest also writes the raise as an executable model: raise, join, admission and
rollback interleaved, with the invariant `min max_level ≥ active` at every committed directory
version. It is submitted as a job, as the design method asks of a protocol.

### F8. Unknown commands fence, never no-op

The root's `transaction()` turns any `decode_command` failure into an `invalid` transaction that
writes nothing (strata `include/strata/placement/root.hh:43-55`). `decode_command` refuses an
unknown command format, an unknown write kind, an unknown key family and any value its key's
decoder rejects, all as `corrupt_record` (`records.hh:534-560`). So a newer command applies on new
replicas and is a no-op on old ones.

Settled:

1. strata adds `unsupported_record`, which is not a `corrupt_record`. `decode_command` and the
   record decoders throw it for D1's unknown cases: format, write kind, key family, record format.
   `corrupt_record` keeps malformed bytes of a known version, which still answer `invalid`.
2. `root::transaction` rethrows `unsupported_record`. The group's apply loop fences on any
   exception that `damage()` does not claim (`include/strata/group/group.hh:929-937`;
   `include/strata/group/repair.hh:43-56` claims only `corrupt_index`, `corrupt_segment`,
   `file_set_damage` and `replica_damaged`). So the replica stops at that entry: it is neither
   marked damaged nor repaired.
3. `fence_local` keeps the running item (group.hh:944), so the applied index does not pass the
   entry. A restart with a build that reads it applies it.
4. The proposer's overlay (`root.hh:114-121`) skips a pending command it cannot decode. It keeps
   skipping `corrupt_record`, and refuses to propose over an `unsupported_record` (a conflict), so
   it never predicts past a command it cannot read.
5. Shard groups already fence: `decode_entry` throws `engine::Error(errc::corrupt)`
   (`src/database/command.cc:131-135`, `:320-322`, `:350`), which `damage()` does not claim. The
   Xapiand quest renames these cases to an unsupported error, so they can never be routed to
   repair, and keeps `corrupt` for bad bytes of version 1.

Test (T2): a replica whose decoder knows command format 1 is given a format-2 root command. It
fences at that index; its root state and applied index are unchanged; no `invalid` answer reaches
the proposer; after a restart with a decoder that knows format 2 it applies the command and matches
its peers. The same test runs for a shard command of version 2.

### F9. The id-routing table

The routing functions today (cluster branch):

- `id_bucket`: `(N − 1) % ID_BUCKETS` for a numeric id N, else `key_placement_hash(key) %
  ID_BUCKETS` (`src/database/handler.cc:162-169`).
- `bucket_shard(b, n) = b % n` (`:173-176`). `next_auto_id` steps by it (`:186-195`).
- `ID_BUCKETS = 1024` (`handler.h:95`).
- `key_placement_hash(key) = fnv1ah64(DOCUMENT_ID_TERM_PREFIX + key)` (`src/database/utils.cc:92-98`).

Today's tests check these functions against themselves (`tests/test_node.cc:3536-3600`), so a
change to the hash, the prefix or the Kronuz/hashes pin would pass them.

Settled:

1. All four are frozen at 1.0: `ID_BUCKETS`, `DOCUMENT_ID_TERM_PREFIX`, fnv1ah64 and the modulo.
   T5 pins them with golden literals: numeric and string ids, to bucket, to shard for n = 1, 2, 3,
   5 and 1024.
2. A later per-index bucket table lives in the index's namespace attributes. When the table is
   absent, the computed default `bucket % n_shards` applies, so 1.0 indexes route unchanged.
   `id_shard` and `next_auto_id` read the table through one function.
3. The table's writer waits for D3's level. A split keeps each bucket's shard, or moves whole
   buckets under the namespace record's version, as track-d D4 designs.

### F16. Journals replay across versions; there is no stamp

The cluster-release row assumes "a journal drains at a clean upgrade"
(`docs/design/cluster-release.md:554` on the cluster branch). The code says otherwise:

- consensus closes a group into the host's table only when "its last record is a checkpoint
  covering every batch"; a fenced row, or one with records after its checkpoint, "is released, its
  records durable in the log" (consensus `docs/DRIVER.md:191`).
- A crash or power cut leaves every unclosed group's records.

So a later build meets 1.0's journal records whenever an upgrade follows anything but a perfect
close.

Settled: forward, every journal replays every version in its window, which starts at 1.0's for the
major. That covers the turn log (F2), consensus storage (whose `RFTINIT1`/`RFTINIT2` and batch
magics already coexist: `include/consensus/storage.h:41-48`), the replica list's journal and
strata's manifest log. Backward, D2's two steps apply, and past the window the format's own
version refuses before recovery writes anything (D1). Xapiand has no host storage stamp, and it
needs none (D2).

"Restart 1.0 to drain" is not offered. It fails exactly when the old binary cannot run, and it
turns an upgrade into an operator procedure. The cluster-release.md row is corrected by the
Xapiand quest.

## Owner's decisions (A5)

These are open. Each has options and a recommendation, and none is decided here.

**Q1 (F5). Value encoding and analysis.** The release ships with nothing per index that names its
value encoding or its analyzers' versions. D87 and sortable-encoding D8 ruled "no marker before
release" (`docs/design/sortable-encoding.md:159`). Stopword lists are the one guarded case, and
their D137 fingerprint refuses the index outright (`src/stopper.cc:181-194`). The options:

1. Record a marker per index at 1.0: an encoding version, and a version per analyzer
   (tokenizer, stemmer, stopword list), generalizing D137's fingerprint. A later fix ships as a new
   marker value, and the build keeps serving the old value to indexes that recorded it.
2. Freeze the encoding and every built-in analyzer at 1.0, so new behavior arrives only under new
   names (F14).
3. Accept that such fixes wait for a major.

**Recommend (1)**: D137 already pays for the fingerprint, and (2) freezes known bugs, such as
phase5's stemmer alignment, for the whole major.

**Q2 (F12). indexing-restructure's O1 and O2.**

- O1: (a) stop storing `_version`, which moves it to the end of reads, dumps and exports and is
  additive on disk; or (b) keep it.
- O2: decide now; or later only as an opt-in parameter (such as `refresh=false` on RESTORE) that
  keeps today's guarantee that a RESTORE answer means its documents are searchable.

**Recommend deciding O1 before the release, and O2 now or as opt-in only.** Narrowing the RESTORE
guarantee by default after 1.0 is a break.

**Q3 (F13). `_ngram`.** It is documented ("Index character n-grams of the words",
`site/.../text-type.md:191`) and stored (`src/database/schema/feed.cc:183-190`), but term
generation gets only `cjk_ngram` (`src/database/schema/value.cc:528-578`). The options:

1. Build n-grams on `_ngram` before the release.
2. Answer 400 to `_ngram: true` at the release, so D48's #14 can arrive later, additively.
3. Keep it a documented no-op and add #14 later under a new name.
4. Keep it, and #14 waits for a major.

**Recommend (2)**: the first release defines the baseline, so refusing now narrows nothing a
release promised, and it frees the name.

**Q4 (F15). The `XAPIAND_*` aliases after the rename.** The options:

1. Keep the `XAPIAND_*` names and the old binary name for the whole major.
2. Drop them at the release.
3. Announce their removal for the next major.

**Recommend (1)**, with a deprecation note in the docs. (3) is (1) plus the announcement.

**Q5 (F18). Multicast discovery under track-d's gossip.** The options:

1. Gossip runs beside multicast seeds and replaces only liveness, as cluster-release.md section 4
   already says.
2. Drop multicast before the release.
3. Remove it at the next major.

**Recommend (1)**: D141's zero-flag LAN setup stays, and gossip is additive.

**Q6 (N4, optional). Unknown URL parameters** are ignored today (`src/server/search_views.cc:2264-2449`;
D40). The options:

1. Refuse them at the release, so a parameter added later is never silently ignored by an older
   server.
2. Keep ignoring them.

**Recommend (1)** if the owner wants strict clients, otherwise (2). The release is the only point
where (1) is free.

## Tests

The fixtures live in each repository's `tests/compat/`, written by the release candidate's build,
in the shape of Detent's D9.

- **T1. N-1 reader per format.** A 1.0 fixture of each format, read by every later build's suite
  with values checked: strata segments of every structure bit the release writes, the manifest log,
  the bundle, install pin, re-found marker, placement records and root commands; the turn log and
  consensus storage (journal's and consensus's suites, R1 and R2); the Data record, cluster record,
  admission record, replica list, shard command and a `DataStorage` volume (Xapiand). At release 1
  every case runs head against head, so release 2's candidate inherits a working test.
- **T2. A refusal test per unknown version or kind.** For each format, a fixture with its version
  above `max_read`, or with an unknown kind, and with a valid CRC where the format has one. The
  reader answers the named unsupported error. A file-backed format leaves its directory
  byte-identical (a tree hash before and after). The cases:
  - segment structure bit and version;
  - manifest log version;
  - turn-log `RFTW0003` (not a gap);
  - bundle, pin and marker;
  - root command format 2, the F8 test;
  - shard command version 2;
  - Data record header and locator type;
  - cluster record v4 and admission format;
  - replica-list identity;
  - hello `DTHL0004`;
  - a node below the active level, the F7 test.
- **T3. The cross-version job.** `tests/compat/cross_version.sh PREV HEAD`, submitted with
  `--ref PREV=<tag>`, as Detent's D9 does:
  - forward: HEAD on PREV's fixtures and a PREV node directory left by a kill -9 mid-ingest, the
    F16 case, reaches the same state;
  - backward: PREV on HEAD's fixtures, the one-release rollback, reaches the same state or refuses
    by name with the directory unchanged;
  - no acknowledged write is lost in either direction.
- **T4. The mixed-version cluster test.** Three nodes, two at HEAD and one at PREV, in a rolling
  upgrade under ingest:
  - the links negotiate (F6);
  - the level stays at the minimum `write_level` (F7);
  - every replica commits the same entries and the same documents, with no fence;
  - the last upgrade raises the level;
  - a PREV-1 node is then refused at admission, naming both levels.

  At release 1, PREV is HEAD with `write_level` forced lower through a test-only build option.
- **T5. Golden routing vectors** (F9).
- **T6.** Config parsing of every documented `XAPIAND_*` name, if Q4 keeps them.

## Implementation

One quest per repository. Every one lands before `format-freeze`, and `format-freeze`'s A1 lists
each format's window from them.

| Quest | Repository | File set | Covers | Order |
|---|---|---|---|---|
| compat-strata | Kronuz/strata | `include/strata/core/format.hh`, `files.hh`, `manifest_log.hh`, `include/strata/group/bundle.hh`, `install.hh`, `refound_marker.hh`, `include/strata/placement/records.hh`, `root.hh`, `tests/compat/**`, `docs/PLAN.md` (the window line), `docs/design/peer-transport.md` (D6 note), `docs/mechanisms/compatibility.md` (new) | F1, F8 strata side, F10 strata records, T1 and T2 for strata | First; its release numbers are set with format-freeze A3's numbering |
| compat-journal (Detent's, R1) | Kronuz/journal | `include/journal/turn_log_format.h`, its tests and docs | F2, F16 turn log | Parallel; Xapiand's pin moves with F3's |
| compat-consensus (Detent's, R2) | Kronuz/consensus | `include/consensus/transport/node_hello.h`, `links.h`, `docs/mechanisms/hello.md`, the replicated-entry encoders, tests | F6, F16 storage, the write-version knob | Parallel |
| compat-xapiand | Xapiand | `src/cluster/levels.h` (new), `src/cluster/tokens.{h,cc}`, `src/cluster/membership_admission.{h,cc}`, `src/cluster/membership_root.cc`, `src/database/data.{h,cc}`, `src/database/command.cc`, `src/database/replica_list.cc`, `src/database/handler.{h,cc}` (comments only), the unsupported error mapping (N5), `tests/compat/**`, `tests/test_routing_golden.cc` (new), `docs/design/cluster-release.md` (the F16 row), `CMakeLists.txt` (pins) | F4, F7, F8 Xapiand side, F9, F10 Xapiand records, F16, N5, T3, T4, T5 | After cluster lands (it holds `src/cluster/**`) and after compat-strata; the pins come with compat-journal, compat-consensus and F3 |

These are not quests, but they also come before `format-freeze`:

- The constraint rows: F14, F17, F18 and F20, copied into their quest files by the lead.
- F11's ordering.
- F19's hunt row.
- The owner's Q1-Q5.

## Requests to Detent's lead

**R1, Kronuz/journal (F2, F3, F16).**

> Xapiand's D202 is your D209. For the turn log, Xapiand asks for the following:
>
> 1. Read `RFTW0002` as family `RFTW`, version 2. A current sector (CRC good, identity and
>    segment matching) whose family matches and whose version is outside the build's window is
>    refused as a named "unsupported" error, naming the version and the window, before recovery
>    writes or truncates anything. Today it reads as a gap (`turn_log_format.h:448-453`), so a
>    newer format looks like lost data.
> 2. Within a known version, decide whether a nonzero reserved byte or an unknown fragment type on
>    a current sector is damage. Today it is a gap (`:467-469`). We think it is damage, because the
>    CRC excludes a tear.
> 3. Keep every decoder from release 1's version for the major. Any later change to stored bytes,
>    or to how recovery interprets them (rocksdb-parity tasks 3, 5 and 14; durability modes), raises
>    the version under your D5's two steps.
>
> Xapiand has no host storage stamp, so for us the turn log's own version is the stamp: please
> don't take D5's "bump `storage_format`" route for journal changes that Xapiand pins.
> journal-append-one-barrier before your tag (D208 Q3b) suits us: Xapiand will pin it before its
> release. A test with an `RFTW0003` sector would prove it: unsupported, and the directory
> byte-identical.

**R2, Kronuz/consensus (F6, F7, F16).**

> Xapiand's D202 is your D209. For consensus, Xapiand asks for the following:
>
> 1. Declare `DTHL0003` and its 180 bytes permanent for the major. `read_hello` reads exactly 180
>    bytes (`connection.h:136-143`), so no later hello can be longer. Flag bits stay reserved, and
>    later handshake data goes in a frame after the hellos, sent only at a negotiated wire version
>    that defines it.
> 2. Add `negotiate_wire` beside `negotiate_rpc` and keep it on `Link`, as `rpc` is kept.
> 3. Decode `DTHL` and the version digits separately, so a `DTHL0004` is refused as an
>    unsupported hello version and not as `Corruption`.
> 4. After release 1, any DTC2 or rpc-lane byte change raises `wire_max` or `rpc_max`, and the
>    build keeps every older encoder and decoder for the major. consensus-peers-spki (`6a6f679`)
>    grows Append and AppendResponse at wire version 1; that is fine before the tag, and from then
>    on it is the case this rule covers. The same goes for consensus-append-answer-overlap and
>    consensus-completion-asio, if they change rpc-lane bytes.
> 5. Replicated entry encodings that consensus authors (Configuration and membership entries)
>    take their write version from the host, defaulting to current. Xapiand gates them by its
>    cluster level, since a rolling upgrade cannot coordinate a restart of every voter.
> 6. Storage keeps every magic from release 1 (`storage.h:41-48` already keeps v1 and v2), and an
>    unknown magic is refused as unsupported.
>
> Tests: a 1.0 node links to a peer with wire range 1-2 at version 1, and refuses a disjoint range
> and `DTHL0004` by name. `key_pin` changes nothing in Xapiand's bytes (Xapiand pins by key pin
> already: `src/cluster/node.cc:87`).
