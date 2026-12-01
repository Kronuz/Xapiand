# drop-open-verify: journal

State: blocked on lead: the pins lack field-check-at-map (move strata and prospect pins first)
Quest: .campaign/xapiand/quests/drop-open-verify.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Premise check done; no code changed.

## Next

1. After the lead moves the pins: delete verify_fields from borrow, acquire, open_index (keep check()); A1 corrupt-index test + --fails-without; A2 strict A/A open of a 4-segment index (master vs branch); A3 suite check.

## Blocked on

The premise fails. CMakeLists.txt:763 pins strata 7a4284c4cdb2 and :764 pins prospect eef601dce70.
- strata 7a4284c4 has no `check_fields` anywhere (git grep empty). Strata main carries field-check-at-map: c7debe2f "Check a segment's field ids wherever it maps" (plus 239d51e4, da075624 mutant, 539fa10e docs); 9 commits after the pin, in main at 58dca8ef.
- prospect eef601dce70 defines `fielddict::check_fields` but "no caller yet" (docs/mechanisms/fields.md:122); the forwarding, abfeeda "Forward check_fields from the inverted reader" and c4e3e64/5ac2314 (prospect-check-fields), is 48 commits after the pin, in prospect main 885f786.
- Dropping verify_fields now would leave open paths unchecked (corrupt index read).
Decision for the lead: bump strata to >= c7debe2f (main 58dca8ef) and prospect to >= abfeeda (main 885f786), via the pin quest; prospect main's own strata pin is 86fe7c47, check the two agree. Then relaunch this quest. Recommendation: bump both to main in one pin quest, then rerun.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When ready for review: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
