# docs-platform-drift: Docs state macOS-only sync behavior as macOS-only

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status docs-platform-drift`.

## Outcome

Xapiand's docs say which sync behavior is macOS-only and which holds everywhere. Today
`docs/design/xapiand-on-strata.md:353` (and its status copy) and `docs/mechanisms/reader-views.md:72`
state macOS-only behavior (F_FULLFSYNC and the barrier, per the D187 audit, Xapiand
`.scratch/xapiand/platform-audit/xapiand-prospect.md`, asymmetries 6 and 18) as general.

## Acceptance criteria

- A1 [artifact] Each statement the audit names says the platforms it holds on, checked against the
  code it describes (completion's flush modes, `posix_io_options()`); the journal cites the code's
  file:line for each.
- A2 [manual] The lead reads the diff.

## Contracts

None.

## Decisions

- Lead (2026-12-01): the barrier warning text itself lives in completion, outside this quest; if it
  is also wrong, the contributor files it under Blocked on for the lead.

## May land early

Everything: docs only.

## Tasks

- T1 The edits (documentation, economical, medium). (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
