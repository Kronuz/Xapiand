# compat-rules: One major version: every persisted and wire format evolves additively after 1.0

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status compat-rules`.

## Outcome

The first release ships with the rules and mechanisms that let every later 1.x change be additive (D202). Every persisted and replicated byte carries a version the reader judges by a stated rule: read what it knows, refuse what it doesn't as "unsupported", never as torn or empty. The cluster has a durable feature level, so a leader never emits a command shape a member can't apply, and an unknown command refuses instead of applying as a no-op. Id routing is frozen as a table-backed function. One design, docs/design/compatibility.md, states the rule per surface, and the implementation quests it names land before format-freeze.

## Acceptance criteria

- A1 [artifact] One design covers every finding of the D202 audit (.campaign/xapiand/reviews/major-bump-audit.md, F1-F20). For each finding it gives the mechanism or constraint, the repository and file set it touches, and the test that proves it, including an N-1 reader test per format and a mixed-version cluster test: `docs/design/compatibility.md`
- A2 [artifact] The persisted formats: strata segments and manifest (F1); the turn log (F2); Xapiand's Data record (F4); the per-index value-encoding and analysis markers (F5, owner's call); the command, bundle, pin, marker, cluster-record and replica-list decoders (F10); and journals replayed across versions (F16). Each gets a version field, a reader window (min_read..current) and an unknown-version rule: `docs/design/compatibility.md`
- A3 [artifact] The wire: an extensible node hello carrying a version range (F6); a durable cluster feature level, raised only when every member supports it (F7); an unknown root or group command that refuses and fences, never applies as a no-op (F8); and id routing frozen as today's hash with a bucket table for later resharding (F9): `docs/design/compatibility.md`
- A4 [artifact] Constraints written into the quests they bind: phase5 (F14), track-d (F18, F20), API tokens opt-in (F17), the release's aliases (F15), msgpack integer typing settled pre-release (F19), and format-freeze ordered after every byte-changing release quest (F3, F11): `docs/design/compatibility.md`
- A5 [decision] The owner answers F5, F12, F13, F15 and F18: a PLAN.md Decisions id

## Contracts

The design binds strata (formats, commands), Kronuz/journal (turn log), Kronuz/consensus (hello, feature level) and Xapiand (Data record, cluster records, routing). The journal and consensus are Detent's libraries: their parts go to Detent's lead as a request, and Detent's D209 applies the same rule as D202. Implementation is one quest per repository, opened by the lead from A1's table.

## Decisions

- D202 (owner, 2026-12-09): the first release plus all remaining quests fit one major version.
- Owner decisions open: F5 (markers vs analyzers frozen at 1.0; lead recommends markers), F12 (indexing-restructure O1/O2), F13 (`_ngram`: implement, refuse, rename), F15 (how long the XAPIAND_* aliases live), F18 (gossip beside multicast or replacing it; lead recommends beside).

## May land early

None: a design.

## Tasks

- T1 The design (docs/design/compatibility.md; design, strong, high).
