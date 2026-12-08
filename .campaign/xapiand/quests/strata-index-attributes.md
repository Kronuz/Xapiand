# strata-index-attributes: The root's index record carries the application's attributes

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-index-attributes`.

## Outcome

strata's root index record (`namespace_record`, `include/strata/placement/records.hh:172`) carries
an application `attributes` byte string, the same pattern as the directory and node records, and the
root offers a conditional replace of those attributes: it applies only when the record's version is
the one the caller read. Xapiand's cluster stores a multi-shard index's schema there (cluster's
R-P2b, 2026-12-08), so any node can route a write to its shard with no extra hop.

## Acceptance criteria

- A1 Round trip and old records: a record with attributes encodes and decodes to an equal record; a
  record written before this change (no attributes) decodes with empty attributes; a test of each in
  `root_records_test`.
- A2 Decoder safety: truncated and flipped-byte records with attributes are refused, never read
  past their end: a test that flips and truncates every byte under ASan.
- A3 Conditional replace: two callers that read version v and both replace the attributes: exactly
  one applies, the other is refused naming the current version, and its retry at the new version
  applies; shards, rf and settings_version are unchanged by an attributes replace. A test in
  `root_group_test`, and a mutant that drops the version condition fails it.
- A4 [artifact] `docs/mechanisms/root-records.md`: the index record's fields, attributes included,
  and the conditional replace.

## Contracts

Provides `strata:placement-records`: `namespace_record::attributes` (opaque bytes, the
application's) and the root's conditional attributes replace. Consumed by Xapiand's cluster quest,
which moves strata's pin to the landed commit.

## Decisions

- Lead, 2026-12-08: attributes, not a new record kind, so the index record keeps one shape with the
  directory and node records (cluster's P3). Formats stay open until release (no freeze).

## May land early

None.
