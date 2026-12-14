# compat-strata: strata formats and commands keep one major's window

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status compat-strata`.

## Outcome

strata's persisted formats and replicated records follow compatibility.md's D1 window rule. Segments, the manifest log, group bundles, install pins, re-found markers and placement records each carry a version, with a reader window from release 1's version to the build's current. An unknown version or kind is refused as "unsupported" before anything is repaired or truncated. An unknown root or group command fences (F8), never applies as a no-op. The D1 envelopes are frozen, and writers follow W1-W3.

## Acceptance criteria

- A1 Every strata format and record in compatibility.md's Records table has an N-1 reader test, plus a refusal test for version current+1 that leaves the directory byte-identical (T1, T2 strata rows): the tests job
- A2 An unknown root or group command fences the replica with a named unsupported error; a mixed-version group never diverges (F8, T2): a test plus a mutant that applies the command as a no-op, with a FAIL line
- A3 Writers never append under a newer snapshot or frontier, and never rewrite a newer record at a lower version (W1-W3, T3's round trip): a test plus a mutant
- A4 The full strata suite passes, and the strata format numbers match format-freeze's numbering: the build-test job

## Contracts

Provides strata's format windows to format-freeze's A1. Consumes nothing new.

## Decisions

- D202 (owner): one major version for the release plus all remaining work. The mechanism is docs/design/compatibility.md (compat-rules, approved on design and durability at Xapiand:c0ffd7d3e). Review nits N8 (the shard command's version is at byte 1, its kind at 0) and U7 (the turn log's version is per block) apply here.

## May land early

None: formats.

## Tasks

- T1 The implementation (the file set; implementation, strong, high).
