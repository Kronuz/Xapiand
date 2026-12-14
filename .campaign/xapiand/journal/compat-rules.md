# compat-rules: journal

State: ready for review
Quest: .campaign/xapiand/quests/compat-rules.md (the lead's; never edit it)

## Doing

Nothing: the design is written, merged with master and committed; it waits for the suite job 261214-005923-5cb92b and the design and durability reviews.

## Next

1. The lead launches the design and durability reviewers on docs/design/compatibility.md, and forwards R1 and R2 to Detent's lead.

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
