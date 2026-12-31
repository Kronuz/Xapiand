# ca-replace-test-races: cert-ca-replace's process tests judge what the cluster settled, not a sample's timing

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status ca-replace-test-races`.

## Outcome

tests/cluster/test_ca_replace.py's process cases (`cluster_ca_replace_process_*`, registered at
tests/cluster/CMakeLists.txt:155 with a 400 s timeout) pass under CI's ASan and TSan jobs and on FreeBSD whenever
the product is right. Today a different case fails in about half of recent CI runs, on branches that touch no
cluster code and on master: partition-K5's pair check sampled a node under B while node1's bundle held only A;
cold-resigning judged "every node loads [B, A] until settle" when the record settled in 11.4 s before a sample was
judged; live and cold-resigning under ASan (linearizable-get-rejected 46c0cf1db); down-during timed out at 400 s on
FreeBSD (run 52840144070); stall-control under TSan (52776138367). hunt.md's row "cert-ca-replace's process tests
flake under CI's ASan unit job" holds the runs.

## Acceptance criteria

- A1 [artifact] Each failing case's cause named in the journal at file:line, from the CI logs and a local repro
  (ASan build, the case under load): a sampling race in the test, or a product defect.
- A2 Each test-race cause fixed by judging a state the cluster reaches (wait for the record to settle, then check
  every node; or check the invariant at every sample instead of a timed window), never by a longer sleep or a wider
  timeout alone: the cases 20x each under a local ASan build in a loaded suite (`ctest -j4` beside the cluster
  suite), zero failures.
- A3 [artifact] A product defect, if A1 finds one, is not fixed here: it is written under Blocked on with its evidence, and
  the lead plans its quest.
- A4 [ci] CI green at the landed commit.

## Contracts

None: test code only.

## Decisions

The lead: no case is deleted, skipped or narrowed; a timeout changes only with a measured reason.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high: diagnosis first).
