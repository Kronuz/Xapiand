# root-pin-aliases: strata's root holds an application's aliases (a key naming a node), so Xapiand indexes pins and names

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-pin-aliases`.

## Outcome

strata's placement root key space gains one generic family, aliases: `A` + an application's bytes
-> a node id, with put and erase commands, so an application (Xapiand's root-pin-index) can
index its own keys of a node (a key pin, a name) in the same commit as the node record. Unknown
families stay refused. Built by root-pin-index's contributor at strata:b3c20365 (branch
quest/xapiand/root-pin-index in strata); this quest lands it on strata main so Xapiand repins.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 The put and erase alias commands round-trip (encode, decode, apply) with values checked in test/placement/root_records_test.cc, and the committed corpus files decode to the same commands; a decoder given a truncated or over-long alias refuses it (a test per case).
- A2 Applying, snapshotting and replaying a sequence of node and alias commands yields the same root state (a test checking values).
- A3 [artifact] `docs/mechanisms/placement-root.md`: the alias family, its key layout and who writes it.
- A4 The suite passes at the landed code; A5 [ci] CI green.

## Contracts

Provides the root alias family (a persistent root-state format, open until release); root-pin-index lands after it and repins.

## Decisions

- Lead, 2026-12-23: a generic alias family in strata rather than Xapiand-specific families, since placement owns the root key space. One reviewer covers this quest and root-pin-index.

## May land early

None.

## Tasks

Built: strata:b3c20365, cherry-picked onto this quest's branch by the lead. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
