# compat-xapiand: journal

State: waiting on jobs (evidence round at 530b3bccd; ids follow) 270101-183235-b52b67 270101-183247-ea1210 270101-183254-1a650d
Quest: .campaign/xapiand/quests/compat-xapiand.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 (530b3bccd): A3. tests/test_routing_golden.cc (auto-registered by the tests/test_*.cc glob) pins
  ID_BUCKETS, MAX_NUMERIC_ID, the Q prefix, FNV-1a 64 (three full hashes), numeric_id, id_bucket, bucket_shard and
  id_shard for n = 1, 2, 3, 5, 1024, next_auto_id, and the raw-id to key paths (numeric_key, Serialize::id for
  positive/integer/floating/keyword, the guessed id type). Literals come from an independent FNV-1a and
  contrib/python/xapiand-py/xapiand/sortable.py (generator: ~/.scratch/xapiand/compat-xapiand/golden.py), never
  from the code. tests/compat/routing_golden.sh [MUTANT] builds and runs it; mutants `no-prefix` (utils.cc
  key_placement_hash drops the prefix) and `max-excluded` (handler.cc numeric_id refuses MAX_NUMERIC_ID).

## Next

1. F4 Data record (data.h/.cc): header byte 0x11 is version 1; another header byte or a locator type outside the
   six throws the unsupported error; any other parse failure a named corrupt error; parse never clears the
   locators. Before the code: audit every `Data{...}`/`Data(...)` site for what a throw does there. Sites outside
   the set: shard_group.cc:158, :184, :492 (apply path: an unsupported there must fence, F8), shard.cc:299, :475,
   :1244, :1262. In the set: handler.cc (GET, dump, rebuild, patch paths). Needs the Blocked-on error kind first.
2. N5: the unsupported error kind and its one HTTP status (Blocked on, item 2), mapped in http_utils.h.
3. F13: `_ngram: true` answers 400 (schema/feed.cc:183-190), and D203 Q1's markers: a value-encoding version and
   a version per analyzer (tokenizer, stemmer, stopword list) in the index's schema metadata, generalizing D137's
   stopword fingerprint (src/stopper.cc:181-194). Tests in tests/compat/ once item 1 of Blocked on lands.
4. F8 Xapiand side: command.cc's unknown version/kind throw unsupported, not errc::corrupt (N8: version at byte 1,
   kind at 0); `corrupt` stays for bad v1 bytes. Test: a v2 shard command fences, applied index unchanged.
5. F7: src/cluster/levels.h (max_level, write_level = 1), cluster record v3 with the level (tokens.{h,cc}, W2),
   admission record format byte plus both levels (membership_admission.{h,cc}), the raise in membership_root.cc,
   seen_level node-state file, refusals on the five paths; unit test that every command writing N writes D;
   the executable level model as a job. A2's mixed-version cluster test plus a mutant per path.
6. F10/F16: replica_list.cc identity window judged before Journal::recover truncates (needs journal R1's hook),
   W1 rollover; node-state file fixtures (T1).
7. A1 fixtures (T1, T2) per Records row in tests/compat/; A4 the build-test check and the cluster gate at the end.

## Blocked on

Lead, file set (nothing here blocks round 1):

1. Test registration for tests/compat/ (needed from Next 1 on). CMakeLists.txt diff, after tests/cluster:
   ```
    		# The cluster's tests (src/cluster) need consensus's transport, hence OpenSSL 3.
    		add_subdirectory(tests/cluster)
   +		# The compatibility fixtures and refusal tests (docs/design/compatibility.md, T1 and T2).
   +		add_subdirectory(tests/compat)
   ```
   tests/compat/CMakeLists.txt (in the set) then registers its tests as tests/cluster's does.
2. N5's error kind lives in src/engine/error.h (not in the set). Diff:
   ```
    	corrupt,           // the stored data failed its integrity checks
   +	unsupported,       // a known format at a version or kind this build does not read; never damage (compatibility.md D1)
   ```
   plus `case errc::unsupported: return "unsupported";` in to_string; read_fate keeps the default `fail` (not
   close_fail: the shard is sound, the bytes are newer). Recommendation for its one status (user-visible, so
   yours): 501 Not Implemented, with the format, version found and window read in the body. Alternatives: 500
   (reads as a server bug), 422 (reads as the client's fault).
3. F4's throw reaches shard_group.cc and shard.cc (Next 1); those join the set, or their catch sites stay as they
   are if the audit shows the throw already fences there.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | 270101-183235-b52b67 (test_routing_golden, pending); fails-without 270101-183247-ea1210 (no-prefix), 270101-183254-1a650d (max-excluded), pending |
| A4 | <no evidence yet> |

## Result

<Pending.>

## Rulings I made

- Golden literals are computed outside the code under test (FNV-1a in Python, the client's sortable codec, which
  tests/sortable_xlang.py already proves byte-identical to the C++), so a self-consistent change cannot pass.
- The vectors key both paths an id takes: a typed id field (numeric_key, Serialize::id) and the guessed type of an
  index with no id type yet (get_prefixed_term_id's branch, restated in guessed_key).
- No full suite this round: it runs once at the end (A4), per targeted-tests-while-iterating.
