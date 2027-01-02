# compat-xapiand: journal

State: waiting on jobs (evidence round at 46c65d099; ids follow) 270101-213816-e7d4f9 270101-213821-c716fd 270101-213827-7489d3 270101-213833-5cee45 270101-213839-dc3b63 270101-213845-906778
Quest: .campaign/xapiand/quests/compat-xapiand.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 2 (46c65d099): the round 1 A3 job (270101-183235-b52b67) aborted on `"007"` under a positive id field: Serialize::id reads
  text as the JSON number it spells (serialize_exact.cc json_number_text), and JSON has no leading zeros, so `"007"`
  is a ClientError (400), never 7 and never a string id. The golden test now asserts that refusal (CHECK_THROW) for
  positive and integer id fields, reads `"7"` as 7, and keeps the keyword `"007"` vector.
- N5 (D254): `errc::unsupported` in src/engine/error.h (read_fate stays `fail`), answered 501 with its reason in
  src/server/http_utils.h.
- F4: Data::parse (src/database/data.cc) refuses a header byte other than 0x11 and a locator type past the six as
  unsupported, naming what it found and what it reads; any other parse failure is `errc::corrupt` ("Data record:
  corrupt: ..."); an empty string stays a document with no data. Parse never answers an empty record for bytes it
  cannot read. Test tests/compat/records.cc (fixtures byte for byte, today's writer writes them; refusals; damage),
  run by tests/compat/records.sh [any-header|not-501], which stages it as tests/test_compat_records.cc until
  CMakeLists.txt adds tests/compat (Blocked on 1).

## Next

1. Read round 2's jobs and branch CI (the full ctest: which tests Blocked on 2 names break).
2. F13: `_ngram: true` answers 400 (schema/feed.cc:183-190 reads the stored flag; the 400 is for requests), and
   D203 Q1's markers: a value-encoding version and a version per analyzer (tokenizer, stemmer, stopword list) in the
   index's schema metadata, generalizing D137's stopword fingerprint (src/stopper.cc:181-194).
3. F8 Xapiand side: command.cc's unknown version/kind throw unsupported, not errc::corrupt (N8: version at byte 1,
   kind at 0); `corrupt` stays for bad v1 bytes. Test: a v2 shard command fences, applied index unchanged.
4. F4's T2 half: a future header and a future locator type answer 501 through GET (needs a way to store the bytes).
5. F7: src/cluster/levels.h (max_level, write_level = 1), cluster record v3 with the level (tokens.{h,cc}, W2),
   admission record format byte plus both levels (membership_admission.{h,cc}), the raise in membership_root.cc,
   seen_level node-state file, refusals on the five paths; unit test that every command writing N writes D;
   the executable level model as a job. A2's mixed-version cluster test plus a mutant per path.
6. F10/F16: replica_list.cc identity window judged before Journal::recover truncates (needs journal R1's hook),
   W1 rollover; node-state file fixtures (T1).
7. A1 fixtures (T1, T2) per Records row in tests/compat/; A4 the build-test check and the cluster gate at the end.

## Blocked on

Lead, file set:

1. Test registration for tests/compat/. CMakeLists.txt diff, after tests/cluster:
   ```
    		# The cluster's tests (src/cluster) need consensus's transport, hence OpenSSL 3.
    		add_subdirectory(tests/cluster)
   +		# The compatibility fixtures and refusal tests (docs/design/compatibility.md, T1 and T2).
   +		add_subdirectory(tests/compat)
   ```
   tests/compat/CMakeLists.txt (in the set) then registers its tests as tests/cluster's does, and records.sh drops
   its staging line. Until then records.sh stages the test in the job's slot.
2. F4's write-path sites in src/database/shard.cc (outside the set until deposed-turn-held lands). Audit of every
   Data site: the handler's (GET, dump, rebuild, patch, info) and search_views.cc's answer the throw through
   catch_http_errors, 501 or 500, never an empty document; shard_group.cc's apply sites (place_stored, stored_type,
   the version stamp) throw into the apply loop as command.cc's corrupt throws already do (F8 fences both; today
   an unknown header there rewrote the record with only the placed locators, emptying it). shard.cc's
   finalise_write, names_stored, stage_blobs and issue_id parse the caller's new record: a production record is
   always this build's Data, but engine-level tests write opaque bytes ("a", "d") through ShardEndpoint
   (test_cheap_reopen, test_aggregation_shards, maybe more), which now answer unsupported. Recommendation: those
   four treat bytes that are not a Data record as opaque, as today. Diff (shard.cc, plus a helper in data.h):
   ```
   +// Whether `bytes` are a Data record to read: empty bytes and opaque engine data are not (compatibility.md, F4).
   +inline bool is_data_record(std::string_view bytes) noexcept { return !bytes.empty() && bytes.front() == DATABASE_DATA_HEADER_MAGIC; }
   ```
   and in shard.cc `finalise_write`, `names_stored`, `stage_blobs`, `issue_id`: return their "nothing to do"
   answer when `!is_data_record(bytes)`. Alternative: the tests write Data records (outside the set too).
   Branch CI (the full ctest) names the tests this breaks.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | partial (Data record, N5): 270101-213833-5cee45 (records.sh, pending); fails-without 270101-213839-dc3b63 (any-header), 270101-213845-906778 (not-501), pending |
| A2 | <no evidence yet> |
| A3 | 270101-213816-e7d4f9 (test_routing_golden at 46c65d099, pending; round 1's 270101-183235-b52b67 failed on "007", fixed); fails-without 270101-213821-c716fd (no-prefix), 270101-213827-7489d3 (max-excluded), pending |
| A4 | <no evidence yet> |

## Result

<Pending.>

## Rulings I made

- Golden literals are computed outside the code under test (FNV-1a in Python, the client's sortable codec, which
  tests/sortable_xlang.py already proves byte-identical to the C++), so a self-consistent change cannot pass.
- The vectors key both paths an id takes: a typed id field (numeric_key, Serialize::id) and the guessed type of an
  index with no id type yet (get_prefixed_term_id's branch, restated in guessed_key).
- No full suite this round: it runs once at the end (A4), per targeted-tests-while-iterating.
- `"007"` under a numeric id field is refused (ClientError, 400), the code's answer today: the golden test freezes it
  rather than reading it as 7 or as a keyword. Open for the lead (user-visible, not changed here): the typed lookup
  path (handler.cc get_prefixed_term_id, `Cast::cast` then Serialize::id) reads `"007"` as 7 through strtoull, so a
  GET of /idx/007 on a positive-id index finds document 7 while a PUT of it is refused. A local probe of both
  paths also showed `"+7"` and `"07"` cast to 7, and `"0x7"` to 7.0 under a floating id (strtod's hex).
- Data record damage is `errc::corrupt` (the design's named corrupt error), so note_failure marks the shard stale
  and a reopen follows; a newer record is `errc::unsupported`, read_fate `fail`, with the shard untouched.
- Until CMakeLists.txt registers tests/compat, a compat test's runner copies it to tests/test_compat_*.cc in the
  job's slot, which the tests/test_*.cc glob registers; the copy never lands.
