# memory-floor: where Xapiand on strata's load peak is allocated

> Status: CURRENT (2026-12-16). The attribution (quest `memory-floor` A1) on macOS, at the commits speed-floor's
> dry run measured, and A2's first two fixes (sites 1 and 4) measured against it; the other sites are proposals.
> Re-measured after indexing-restructure (2026-12-21, quest `memory-floor-wiki`): C-wiki at 1.13 of X, the cause in
> `handler.cc`'s pending bound and `prepared` copy; see "At master after indexing-restructure".

## What ran

- **S**: Xapiand on strata, Xapiand:8ee236019 (`src/` equal to master Xapiand:a5bbdf111). **X**: v1.0.0-alpha.11,
  Xapiand:cfc2a5b80. Both are speed-floor's Release binaries (AppleClang, x86_64, no debug info; job
  261208-130551-f9771e and 261208-130549-06e894), so sites are named by symbol and placed at file:line by reading the
  source at those commits.
- **Workload**: speed-floor's load, unchanged: `harness/closing_floor.py run` at Xapiand:37f4fec42 over the closing
  harness at Xapiand:ec4e6d937, `--processors 4 --shards 1`, 4 senders of 1,000-document RESTORE batches, C-logs'
  first 200,000 lines and C-wiki's first 50,000 articles, X with `--solo`. No latency pass (`--runs 0`): the server
  starts, loads, settles its merges and stops.
- **Instrument**: a wrapper (`capture.py`) starts each arm's server in its own session and reads its
  `phys_footprint` (`proc_pid_rusage`, `RUSAGE_INFO_V4`, the number `footprint` and `vmmap` report) at 20 Hz
  (100 Hz in the snapshot rows), plus the kernel's lifetime maximum, and `vmmap --summary` at the harness's stop.
  For attribution the server runs under `MallocStackLogging=lite` (live allocations with their stacks); each time
  its footprint passes the last snapshot's by 12 MiB the wrapper stops it (`SIGSTOP`), takes `vmmap --summary` and
  `malloc_history -allBySize`, and resumes it. The stopped process makes the zone totals and the sites one
  instant. Sites are grouped by the program's innermost frames (`sites.py`) and by mechanism (`classes.py`).
  Scripts: the home's `.scratch/xapiand/memory-floor/` (`capture.py`, `run.sh`, `sites.py`, `classes.py`).
- **Host**: Intel Core i9-9980HK, 32 GiB, macOS 15.8.1, shared with other agents' light jobs.
- Full `MallocStackLogging=1` (every event, for `malloc_history -highWaterMark`) slowed S's requests to 15 s each
  and changed what the load holds at once; it was dropped (job 261208-152819-16f40c, cancelled).

## The peak, three rounds per corpus

Physical footprint peak (`vmmap`'s "Physical footprint (peak)", MiB), strict jobs 261208-153956-0e3494 and
261208-153958-55a5da (round 1, S first), 261208-161141-1b020f and 261208-161143-6becd3 (round 2, X first),
261208-161145-c57bb2 and 261208-161147-0eeb56 (round 3, S first):

| Corpus | S | X | S/X | When S peaks | When X peaks |
|---|---|---|---|---|---|
| C-logs 200,000 | 149.6, 145.8, 150.9 | 138.7, 139.1, 144.0 | 1.05-1.08 | 0.57-0.58 s after start | 18-21 s, mid-load |
| C-wiki 50,000 | 184.6, 179.1, 180.7 | 133.1, 137.2, 125.8 | 1.32-1.44 | 0.63-0.75 s after start | 4.1-4.7 s, the load's start |

1. **The dry run's X figure was early.** Speed-floor's 79.9 MB for X was the peak footprint `vmmap` reported at
   X's highest-RSS sample, which came before X's own peak; X's peak over the whole load is 126-144 MiB. S misses
   by 5-8% on C-logs and 32-44% on C-wiki, not by 87%.
2. **S's peak is one spike at the load's start.** The footprint goes from 10 MiB to 142-188 MiB in 50-150 ms,
   0.5 s after the server answers; it is under 100 MiB within 0.5 s (C-logs) and 1 s (C-wiki), and S's load
   ends at 35-45 MiB. X's C-logs footprint climbs through the load to its peak and ends at 114 MiB; its C-wiki
   footprint peaks at the start and runs at 76-88 MiB after it.
3. **The spike is live data, not allocator retention.** At every snapshot on the way up, the malloc zone's
   allocated bytes are at or above its dirty bytes (C-logs S, 9 snapshots: 61 of 42 MiB at the first, 174 of
   158 MiB at the last; the excess is the untouched second page of 8 KiB chunks). Fragmentation shows only in
   the troughs between bursts (C-logs S at 2.5 s: 8 MiB allocated in 58 MiB dirty), which macOS returns within
   about 2 s, as the plain timelines' fall shows.

## What the spike holds

Live allocations at S's highest snapshot against X's (jobs 261208-161853-d6231c C-logs and 261208-161856-65b737
C-wiki; MiB; each snapshot stopped the server, so the lite rows' footprint runs higher than the plain rows':
the composition is what the table reads, not the total):

| Mechanism | C-logs S | C-logs X | C-wiki S | C-wiki X |
|---|---|---|---|---|
| StrataDocument's reservations and growth | 51.1 | - | 62.6 | - |
| A msgpack zone per parsed object (`Request::append`) | 33.8 | 7.1 | 35.0 | 0 |
| A msgpack zone per other body (S: the admitted object's empty `prepared`; X: its prepare and wait queues) | 33.9 | 47.2 | 33.9 | 60.5 |
| `engine::Document`'s field table | 23.9 | - | 19.6 | - |
| msgpack's per-map key index (`_init_map`) | 13.3 | 0.1 | 9.0 | 0.0 |
| Xapian's document and inverter | - | 7.7 | - | 44.7 |
| Thread stacks and pools | 10.7 | 26.6 | 10.7 | 26.6 |
| strata's write buffer and flush | 3.4 | - | 9.5 | - |
| consensus and the turn log | 3.2 | - | 6.1 | - |
| X only: `Logging::add` and `ShardEndpoint::checkout` | 0.2 | 39.3 | 0.2 | 0.9 |
| Other | 13.3 | 5.2 | 22.1 | 7.1 |
| **Total live** | **186.8** | **133.2** | **208.8** | **139.9** |

S's snapshot holds 4,000 documents (12,000 parse allocations at three per object): the four requests' batches,
parsed and prepared at once. That is 48 KiB per C-logs document of 135 bytes of JSON, and 53 KiB per C-wiki
document of 1.1 KB.

### The sites

Ranked by the bytes S holds at the peak beyond X's equivalent. Lines are at Xapiand:8ee236019 unless a library is
named.

1. **StrataDocument's first reservations: 51.1 MiB (C-logs), 62.6 MiB (C-wiki).**
   `src/engine/strata/document.cc:239-240` (`intern`: `terms_.reserve(192)`, 192 terms of 32 B, and
   `bytes_.reserve(1024)`; 32.8 MB in 8,000 allocations on C-logs, 4 KiB average), `:351` (`field_of`:
   `fields_.reserve(64)`; 10.8 MB), `:284` (`push_position`: `nodes_.reserve(128)`; 6.1 MB). Mechanism: a
   per-document structure reserved at a fixed size on the document's first term, field and position, sized for a
   long article; a C-logs line has 10-20 terms, so about 12 KiB of its 13 KiB is reserve, and a C-wiki article
   outgrows the reserve and doubles (`intern` under `add_posting`, 39.9 MB in 10,570 allocations). Fix at the
   mechanism: no fixed first reservation; size the vectors from the field and term counts the schema's
   previous document had (a per-schema hint the prepare carries), or build each prepared document's terms into
   one arena per batch that the apply frees at once.
2. **An empty `prepared` MsgPack per admitted object: 33.9 MiB, both corpora.** `src/database/handler.cc:3492`
   (`take_one`: `run.push_back(Admitted{*idx, std::move(obj), {}, {}, {}})`) default-constructs
   `Admitted::prepared`, a `std::tuple<std::string, engine::Document, MsgPack>` (`handler.cc:2695`). The
   default `MsgPack` is a `MsgPack::Body` built from a nil object, which allocates its own `msgpack::zone` with an
   8 KiB first chunk (Kronuz/msgpack `msgpack.h:657`, `MSGPACK_ZONE_CHUNK_SIZE` 8192 at
   `msgpack/detail/cpp11_zone.hpp:22`), and the default `engine::Document` allocates a `StrataDocument`
   (`src/engine/document.cc:31`). 8.7 KiB per admitted object hold nothing until the prepare replaces them, and
   the run keeps every object of the batch. Fix at the mechanism: `prepared` as `std::optional`, built by the
   prepare (`prepare_plain`, `handler.cc:2827`), so admission allocates nothing.
3. **A msgpack zone per parsed object: 33.8-35.0 MiB.** `src/server/search_views.cc:3092`
   (`Request::append`, NDJSON: `objects.emplace_back(rdoc)`) builds each line's `MsgPack` through
   `Body(T&&)` (Kronuz/msgpack `msgpack.h:657`): one zone per object with an 8 KiB first chunk (8,704 B as
   malloc rounds it), 60 times a C-logs line's size. X parses the same way but holds fewer parsed objects at its
   peak (7.1 MiB). Fix at the mechanism: one zone per parsed chunk shared by its objects (the bodies already
   share a zone through `shared_ptr`), or a zone whose first chunk is sized from the source line; the second is a
   library change (Kronuz/msgpack), the first is in `Request::append`.
4. **`engine::Document`'s field table: 23.9 MiB (C-logs), 19.6 MiB (C-wiki).** `src/engine/document.cc:46-47`
   (`field`: `fields_.push_back(Field{std::string(name), kind, id})` and `field_ids_.emplace`) over
   `std::deque<Field>` and `std::unordered_map<std::string_view, std::uint32_t>` (`src/engine/document.h:188-189`):
   libc++'s deque takes a 4 KiB block on its first element, the map its buckets and a node per field, and each
   field name is copied. About 6 KiB per document for 8 fields. Fix at the mechanism: a flat vector of fields
   reserved to the schema's field count with names viewed from the schema (the field ids the host already
   numbers, `StrataDocument::field_of`'s `slot_`), and a linear lookup below a few dozen fields.
5. **msgpack's per-map key index: 13.3 MiB (C-logs), 9.0 MiB (C-wiki).** `src/database/handler.cc:290`
   (`document_id_of`: `body.find(ID_FIELD_NAME)`) is the first lookup on each parsed object, and `MsgPack::find`
   builds the map's key index (`MsgPack::_init_map`, Kronuz/msgpack), 15 allocations of 192 B per C-logs object,
   kept while the object lives. X does not look its objects up this way before its prepare. Fix at the mechanism:
   a linear key scan for small maps (a C-logs object has 8 keys) in the library, or the prepare reads `_id` with a
   scan that does not build the index.
6. **The bound on what one request holds: the multiplier of 1-5.** `src/database/handler.cc:3427-3470`
   (`apply_run`, from `:3427`) and `:3357` (`pull_round`): a RESTORE admits its whole batch into `run`, prepares every
   object on the work pool, and frees the run only after its writes (`run.clear()` in a chore). With four
   requests arriving together, all four batches are parsed and prepared before the first apply, so the peak is
   requests x batch size x per-object bytes; past the start the requests stagger and S holds a quarter of it.
   Fix at the mechanism: a cap on prepared-but-unwritten objects per request (prepare and pend in slices of the
   `PENDING_BYTES` the writes already use, `handler.cc:2821`), so the spike does not grow with the batch size a client chooses.

Fixes 1, 2 and 4 remove about 11, 8.7 and 6 KiB per held document (C-logs), about 100 MiB at the 4,000-document
spike; 3 and 5 another 11 KiB. Each is a per-document allocation that a 135-byte document pays at an
article's size. Fix 6 bounds the count instead, and stays useful whatever the per-document cost.

## A2: the fixes, measured

Each change measured against its parent on speed-floor's load, as above (`run.sh` plain, one S arm), with the three
binaries in one strict job and their order rotated each round, 3 rounds per corpus (job 261208-212522-3b5ded). The
binaries are Release builds with speed-floor's flags (`build3.sh`, `build.sh`, `ab.sh` and `ab_summary.py` in the home's
`.scratch/xapiand/memory-floor/`). Footprint is `vmmap`'s peak in MiB; docs/s is the harness's indexing rate.

| Corpus | Arm | Footprint peak | Median | docs/s | Median |
|---|---|---|---|---|---|
| C-logs | base, Xapiand:d6fc06a3d | 151.7, 146.1, 144.6 | 146.1 | 21,379, 22,424, 22,491 | 22,424 |
| C-logs | c1, Xapiand:515107216 | 116.6, 115.6, 116.0 | 116.0 | 21,391, 22,167, 21,880 | 21,880 |
| C-logs | c2, Xapiand:2f002d1c9 | 101.8, 105.5, 104.3 | 104.3 | 23,006, 22,992, 23,432 | 23,006 |
| C-wiki | base | 178.9, 183.0, 178.9 | 178.9 | 9,118, 9,103, 9,401 | 9,118 |
| C-wiki | c1 | 165.5, 166.2, 157.1 | 165.5 | 8,961, 9,044, 8,886 | 8,961 |
| C-wiki | c2 | 141.4, 149.5, 153.9 | 149.5 | 9,096, 9,307, 9,178 | 9,178 |

The noise band is an A/A of one binary (the head with both changes) in two arms, 3 rounds each (jobs
261208-182610-fa9282 and 261208-182611-5f1032): footprint peaks 99.1-104.5 MiB on C-logs (5%) and 142.2-159.8 on
C-wiki (12%), docs/s 22,829-23,167 (1.5%) and 9,001-9,361 (3.5%).

1. **c1, StrataDocument without fixed first reservations** (site 1): the document's vectors grow from what it adds.
   The footprint peak is 21% smaller on C-logs (146.1 to 116.0 MiB) and 7.5% smaller on C-wiki (178.9 to 165.5), each
   range clear of the other's. docs/s is 2.4% lower on C-logs and 1.7% lower on C-wiki: inside the A/A band, but on
   C-wiki c1's three rounds all sit below base's, so it is stated as a possible loss of up to 2%, which c2 recovers.
   C-wiki gains less because an article grows past the old reserve anyway; with doubling, a document of 257-384
   terms now holds 16 KiB of terms where the reserve's one doubling held 12 KiB.
2. **c2, `engine::Document`'s field table as a flat vector** (site 4): the deque and hash map become a vector found by
   comparing names up to 16 fields and by an open-addressing table of ids past that. The footprint peak is 10% smaller
   on C-logs (116.0 to 104.3 MiB) and 9.7% smaller on C-wiki (165.5 to 149.5), and docs/s is 5.1% and 2.4% higher.
3. **Both**: the peak is 29% smaller on C-logs (146.1 to 104.3 MiB) and 16% smaller on C-wiki (178.9 to 149.5), and
   docs/s is 2.6% and 0.7% higher, within the band. Against X's peaks from the A1 rows (138.7-144.0 MiB C-logs,
   125.8-137.2 C-wiki, same binary, other jobs): S/X is about 0.73 on C-logs and 1.03-1.22 on C-wiki. C-logs now meets
   the target; C-wiki misses by up to 22%.

`tests/test_memory_floor.cc` bounds both: a log line's StrataDocument holds 1,856 bytes (at most 4,096; about 11 KiB
with the reserves), and Document's own field table 256 bytes (at most 512; about 4.5 KiB with the deque and map).

What is left at C-wiki's peak is sites 2, 3, 5 and 6, all in `handler.cc` and `search_views.cc` (cluster's until it
lands) or Kronuz/msgpack. One more fix for StrataDocument fits inside its files: sizing its vectors exactly once the
document is built, which needs the handler to say when that is. Two field tables per document (Document's and
StrataDocument's, each copying the names) are one mechanism twice; merging them is a seam change, not done here.

## At master after cluster, and the msgpack zone

Measured at Xapiand:9679ebbe1 (cluster landed, c1 and c2 in), Release with LTO as before, against the same X binary.

### S against X

Plain load, S and X in one job, S first in odd rounds (jobs 261216-130305-407011 C-logs, 261216-130335-87bb4e
C-wiki; footprint peak in MiB):

| Corpus | S | X | S/X (medians) |
|---|---|---|---|
| C-logs 200,000 | 99.5, 102.7, 101.3 | 141.8, 133.5, 130.9 | 0.76 |
| C-wiki 50,000 | 160.2, 153.6, 146.4 | 131.9, 131.3, 128.6 | 1.17 |

C-logs meets the target; C-wiki misses by 17%. S's docs/s medians (14,011 and 6,330) ran far below its December 8
rows (22,424 and 9,118), and X's C-wiki rounds spread from 1,071 to 2,295, on a host at load 72 of 16 CPUs with its
CPU speed limit at 94%: rates here compare arms within one job, never across jobs.

### What the start's spike holds now

Lite snapshot rows at master (261216-130337-cacc01 C-logs from 80 MiB, 261216-130338-f6cab4 C-wiki from 110 MiB;
`sites.py`, live MB at the highest snapshot):

| Site | C-logs | C-wiki |
|---|---|---|
| A msgpack zone per parsed object (`Request::append`, site 3) | 35.5 | 35.0 |
| The admitted object's default `prepared` tuple (`take_one`, site 2): its MsgPack's zone and its native document | 34.7 | 34.4 |
| StrataDocument's term table growing (`intern` under `add_posting` and `add_term`) | 3.1 | 26.3 |
| msgpack's per-map key index (`_init_map` from `document_id_of`, site 5) | 5.3 | 8.8 |
| Thread stacks | 8.6 | 8.6 |

Sites 2 and 3 are the same allocation: `msgpack::zone` mallocs its first chunk, 8 KiB, when it is constructed
(Kronuz/msgpack `cpp11_zone.hpp`, `chunk_list(size_t)`; unchanged on msgpack main 38e58a0). A MsgPack that holds
nil or a scalar never allocates from its zone and still holds 8.2 KiB, and a 135-byte parsed line holds the same.

### The zone's first chunk, deferred: a probe

A prototype (Kronuz/msgpack 1e9aaaf, the pin, plus `ecced94` on a scratch branch) takes the first chunk at the first
allocation, 512 bytes, and doubles each next one up to 8 KiB. Its library suite passes under ASan and UBSan. On
C-logs against the same commit's pin (job 261216-134937-8c4783, 3 rounds rotated):

| Arm | Footprint peak | Median | When the peak came | Footprint at the end |
|---|---|---|---|---|
| pin | 103.3, 106.8, 100.5 | 103.3 | 1.8-2.3 s, the start's spike | 30-45 MiB |
| lazy, 512 B doubling | 100.9, 103.0, 109.8 | 103.0 | 13.2-13.6 s, late in the load | 89-94 MiB |

The spike fell (footprint at 2 s: 58-75 MiB against 68-95), but the footprint then climbed through the load: at its
end `vmmap` counts 9.8 MB allocated and 75.6 MB of dirty free space in the malloc zones (89%), where the pin's run
has 10.0 MB and 15.7 MB (62%). Small chunks of 0.5-4 KiB, freed among longer-lived blocks of the same size classes,
stay dirty; the 8 KiB chunks did not. As a change it trades the spike for a plateau of the same height: not a fix.

A second variant (`d14c3b2`) defers the first chunk to the first allocation at today's 8 KiB, so a nil or scalar
MsgPack holds none. Three arms in one job, rotated (261216-145503-451232 C-logs, 261216-145506-5c39e9 C-wiki; footprint
peak MiB: rounds, median):

| Arm | C-logs | C-wiki |
|---|---|---|
| pin (h0) | 102.1, 99.4, 103.8: 102.1 | 147.9, 144.3, 153.8: 147.9 |
| lazy, 512 B doubling (mp) | 109.5, 107.1, 107.3: 107.3 | 134.1, 134.6, 126.8: 134.1 |
| lazy, 8 KiB (mp8) | 99.6, 106.0, 106.7: 106.0 | 149.4, 149.7, 146.6: 149.4 |

mp8 is the pin within the A/A band on both (1.04 and 1.01), its peak at the same 1.9-2.5 s and its footprint at 2, 4
and 8 s the pin's. Sites 2 and 3's zones at the spike are not empty: each allocates from its zone, so each still takes
its 8 KiB chunk and deferring it saves nothing. mp's C-wiki spike is 9% lower (0.91, inside the 12% band), with its C-logs late plateau again (85-89 MiB
at 12 s against the pin's 31-62). The zone's chunk size is not the lever; how many documents are prepared at once is:
sites 2, 3 and the term table all scale with it (fix 6, preparing in PENDING_BYTES slices, in `handler.cc`). The
first try of this job, 261216-142322-385174, stopped at its build's 30-minute limit (three Release dirs, one from
scratch, on a loaded host); a build job, 261216-145451-afc1d1, now builds the new dir first.

### A document's term at 24 bytes: reverted

The C-wiki snapshot f6cab4 holds 37.8 MB in StrataDocument at the spike, about 19.5 MB of it `DocTerm` vectors.
c3 (Xapiand:988fb69e0, bound d8fde2e8f) took `DocTerm` from 36 to 24 bytes: no stored hash (table growth and lookups
hash the term's bytes) and no `last` position (the chain runs newest first, `positions_into` reverses it). Expected
saving on C-wiki: about 6.5 MB, 4% of the peak, inside the 12% band, so the rows ran 7 and 8 rounds. Base is its
parent, Xapiand:5127a1d38; both in one strict job, order rotated (`abp.sh`; jobs 261216-193152-9204f2 C-logs,
261216-193154-d23e66 C-wiki):

| Corpus | Arm | Footprint peak (MiB) | Median | docs/s | Median |
|---|---|---|---|---|---|
| C-logs | base | 99.8, 102.1, 106.7, 100.9, 103.2, 132.7, 110.6 | 103.2 | 13,886, 13,455, 13,881, 13,828, 13,331, 13,625, 14,197 | 13,828 |
| C-logs | c3 | 102.7, 105.6, 104.1, 103.4, 103.2, 105.9, 101.4 | 103.4 | 13,712, 13,864, 13,104, 14,151, 13,914, 13,648, 14,210 | 13,864 |
| C-wiki | base | 146.8, 151.6, 148.3, 153.4, 147.3, 154.1, 143.0, 144.5 | 147.8 | 7,038, 7,099, 6,989, 6,969, 6,955, 6,808, 6,837, 7,050 | 6,979 |
| C-wiki | c3 | 156.6, 142.2, 144.6, 140.9, 145.8, 143.4, 145.0, 152.6 | 144.8 | 6,952, 6,889, 6,697, 6,865, 6,773, 6,744, 6,847, 6,712 | 6,810 |

c3/base: C-logs peak 1.002, docs/s 1.003 (no change); C-wiki peak 0.980 (3.0 MiB, half the expected saving, lower in
5 of 8 paired rounds, inside the band) and docs/s 0.976 (2.4% lower, c3 below base in 7 of 8 paired rounds: inside
the 3.5% A/A band, but consistent). No measurable memory gain and a likely small throughput loss, so c3 is reverted
(Xapiand:e04be9437). The loss is not profiled; hashing the bytes again on each growth and lookup is the likely cost.

### What is left

Three probes in a row lost (lazy 512 B zone, lazy 8 KiB zone, c3), which ends this quest's experiments in its file
set. C-wiki's remaining 17% (S/X 1.17, 87bb4e) scales with the number of documents a request prepares at once: sites
2, 3 and the term table. The lead's ruling (quest Decisions, 2026-12-16) gives that to indexing-restructure's phase 4,
which bounds prepared bytes per write; quest `memory-floor-wiki` (A2 and A3, split off 2026-12-16) measures C-wiki
again on it.

## At master after indexing-restructure (quest `memory-floor-wiki`)

Measured at Xapiand:abfd7c7ea (`src/` equal to master Xapiand:4ea4527c7, indexing-restructure landed), Release with
LTO as before, against the same X binary, with the harness copied to the home's `.scratch/xapiand/memory-floor-wiki/`
(`sx.sh`, `run.sh`, `capture.py`, `lite.sh`, `sites.py`).

### S against X

Plain load, S and X in one strict job, S first in odd rounds (jobs 261221-235900-8701e5 C-wiki, 261221-235901-2101d1
C-logs; footprint peak in MiB; docs/s compares arms within a job only):

| Corpus | S | X | S/X (medians) | docs/s S, X (medians) |
|---|---|---|---|---|
| C-logs 200,000 | 98.8, 95.6, 97.6 | 140.3, 139.3, 138.1 | 0.70 | 13,248, 7,568 |
| C-wiki 50,000 | 148.2, 140.0, 152.6, 156.5, 151.5 | 134.5, 139.7, 135.6, 133.6, 126.7 | 1.13 | 6,752, 2,302 |

C-wiki still misses, by 13% (17 MiB at the medians). S peaks at 2.0 s, the start's spike; X at 4.1-4.8 s. An earlier
run of the same rows (261221-233258-a93591: S median 151.7, X 134.9, S/X 1.125) met the host's CPU speed limit and
counts only as agreement.

### What the spike holds

Lite snapshots of C-wiki (job 261221-235858-1de0e0, from 110 MiB footprint up; live MB by `sites.py`), the second at
4.83 s: 160.4 MB live, 4,000 parsed objects (12,000 bodies at three per object), 3,715 of them prepared:

| Site | MB | Per object |
|---|---|---|
| A msgpack zone per parsed object (`Request::append`, site 3) | 35.5 | 8.9 KiB |
| The admitted object's default `prepared` tuple (`take_one`, site 2): its MsgPack's zone, which receives a copy of the prepared body | 35.5 | 8.9 KiB |
| StrataDocument: terms and their bytes (`intern`), positions (`push_position`), fields and values | 39.1 | 10.5 KiB |
| msgpack's per-map key index (`_init_map` from `document_id_of`, site 5) | 9.2 | 2.3 KiB |
| The stored data (`finish_prepared`) | 4.4 | 1.2 KiB |
| `engine::Document`'s field table | 2.0 | 0.5 KiB |
| Thread stacks | 10.7 | - |

The first snapshot (1.82 s, 147.4 MB live) has the same shape. Two findings decide the fix:

1. **The pending bound never binds on this load.** `pend` (`src/database/handler.cc:3478-3485`) counts a prepared
   object's stored data, 1.2 KiB here, against `PENDING_BYTES` (4 MiB, `:2977`) per child. A 1,000-document request
   holds 1.2 MB of data, so each request keeps its whole batch pending until its close, and four requests hold 4,000
   objects of about 40 KiB each: a pending object holds 33 times the bytes the bound counts. Indexing-restructure
   kept this bound, so the peak still scales with requests x batch size (site 6).
2. **Site 2 is a copy, not only an empty zone.** `MsgPack::operator=(MsgPack&&)` into a MsgPack that has a body
   assigns the value into that body's zone (Kronuz/msgpack at the pin 1e9aaaf, `msgpack.h:930` and `_assignment` at
   `:805`): `one.prepared = prepare_plain(...)` copies the prepared body into the default tuple's 8 KiB zone and frees
   the original. The object then holds that zone and its parse zone (site 3) for as long as it is pending.

StrataDocument's 10.5 KiB per article is within the quest's files, but no change there reaches 17 MiB: sizing its
vectors exactly once the document is built would save the doubling slack and the hash table, about 3 KiB per
document (11 MiB at the spike), and needs the handler to say when the document is built. The levers that reach the
target are in `handler.cc`: a pending object's held bytes in the bound (fix 6), or an `Admitted::prepared` the prepare
constructs (moved in, not copied) and the parsed body freed once prepared (fixes 2 and 3 at their call site, one
8.9 KiB zone per object, about 35 MiB at the spike, if the prepared body does not point into the parse zone).

## Fix 1: the prepare's own tuple, and no parsed body pending

The prepared body does not point into the parse zone: `Schema::index` builds `data_obj` in a MsgPack of its own and
every value it stores is assigned through `object_with_zone`, which copies strings and containers into the
destination's zone (msgpack at the pin, `msgpack/object.hpp:269`); the document and the term are owned strings. A
prepared object needs nothing of its parsed object, so `src/database/handler.cc`:

1. Holds `Admitted::prepared` as an optional the prepare emplaces: the prepare's tuple is moved in, so no default
   tuple holds an empty 8 KiB zone from admission and none receives a copy.
2. Moves an object into the pending writes without its parsed body (`Admitted::obj`, an optional left empty there):
   the body stays in the run, and the chores of the run's next round free the bodies of the objects pended before
   it (`Round::free_next`, `free_to`); the last round's go with the run, in the chore that clears it, and an update
   prepared on the loop frees its own. A body is needed until its object is accepted: a schema change earlier in its
   round, a refused offer or a schema that gained a script prepares it again.
3. The pending writes, which a load keeps across chunks until their bound or the close, hold the document, its data
   and the stored record.

The round matters: a body under the buffered cap arrives whole (`Request::feed_whole_body`) and parses into one
batch, so a 1,000-document request is one run of 1,000 objects parsed at once. Freeing the bodies only at the run's
end (the first cut, Xapiand:c6d0e3343, job 261222-010759-e0bf87) saved 9 MiB on C-wiki: S 142.4 against X 133.5 MiB
medians, 1.067.

`tests/test_memory_floor_restore.cc` checks both: 300 plain objects and 300 updates of new ids stay pending under a
bound they never reach and none holds its parsed object (`DocIndexer::pending_bodies()`); and a run of 300 objects
prepared one per chore has all but its last round's bodies freed by later rounds
(`DocIndexerStats::freed_in_rounds`).

### Fix 1b, measured

Xapiand:bac9641ce (head), master Xapiand:abfd7c7ea and X in one strict job per corpus, one run of each per round in
an order rotating by round (`abx.sh`; jobs 261222-043131-8c6742 C-wiki, 261222-043133-0644ee C-logs; footprint peak
in MiB, docs/s within the job only):

| Corpus | head | master | X | head/X | head/master | docs/s head/master |
|---|---|---|---|---|---|---|
| C-wiki 50,000 | 138.4, 137.9, 138.8: 138.4 | 143.3, 138.6, 149.5: 143.3 | 133.5, 126.1, 140.2: 133.5 | 1.037 | 0.966 | 1.018 |
| C-logs 200,000 | 108.0, 104.3, 111.5: 108.0 | 101.0, 96.7, 104.9: 101.0 | 133.1, 133.5, 142.5: 133.5 | 0.809 | 1.069 | 1.023 |

C-wiki still misses X, by 5 MiB (3.7%), and master/X here is 1.073 (8701e5 had 1.126 with master in its own job).
C-logs meets X, but head sits above master in every round, by 7.0, 7.6 and 6.6 MiB: the next section looks at it.

Speed-floor's classes (A3, jobs 261222-015706-0e7ab1 C-wiki, 261222-015709-7ae7ab, -1cbbd7, -6c9add C-logs rounds
1-3; head and master as S against one X run per round): every class that meets D198 at master meets it at head on
both corpora, and the classes that miss at head miss at master too (C-wiki p50 `and`, p50 and p99 `phrase`, peak_rss
on both). head/master: C-wiki docs/s 1.008, peak_rss 0.895; C-logs docs/s 1.028, peak_rss 0.977.

What the C-wiki spike holds at fix 1b (lite, job 261222-015715-ff02e5, snapshot at a 134.0 MiB footprint, 140.4 MB
live; master's 1de0e0 had 160.4): the parse zone is gone. Per pending object there remain the prepared body's zone
(35.5 MB in 12,000 blocks, `Schema::index`), StrataDocument (about 38.6 MB: `intern` 23.9, `add_posting` 9.3,
integer terms 3.4, fields 1.3, values 0.7), the data maps (`_init_map` 9.6, hash 1.9) and `engine::Document` (2.0):
about 22 KiB an object at some 4,000 pending, against the 1.2 KiB of data the pending bound counts.

### C-logs at fix 1b: head above master

An A/A in the same job shape (job 261222-051232-319669: master Xapiand:abfd7c7ea as both S arms and X, 3 rounds
rotated): the arms' peaks 99.1, 103.9, 96.0 and 105.5, 100.9, 100.8 MiB, medians 0.982, paired differences -6.4,
+3.0 and -4.8 MiB. Fix 1b's head sat 6.6 to 7.6 MiB above master in all three paired rounds (1.069), so the gap is
likely real but at the A/A spread's edge, from three rounds. Lite snapshots of C-logs at head and master (job
261222-051235-b9a465, from 80 MiB in 8 MiB steps) did not land on the peak in either arm, and their phases differ
(head's at 95.8 MiB footprint holds 85.9 MB allocated, master's at 90.9 holds 16.4 MB and 68 MB of dirty free
space): they name no site where head holds more. Fix 2 changes what C-logs keeps pending (a log line holds about
10 KiB against its 0.2 KiB of data), so its head-against-master row decides the question at the code that lands.

## Fix 2: the pending bound counts what a write holds

`pend` counted a write's stored data against `PENDING_BYTES` (4 MiB per child), about 1.2 KiB a C-wiki object and
0.2 KiB a C-logs line, while a pending write holds some 22 KiB on C-wiki: a 1,000-document request never reached the
bound and kept its whole batch pending until its close. Xapiand:e919e09bc counts what the write holds:

1. `Document::Native::held_bytes()`, the heap bytes the engine's document holds, itself included. StrataDocument
   sums its vectors' and strings' capacities and its values' map nodes; `tests/test_memory_floor.cc` checks it
   against the live heap bytes of a built log line, byte for byte (1,856 bytes).
2. `Document::held_bytes()` adds its field table.
3. `pend` adds the `Admitted` itself, the key and the first chunk of the prepared body's msgpack zone
   (`MSGPACK_ZONE_CHUNK_SIZE`, which every zone mallocs when made). Not counted: the zone's later chunks and the key
   index of the body's maps (`_init_map`, about 2.9 KiB an object on C-wiki), which msgpack does not expose.

The bound stays `PENDING_BYTES` per child. `test_memory_floor_restore` case 4 indexes 300 objects (160 KiB of data)
under a 1 MiB bound: 62 stay pending, holding 1,044,112 bytes, at least 8,440 each; the data count would have left
all 300 pending. A bound's worth of writes is far less than a log entry of batch commands: 54 KiB of data on C-logs
and 256 KiB on C-wiki per flush (below).

### Fix 2, measured

Footprint (A2): Xapiand:7ceaf7f21 (head, fix 2 with master merged), master Xapiand:ac16a313c and X in one strict job
per corpus, 3 rounds rotated (`abx.sh`; jobs 261222-052534-fa7fbe C-wiki, 261222-052537-c1767a C-logs; peak MiB):

| Corpus | head | master | X | head/X | head/master | docs/s head/master |
|---|---|---|---|---|---|---|
| C-wiki 50,000 | 105.8, 109.4, 110.4: 109.4 | 144.8, 138.9, 150.9: 144.8 | 129.4, 132.5, 131.9: 131.9 | 0.829 | 0.756 | 1.003 |
| C-logs 200,000 | 97.9, 87.2, 91.5: 91.5 | 104.1, 107.0, 99.4: 104.1 | 143.4, 133.2, 138.6: 138.6 | 0.660 | 0.879 | 0.921 |

Both corpora meet X, C-wiki by 22.5 MiB. What the C-wiki peak holds now (lite, job 261222-052552-77c418, snapshot at
a 117.8 MiB footprint, 93.8 MB live; the run's peak 123.5 MB): the prepared writes are small (`Schema::index` 2.5 MB,
`StrataDocument::intern` 1.5, `add_posting` 0.6, `_init_map` 0.7); the top sites are strata's write path (the
tuple buffers' chunks 15.6 MB and pushes 9.1 MB in `basic_index::apply`, its flush 5.0 + 3.9 + 2.6), the pool's
threads (8.6) and consensus's staged entries (7.2).

Speed-floor's classes (A3, jobs 261222-052540-dcb1f3 C-wiki rounds 1-3, 261222-052544-857d1a, -79b579, -04c675 C-logs
rounds 1-3; head and master as S against one X run per round), head against master:

| Corpus | docs/s | peak_rss | disk_bytes | Verdicts, head against master |
|---|---|---|---|---|
| C-wiki | 1.027 (0.961-1.041) | 0.725 | 1.150 (1.141-1.168) | none lost; p99 `and`/search and `term`/count meet at head and miss at master |
| C-logs | 0.923 (0.922-0.925) | 0.855 | 1.001 | p99 `agg_terms`/search misses at head (S/X 0.897; head/master 1.284, 0.983, 1.297) and meets at master (0.692) |

### The bound's flushes cost C-logs 8% of its indexing

The C-logs drop is real: head ran 13.4-13.6k docs/s and master 14.55-14.7k in every A3 round, and the A2 job agrees
(0.921). A probe build (Xapiand:d4fc7bc8e, never landed: the bound from the environment, a line per flush) at four
bounds against master, load only, 2 rounds (jobs 261222-082853-3bc990 C-logs, 261222-082854-04b0be C-wiki; one
shard, so one child; 4 clients of 1,000-document requests):

| Corpus | Bound per child | docs/s | peak_rss MiB | Flushes | Objects per flush | Data per flush | Held per object |
|---|---|---|---|---|---|---|---|
| C-logs | master | 14,840, 14,477 | 391, 375 | - | - | - | - |
| C-logs | 4 MiB (head) | 13,384, 13,482 | 314, 318 | 595, 597 | 362 | 54 KiB | 13.0 KiB |
| C-logs | 8 MiB | 13,889, 13,721 | 330, 329 | 400, 399 | 639 | 94 KiB | 13.0 KiB |
| C-logs | 16 MiB | 14,822, 14,029 | 364, 355 | 200, 200 | 1,000 | 148 KiB | 13.0 KiB |
| C-logs | none | 14,856, 14,295 | 352, 343 | 200, 200 | 1,000 | 148 KiB | 13.0 KiB |
| C-wiki | master | 7,192, 7,208 | 456, 440 | - | - | - | - |
| C-wiki | 4 MiB (head) | 6,937, 7,008 | 337, 324 | 222, 221 | 241 | 256 KiB | 18.3 KiB |
| C-wiki | 8 MiB | 7,316, 7,410 | 358, 345 | 141, 141 | 459 | 509 KiB | 18.3 KiB |
| C-wiki | 16 MiB | 7,012, 7,120 | 384, 398 | 95, 96 | 843 | 876 KiB | 18.4 KiB |
| C-wiki | none | 7,158, 7,332 | 425, 409 | 50, 50 | 1,000 | 1,130 KiB | 18.3 KiB |

With no bound the probe flushes each request once, at its close, as master does, and runs at master's speed: the
cost is the number of flushes, not the held-bytes count. A C-logs line holds 13 KiB for 0.15 KiB of data, so a 4 MiB
bound splits each request into three flushes, each a proposal that waits for the group's syncs; the 395 extra
flushes add 1.25 s to a 13.6 s load, about 3 ms of wall time each with 4 clients. C-wiki shows no speed cost for
its 172 extra flushes (its prepares are heavier, and a flush overlaps the next round's). Some runs that flushed
mid-request left a larger index at the measurement (C-wiki 220-223 against 191 MB in 4 of its 6 such runs, C-logs
235 against 218 once at 8 MiB), none that flushed once per request: A3's C-wiki disk_bytes 1.150 is the same split.

Pipelining the flush (its apply running beside the next rounds) recovers none of it (job 261222-093337-16c6be, C-logs,
3 rounds, docs/s: master 14,928, 14,222, 14,455; serial 4 MiB 13,785, 13,463, 12,887; pipelined 4 MiB 13,319, 13,637,
12,343; none 15,081, 14,746, 14,753): the take's wait is not the cost.

### What a flush costs, profiled

macOS `sample` of the server for each whole load (the speed-floor harness's `--profile`, 1 ms), the probe build at
4 MiB and unbounded, C-logs, 2 rounds (job 261222-101755-1d25d9; `prof.sh` and `sample_diff.py` in the quest's
scratch). 4 MiB flushed 1,183 times against 400 and ran 10,801 and 10,210 docs/s against 11,959 and 11,128 (the
sampler slows both); it spent 3,153 more samples (ms on CPU, waits excluded) than unbounded, 4.0 ms per extra
flush. By function, samples at 4 MiB and unbounded:

| Where | 4 MiB | none | Extra | Share of the extra |
|---|---|---|---|---|
| strata's background merges (`merge_layout` under `basic_index::schedule`) | 5,204 | 3,625 | 1,579 | 50% |
| key lookups across segments (`lookup_key`, `keys::reader::may_hold`) | 332 | 109 | 223 | 7% |
| `nanov2_malloc_type` and `_platform_memcmp`, self | 6,010 | 5,298 | 712 | 23% |
| syncs (`fsync`, `fcntl`) | 759 | 666 | 93 | 3% |
| proposals (`propose_entry`) and appends (`Journal::start_append`) | 87 | 112 | -25 | none |

The fixed cost is not a sync, a proposal or an allocation of the flush: it is the strata index's merge work and its
key lookups, which grow with the segments the writes land in. The index writes its buffer at the group's checkpoints
(`basic_index::commit` under `checkpoint_work`: 1,636 against 1,747 samples, the same bytes), and more, smaller
writes leave more segments to merge and to look keys up in. Nothing in `DocIndexer::take` pays it, so no change in
the quest's files removes it at 4 MiB: the bound is 8 MiB, two flushes per C-logs request.

## Fix 2 at 8 MiB

Xapiand:062c21e26 sets `PENDING_BYTES` to 8 MiB per child; `test_memory_floor_restore` case 5 checks the default
bound holds within a batch of 8 MiB before it writes (job 261222-101349-03e5a8; at 4 MiB, mutant Xapiand:ff04657fe,
it fails: 261222-101351-66e1cc). Footprint (A2, `abx.sh`, master Xapiand:47526bacf, 3 rounds; peak MiB):

| Corpus | head | master | X | head/X | head/master | docs/s head/master |
|---|---|---|---|---|---|---|
| C-wiki 50,000 (261222-101354-8839d0) | 109.0, 116.8, 115.9: 115.9 | 143.9, 152.7, 143.8: 143.9 | 134.6, 127.9, 126.6: 127.9 | 0.906 | 0.805 | 1.008 |
| C-logs 200,000 (261222-101356-8e326e) | 103.6, 104.8, 104.2: 104.2 | 100.7, 107.3, 106.3: 106.3 | 139.1, 136.3, 130.6: 136.3 | 0.764 | 0.980 | 0.956 |

Both corpora meet X, C-wiki by 12.0 MiB (at 4 MiB: 22.5). C-logs keeps 4.4% of its indexing rate below master's
(13,968 against 14,617 docs/s; 7.9% at 4 MiB), the strata merge cost of its second flush per request.

Speed-floor's classes (A3, jobs 261222-101358-8d9456 C-wiki rounds 1-3 x 10 runs, 261222-101400-5991b0, -8a4040,
-9aefb1 C-logs rounds 1-3 x 5; head and master as S against one X run per round), head against master:

| Corpus | docs/s | peak_rss | disk_bytes | Verdicts, head against master |
|---|---|---|---|---|
| C-wiki | 1.016 (0.965-1.059) | 0.784 | 0.998 (0.998-1.146) | none lost; peak_rss meets at head (S/X 0.938) and misses at master (1.207); `and` and `phrase` miss at both |
| C-logs | 1.010 (0.953-1.108) | 0.941 | 1.000 (1.000-1.077) | none lost; p99 `agg_terms`/search meets at both (head S/X 0.634, head/master 0.921); peak_rss misses at both (1.080, 1.149) |

Every class keeps its verdict at 8 MiB. C-wiki's disk_bytes is back at master's (1.150 at 4 MiB). The A2 job's C-logs
docs/s 0.956 and A3's 1.010 bracket master: the second flush per request costs at most 4%.

## Linux: cgroup v2 memory.peak at 8 MiB (quest `memory-floor-linux`)

S is master with the 8 MiB bound (`src/` at Xapiand:19bb39afc); X is v1.0.0-alpha.11 (Xapiand:cfc2a5b80). Both are
built inside the VM: g++ 13.3, Release with the CMake defaults (LTO on), -G Ninja.

- **VM**: document-gate's Ubuntu 24.04.5 qemu VM (D105), kernel 6.8.0-149-generic, 4 vCPUs (hvf, `-cpu host`, on the
  i9-9980HK), 5.8 GiB, virtio disk with `cache=none`. Each round is one exclusive host job that boots the VM, runs
  S and X, and stops it.
- **Workload**: speed-floor's load, the same as above: `closing_floor.py run` at Xapiand:37f4fec42 over the
  closing harness at Xapiand:ec4e6d937, `--runs 0`. C-wiki is the first 50,000 articles, C-logs the first 200,000
  lines. S runs first in odd rounds.
- **Instrument**: each server runs in its own cgroup v2 directory (`/sys/fs/cgroup/mf/...`, memory controller on).
  `memory.peak` is read after the server stops. Page cache is dropped before each run. A 20 Hz sampler of
  `memory.stat` records the anon maximum, because `memory.peak` also counts the page cache of the index the
  server writes. The harness's own cgroup peak (`peak_memory_bytes`) covers only the load phase. It is equal to
  `memory.peak` or at most 6% below it.
- **Scripts**: the home's `.scratch/xapiand/memory-floor-linux/` (`job.sh`, `vm/measure.sh`, `vm/cgwrap.sh`,
  `vm/sample.py`, `vm/row.py`).

Jobs 261222-190156-43a86a, -472925, -11534e (C-wiki rounds 1-3) and 261222-190157-baed94, -190201-3cfec5,
-190205-e33be4 (C-logs rounds 1-3). The table gives MiB per round and then the median:

| Corpus | Metric | S | X | S/X (medians) |
|---|---|---|---|---|
| C-wiki 50,000 | memory.peak | 351.8, 373.2, 389.9: 373.2 | 673.1, 687.7, 663.8: 673.1 | 0.554 |
| C-wiki 50,000 | anon max | 156.8, 162.9, 169.8: 162.9 | 315.9, 332.8, 306.1: 315.9 | 0.516 |
| C-wiki 50,000 | file max | 203.6, 198.6, 218.1: 203.6 | 343.8, 341.5, 344.1: 343.8 | 0.592 |
| C-logs 200,000 | memory.peak | 399.4, 398.0, 403.9: 399.4 | 478.1, 470.3, 465.1: 470.3 | 0.849 |
| C-logs 200,000 | anon max | 162.9, 162.2, 167.5: 162.9 | 217.5, 211.0, 207.3: 211.0 | 0.772 |
| C-logs 200,000 | file max | 227.9, 226.6, 227.8: 227.8 | 251.7, 251.2, 252.2: 251.7 | 0.905 |

S peaks below X on both corpora. On C-wiki it uses 300 MiB less (0.554 of X), and on C-logs 71 MiB less (0.849).
The two arms' rounds do not overlap on either corpus.
Without the page cache the gap is wider: S's anon maximum is 0.516 of X's on C-wiki and 0.772 on C-logs. The
macOS footprint ratios above are 0.906 and 0.764. Both arms hold more anonymous memory on Linux than their macOS
footprints. X's C-wiki anon maximum is 316 MiB here against a 128 MiB footprint on macOS, which fits glibc's
per-thread arenas keeping freed memory. That cause is not measured here.

Documents a second (medians, from the same runs): C-wiki S 1,692 and X 1,400, so S/X is 1.21. C-logs S 1,988 and
X 3,084, so S/X is 0.645. On macOS, S indexes C-logs 1.75 times as fast as X. In this VM S indexes C-logs at 0.645
of X's rate and C-wiki at a quarter of its macOS rate. This is a speed miss on the VM's virtio disk. It is outside
this criterion, and it has not been investigated.

## Files the fix needs

In Xapiand: `src/engine/strata/document.cc`, `src/engine/strata/document.h`, `src/engine/document.cc`,
`src/engine/document.h`, `src/database/handler.cc`, `src/server/search_views.cc` (fix 3 at its call site), and
`tests/test_memory_floor*.cc` for the A2 checks. Outside it: Kronuz/msgpack (`msgpack.h`'s `Body` zone and
`_init_map`) for the library half of fixes 3 and 5, a library change with its own CI and a pin bump.

## Open

1. **The undisturbed peak has the same composition.** Two rows took their first snapshot only from 120 MiB (C-logs)
   and 140 MiB (C-wiki) footprint up, at most two each (261208-172943-7113ff, 261208-172946-d5ee2d; MiB live):

   | Mechanism | C-logs S | C-wiki S | C-wiki X |
   |---|---|---|---|
   | StrataDocument's reservations and growth | 50.9 | 62.3 | - |
   | A msgpack zone per parsed object | 33.8 | 35.0 | - |
   | A msgpack zone per other body | 33.9 | 33.9 | 54.9 |
   | `engine::Document`'s field table | 23.9 | 19.6 | - |
   | msgpack's per-map key index | 11.2 | 9.0 | 0.0 |
   | Xapian's document and inverter | - | - | 47.9 |
   | Thread stacks and pools | 10.7 | 10.7 | 26.6 |
   | Other (consensus, write buffer and the rest) | 20.4 | 27.1 | 8.6 |
   | **Total live** | **184.9** | **197.7** | **138.0** |

   Those are the second snapshots (3.4 s and 2.7 s into the load): the first stop, at 0.66-0.70 s, landed after the
   start's burst was freed (25.2 and 19.6 MiB live at a 127 and 157 MB footprint, with 85 MiB of `MALLOC_SMALL`
   dirty and empty on C-logs), and the next burst came in its place. The site ranking stands. The empty dirty
   pages show that a burst's footprint outlives its bytes for a while: the fix is fewer bytes per burst.
2. Linux (cgroup `memory.peak`) is not measured here; `memory-floor-wiki` measures both.
3. The lite snapshots name sites by symbol (Release without debug info); lines come from the source at the
   measured commits, each a single definition.
