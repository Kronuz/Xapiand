# ca-replace-root-perm: ca_replace's process tests pass when ctest runs as root (FreeBSD)

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status ca-replace-root-perm`.

## Outcome

tests/cluster/test_ca_replace.py's process cases pass when ctest runs as root, as FreeBSD CI does. Today crash-save,
cold-trusting and cold-resigning fail on every FreeBSD master run since cert-ca-replace landed (Xapiand:409fab518)
with `PermissionError: [Errno 13] ... build/tests/cluster/ca-one.<pid>.pem`: `pins()` (test_ca_replace.py:334)
writes `ca-one.<pid>.pem` to `state.parents[2].parent`, outside the case's work directory that `as_node_user` hands
to `nobody`.

## Acceptance criteria

- A1 `pins()` writes its scratch file inside the case's own work directory (removed with it), and the three cases
  pass on macOS and Linux CI: [ci] CI green at the landed commit.
- A2 [manual] The lead confirms from FreeBSD's failing master run that the three cases fail on PermissionError at
  the path the fix moves (`ca-one.<pid>.pem` beside the build's tests directory). freebsd.yml runs only on master
  pushes, so FreeBSD's run after the landing is the lead's post-landing check (hunt.md), not landing evidence.

## Contracts

None (test-only).

## Decisions

The lead: test-only; no product change.

## May land early

None.

## Tasks

T1 the whole quest (maintenance, Sonnet, medium).
