# compat-xapiand: Xapiand's records, cluster level and routing keep one major's window

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status compat-xapiand`.

## Outcome

Xapiand's own records and its cluster follow compatibility.md. The Data record carries a version and refuses an unknown one, never emptying the document (F4). The cluster record holds the durable level, raised automatically to the lowest write_level of the non-retired nodes and checked on all five paths: seen_level, admission, join, cold_check and salvage (F7, D2). Xapiand-side unknown commands fence (F8). Id routing is frozen as today's hash, with a bucket table (F9). The replica list and cluster record have windows (F10). Journals replay forward across versions (F16).

## Acceptance criteria

- A1 N-1 reader and refusal tests for every Xapiand record in the Records table (T3, T4): the tests job
- A2 A mixed-version cluster test: a 1.0-level cluster takes a newer node; the level rises only when every member supports it; a stale node below the level is refused on each of the five paths, and salvage never lowers it (T5, the level model's cases): a cluster job plus a mutant per path
- A3 A routing golden test freezes id_bucket and bucket_shard on recorded vectors, raw and serialized keys named (F9, T5): the test plus a mutant
- A4 The full suite and the cluster gates pass: the build-test job and the cluster gate job

## Contracts

Consumes compat-strata's windows and Detent's journal-compat (R1) and consensus-compat (R2) through pin bumps. Provides the cluster level to track-d's rolling upgrades.

## Decisions

- Lead, 2027-01-01 (D254): N5's error is `errc::unsupported`, 501; src/engine/error.h joins the set. src/database/shard*.cc and
  CMakeLists.txt join when deposed-turn-held lands.

- Lead, 2027-01-01: started with a narrowed set: CMakeLists.txt (held by deposed-turn-held), src/server/search_views.cc
  and docs/design/cluster-release.md (held by replica-missing-prefix) join it when those land; until then, write what
  they need (test registration, the URL-parameter 400 in the views, the docs row) under Blocked on with the diff.

- Owner (D203, 2026-12-14): Q1, each index records at 1.0 a value-encoding version and a version per
  analyzer (tokenizer, stemmer, stopword list), generalizing D137's fingerprint (F5, test T1); Q3, `_ngram:
  true` answers 400 (F13, T2); Q6, unknown URL parameters answer 400 (N4); N5, every unsupported error maps to
  one named error and status. The file set widens to the schema, `src/stopper.cc` and the URL parsing for these.
- D202 (owner): one major version for the release plus all remaining work. The mechanism is docs/design/compatibility.md (compat-rules, approved on design and durability at Xapiand:c0ffd7d3e). Review nits N8 (the shard command's version is at byte 1, its kind at 0) and U7 (the turn log's version is per block) apply here.

## May land early

None: records and the wire.

## Tasks

- T1 The implementation (the file set; implementation, strong, high; after cluster lands).
