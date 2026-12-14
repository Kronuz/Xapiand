# compat-rules: journal

State: ready for review
Quest: .campaign/xapiand/quests/compat-rules.md (the lead's; never edit it)

## Doing

Nothing: review round 1 (compat-rules-design.md, compat-rules-durability.md, both CHANGES at 83ba99668) is folded into docs/design/compatibility.md; it waits for re-review and the suite job 261214-011639-635e70 (261214-005923-5cb92b was the previous round's).

## Next

1. The lead re-runs the design and durability reviewers on docs/design/compatibility.md, and forwards the rewritten R1 and R2 to Detent's lead.

## Blocked on

The owner: Q1-Q6 (F5, F12, F13, F15, F18, N4) for A5. The design's other parts do not wait on them.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | `docs/design/compatibility.md`: "Findings" table (F1-F20: mechanism, files, test, when), "Records", "Tests" T1-T6 |
| A2 | `docs/design/compatibility.md`: D1 (window rule); Findings F1, F2, F4, F5; Records (F10); F16 |
| A3 | `docs/design/compatibility.md`: D3, D4; "Settled from code" F6, F7, F8, F9 |
| A4 | `docs/design/compatibility.md`: Findings F3, F11, F14, F15, F17, F18, F19, F20; Implementation table |
| A5 | pending owner: Q1-Q5 in `docs/design/compatibility.md` "Owner's decisions" |

No jobs: a reading design; every claim cites file:line at the commits in the design's header.

Messages:

- msg-984 (consensus-peers-spki `6a6f679`; the rpc-lane quests): folded in. `node_hello.h` is
  unchanged from `f6bc2785` to `6a6f679`, so F6 stands. `6a6f679` grows DTC2 Append (+32 bytes) and
  AppendResponse (+8) at wire version 1 (codec.h): free before 1.0, named in R2 item 4.
  consensus-append-answer-overlap and consensus-completion-asio join F11's format-freeze ordering if
  they change rpc-lane bytes. `key_pin` changes no Xapiand byte (N6).

## Review round 1

Blocking, each with its class and the tests the design now names:

- D1 (two level mechanisms): class = every place a feature level or hello rule could live outside the host. D3's alternatives rule out a consensus-held level; R2 now replaces consensus-compat A1 (longer hello, unknown flags) and A2 (per-group level), and D4 plus R2 item 4 freeze `wire_min`, `rpc_min` and `Versions::min` for the major. Tests: T2 (a 181-byte hello, an unknown flag bit and `DTHL0004`, each refused by name); R2's tests.
- D2 (the level checked only at the leader's admission): class = every path that opens a group, namely the local start, the leader's admission, a join, the cold check and root salvage. D3 lists all five; `seen_level` is the local check; `cold_check` gains `refused`; salvage takes the highest level it can see. The residue (a salvage that lost the raise and every witness of it) is stated, and ends in F8's fence. Tests: T2 (a three-voter cold start); the level model gains cold start and salvage.
- U1 (the journal's other formats): class = every format the journal persists for Xapiand, namely the turn log, the Journal (KRNZJMC/KNZJDTA/KTB/KRNZART), the Host (RJHL/RJGT) and the framing (STRLOG). Records rows, F16, and R1 items 1-4, with the refusal before `Journal::recover` truncates. F3's attribution is corrected to `journal.h:336-339`. Tests: T2, one fixture per format, directory byte-identical.
- U2 (the writer's rules for newer bytes): class = streams declared at their head, and decode-modify-encode records. D2 gains W1-W3. Tests: T3's round trip (a manifest log, the replica list, a cluster record with a later-level field, an admission record and a Data record).
- U3 (frozen envelopes): class = every format's locating bytes. D1's envelope table, and R1 item 1 for the turn log. Tests: T2's `RFTW0003` with the count moved.

Non-blocking, folded in: N1 (citations), N2 (`numeric_id` and `MAX_NUMERIC_ID`, with T5's edge cases), N3 (compat-strata builds the window and format-freeze A3 writes the numbers), N4 (compat-xapiand before cluster-gate), N5 (closed enumerations), N6 (compat-xapiand owns the node-state files), N7 (a unit test that every `N` write also writes `D`), U4 (the `STRLOG02` fixture mid-log), U5 (the replica list row under W1), U6 (the Data record under the segment's CRCs).

## Result

docs/design/compatibility.md: one window rule (D1), Detent's two-step adopted (D2), a durable
cluster level in the cluster record with max/write levels in the admission record (D3), the wire
negotiated per connection (D4); every audit finding mapped; four implementation quests (strata,
journal, consensus, Xapiand) before format-freeze; two requests for Detent's lead.

## Rulings I made

- The level lives in Xapiand (cluster record and admission record), not in strata's root records:
  it gates Xapiand's formats too, and admission is Xapiand's. strata takes write versions from its host.
- Two numbers per build (max_level; write_level = the previous release's max_level), the level
  raised automatically to the minimum write_level: keeps D209's one-release rollback after a raise.
  The raise is serialized by the directory record's expected version (every node change rewrites it).
- The hello stays DTHL0003, 180 bytes, for the major; extensions go in frames gated by the
  negotiated wire version. A longer hello is impossible: read_hello reads exactly 180 bytes
  (consensus connection.h:136-143).
- No host storage stamp in Xapiand: each format's own version refuses before mutation; R1 asks
  Detent not to take the "bump storage_format" route for journal changes Xapiand pins.
- Unsupported is never damage: strata's damage() must never claim the new unsupported errors.
- The executable model of the level raise is compat-xapiand's: this quest's file set is the design.
- W1: after a rollback, a writer continues a newer stream at the declared version with its F' encoder. It never rolls the stream back: D2's step 1 includes encoding F'.
- `seen_level` is a new node-state file, rather than a field of an existing one, so that older builds ignore it (the node-state rule).
