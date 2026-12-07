# arm64-ci-diagnostics: arm64 CI: thread-stacks step and the delete test's restart status

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status arm64-ci-diagnostics`.

## Outcome

arm64.yml's thread-stacks step skips cleanly when no Release binary was built and creates `.scratch/rows-arm64` before writing to it, so a failed build no longer fails the diagnosis step. test_index_delete_node names how a restart ended: its exit code, or minus the signal, and 'never became ready'. From the 2026-12-05 flake sweep (msg-621): Xapiand:903069ba6 and a3e82f30d. The sweep's two signal-handler diagnostics (3ae805f4a, 3248a5525) are dropped: they found the cause (traceback-arm64-unwind fixes it) and call fopen and sscanf inside a signal handler.

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] Xapiand's CI and the arm64 workflow are green at the landed head.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): owner's plan (msg-623 c) asked to land fix/arm64-ci-flakes and keep or drop its diagnostics once traceback lands: keep the exit status, drop the handler. arm64.yml's change touches a diagnosis step only, no gate. tests/test_index_delete_node.cc is also in cluster's set (cluster changes line 411 only); started with --force, whichever lands second merges.

## May land early

None.

## Tasks

None: the branch is complete.
