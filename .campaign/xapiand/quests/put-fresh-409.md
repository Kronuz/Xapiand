# put-fresh-409: a PUT of a new document id is stored, never answered 409 version mismatch

Risk: high (write correctness under concurrency). The lead writes this quest; contributors read it and never edit
it. Its machine state (status, branch, checks, reviews) is in `state.json`: `campaign status put-fresh-409`.

## Outcome

cluster-gate-rows' R8 smoke (job 261230-224126-f5f91f, master code: the branch changes no src/) ingested a corpus
into 3 local processes with concurrent writers: 4 PUTs of fresh ids (d3, d11, d13, d21) got 409 "Version mismatch"
on their first attempt and were never stored (ingest at ack=none: 1; at quorum: 3). A PUT with no expected version
of an id that does not exist has nothing to conflict with, so a 409 is a wrong answer and the client is told its
write is refused. Candidates in the code: the version-conflict retries that give up after a count
(src/database/handler.cc:685, :780, :836, :918; src/index_resolver_lru.cc:942) and the schema update's own version
conflict (src/database/schemas_lru.cc:918-958), which a first write of a new field under concurrent writers can hit.
When this lands, a PUT without an expected version is stored or answered with a truthful error (503 retry-safe only
if it applied nothing), never 409, under any concurrency.

## Acceptance criteria

- A1 [artifact] The cause in the journal at file:line: which conflict the 409 carries (the document's, the
  schema's, the index settings') and why a retry count is the wrong mechanism for it, from a local repro (the R8
  driver's ingest, `harness/cluster/rows.sh compare`, on cluster-gate-rows' branch, or a reduced test).
- A2 A test that runs concurrent first writes of new ids (with new fields, so the schema grows) on one process and
  on 3 processes, and checks every write is stored and read back by value and no answer is 409; it fails without
  the fix (FAIL lines at a mutant ref).
- A3 The fix is the cause's: no larger retry count, no wider bound.
- A4 TSan of the new test and the handler's write tests, 25 runs, one job.
- A5 [ci] CI green at the landed commit.

## Contracts

The 409 answer stays for a write whose expected version does not match.

## Decisions

The lead: a fix in a file outside the set goes under Blocked on.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high: diagnosis first).
