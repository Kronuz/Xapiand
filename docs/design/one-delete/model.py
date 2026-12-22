"""The delete of an index on a cluster of one, as an executable model (docs/design/one-delete.md, M1).

Enumerates every interleaving, within budgets, of a two-shard index's DELETE, writes to either shard, one failure
of a delete step, one crash with its start, and a retried DELETE, under three designs:

  tombstone  one-delete: the DELETE commits a tombstone at the node's own root; this node's leave drops the
             record's groups under its gate with a `leave.` intent, then acks (the erase). pass_gates answers a
             write 503 while the tombstone stays, and a request that meets it starts the leave again.
  drop_here  round 97 (cluster as landed): a gate, an `index.` intent naming each key's live group, the drop
             decided at the first pin, then each shard, the record (unless created_again), the settings; a failure
             past the first pin releases the gate and keeps the intent; a closed root founds a missing key's
             replica with the record's group (pool.cc:1094-1100).
  local      a node-local (`.`) path: no record; the gate held inline to its end, a `leave.`-shaped intent keyed
             by group; a failure past the drop releases the gate and keeps the intent.

A write comes through one of two fences. A view's write passes `pass_gates`, which reads the record
(`search_views.cc:2956`). A save (a foreign schema's save, `schemas_lru.cc:184-189`, and `--restore`,
`handler.cc:1149`) skips `pass_gates` and resolves with `creates`, so through `ShardMap::place`, which refuses a
tombstoned record (the F1 fix). Behind both, the pool's `found` refuses a missing replica of a tombstoned record
(`pool.cc:1075-1077`; a plain path's `create_index`, `membership_root.cc:715-717`).

Mutants of tombstone:
  unfenced     pass_gates reads no tombstone on a closed node (`Server::record` answering `closed`, as today).
  placed       `place` answers `placed` for a tombstoned record (`shard_map.cc:789-800`, as today): a save skips it.
  by_path      the leave and its resume drop whatever group is at a key.
  noreconcile  the start runs no `reconcile` (`manager.cc:1237`): a tombstone waits for a request.
  droprec      the start's finish erases the record by path (`drop_record` kept in `finish`).

Safety, at every reachable state: a write acknowledged after the last delete decision it could have preceded is
never lost (`lost`: no replica holds it and no delete was decided after its ack). Completion, from every reachable
state: running the pending work alone (steps, a request that meets a tombstone, a start for a kept intent) ends with
no intent, no tombstone, and no replica of a deleted incarnation's groups.

Restart, at every reachable state: a crash and the start's own work, with no request, ends the delete (A2's restart
row reads the root before any request).

Usage: model.py [base|F1|F2|F3] (default: all rows). Exits 0 when every selected row's expected outcome holds:
  base  tombstone never loses, always completes and restarts; drop_here loses (X3); local loses only with a failure
        injected (Q1); by_path never loses on one node (keying is not load-bearing there).
  F1    placed loses only with a failed leave that left a replica; tombstone, with saves, never does.
  F2    unfenced never loses without a failure (found refuses): its loss needs a failed leave with a replica left.
  F3    noreconcile leaves a tombstone a restart alone does not finish (the restart test's mutant is caught);
        droprec does not (the old mutant is not).
"""

from __future__ import annotations

import sys
from collections import deque
from collections.abc import Callable, Iterator
from dataclasses import dataclass, replace

KEYS = 2
DOCS = ("a", "b")

Rep = tuple[int, frozenset[str]] | None  # a key's replica: its group and documents
Rec = (
    tuple[int, bool, tuple[int, ...]] | None
)  # the root's record: incarnation, tombstoned, groups


@dataclass(frozen=True)
class S:
    rec: Rec
    reps: tuple[Rep, ...]
    settings: int | None  # the incarnation the settings documents belong to
    intent: (
        tuple[int, ...] | None
    )  # the groups a kept or running intent names, per key (0: no group)
    pc: (
        int | None
    )  # the running delete's or leave's next step (its gate held where the design says)
    resume: (
        int | None
    )  # a start's finish of a kept intent (its gate claimed): next step
    decided: int  # delete decisions so far (a commit, or round 97's first pin)
    dead: frozenset[int]  # groups of the incarnations a delete decided
    acked: frozenset[
        tuple[str, int]
    ]  # documents acknowledged, with `decided` at their ack
    next_group: int
    next_inc: int
    deletes: int
    writes: int
    fails: int
    crashes: int


def initial(design: str, fails: int, crashes: int) -> S:
    reps: tuple[Rep, ...] = ((1, frozenset({"z"})), (2, frozenset({"z"})))
    rec: Rec = None if design == "local" else (1, False, (1, 2))
    return S(
        rec,
        reps,
        1,
        None,
        None,
        None,
        0,
        frozenset(),
        frozenset({("z", 0)}),
        3,
        2,
        2,
        2,
        fails,
        crashes,
    )


def drop(s: S, k: int, group: int) -> S:
    rep = s.reps[k]
    if rep is None or (group != 0 and rep[0] != group):
        return s  # not found: done
    return replace(s, reps=s.reps[:k] + (None,) + s.reps[k + 1 :])


def decide(s: S, groups: tuple[int, ...]) -> S:
    return replace(s, decided=s.decided + 1, dead=s.dead | {g for g in groups if g})


def live_groups(s: S) -> tuple[int, ...]:
    return tuple(rep[0] if rep is not None else 0 for rep in s.reps)


# ---- the designs' steps: (state) -> state, for the running task (pc) and a start's resume ----


def tombstone_step(s: S, keyed: bool = True) -> S:
    pc, rec = s.pc, s.rec
    if pc == 0:  # under its remove gate, the leave reads the record
        if rec is None or not rec[1]:
            return replace(s, pc=None)  # no tombstone: left already
        return replace(s, intent=rec[2], pc=1)
    if pc in (1, 2):
        assert s.intent is not None
        group = s.intent[pc - 1] if keyed else 0
        return replace(drop(s, pc - 1, group), pc=pc + 1)
    if pc == 3:
        return replace(s, settings=None, pc=4)
    if pc == 4:
        return replace(s, intent=None, pc=5)  # the gate is released here
    if pc == 5:  # the ack at the stamp read: the last holder's is the erase
        return replace(s, rec=None if rec is not None and rec[1] else rec, pc=None)
    raise AssertionError(pc)


def drop_here_step(s: S) -> S:
    pc, intent = s.pc, s.intent
    if pc == 0:
        return replace(
            decide(s, live_groups(s)), intent=live_groups(s), pc=1
        )  # gate held: no write between
    assert intent is not None
    if pc == 1:  # the first pin returns: past it, a failure keeps the intent
        return replace(drop(s, 0, intent[0]), pc=2)
    if pc == 2:
        return replace(drop(s, 1, intent[1]), pc=3)
    again = any(
        rep is not None and g and rep[0] != g for rep, g in zip(s.reps, intent)
    )  # created_again
    if pc == 3:
        return replace(s, rec=s.rec if again else None, pc=4)
    if pc == 4:
        return replace(s, settings=s.settings if again else None, pc=5)
    if pc == 5:
        return replace(s, intent=None, pc=None)
    raise AssertionError(pc)


def local_step(s: S) -> S:
    pc, intent = s.pc, s.intent
    if pc == 0:
        return replace(
            decide(s, live_groups(s)), intent=live_groups(s), pc=1
        )  # gate held: no write between
    assert intent is not None
    if pc == 1:
        return replace(drop(s, 0, intent[0]), pc=2)
    if pc == 2:
        return replace(drop(s, 1, intent[1]), pc=3)
    if pc == 3:
        return replace(s, settings=None, pc=4)
    if pc == 4:
        return replace(s, intent=None, pc=None)
    raise AssertionError(pc)


def resume_step(design: str, s: S) -> S:
    """A start's finish of a kept intent, under its claimed gate; the tombstone's reconcile follows it."""
    r, intent = s.resume, s.intent
    assert intent is not None
    if r in (1, 2):
        group = 0 if design == "by_path" else intent[r - 1]
        return replace(drop(s, r - 1, group), resume=r + 1)
    again = any(rep is not None and g and rep[0] != g for rep, g in zip(s.reps, intent))
    if r == 3:
        if design == "droprec" or (design == "drop_here" and not again):
            s = replace(s, rec=None)
        keep = design == "drop_here" and again
        return replace(s, settings=s.settings if keep else None, resume=4)
    if r == 4:
        return replace(s, intent=None, resume=None, pc=reconcile(design, s))
    raise AssertionError(r)


def reconcile(design: str, s: S) -> int | None:
    """The start's leaves: a tombstone naming this node starts its leave."""
    if design == "noreconcile":
        return None
    return 0 if design in TOMBSTONE and s.rec is not None and s.rec[1] else None


TOMBSTONE = {"tombstone", "unfenced", "placed", "by_path", "noreconcile", "droprec"}
STEPS: dict[str, Callable[[S], S]] = {
    "tombstone": tombstone_step,
    "unfenced": tombstone_step,
    "placed": tombstone_step,
    "noreconcile": tombstone_step,
    "droprec": tombstone_step,
    "by_path": lambda s: tombstone_step(s, keyed=False),
    "drop_here": drop_here_step,
    "local": local_step,
}


def gate_held(design: str, s: S) -> bool:
    if s.resume is not None:
        return True
    if s.pc is None:
        return False
    return design not in TOMBSTONE or s.pc <= 4


def fails_at(design: str, pc: int) -> bool:
    """A failure there keeps the intent and releases the gate (before it, the intent goes: nothing was dropped)."""
    return pc >= (1 if design in TOMBSTONE else 2)


# ---- events ----


def events(design: str, s: S) -> Iterator[tuple[str, S]]:
    step = STEPS[design]
    if s.pc is not None:
        yield f"step {s.pc}", step(s)
        if s.fails and fails_at(design, s.pc):
            yield f"fail at {s.pc}", replace(s, pc=None, fails=s.fails - 1)
    if s.resume is not None:
        yield f"resume {s.resume}", resume_step(design, s)
    if s.crashes and (s.pc is not None or s.resume is not None or s.intent is not None):
        t = replace(s, pc=None, crashes=s.crashes - 1)
        t = (
            replace(t, resume=1)
            if t.intent is not None
            else replace(t, resume=None, pc=reconcile(design, t))
        )
        yield "crash and start", t
    if s.deletes and s.pc is None and s.resume is None:
        yield from delete(design, s)
    if s.writes and not gate_held(design, s):
        for doc in DOCS:
            if any(d == doc for d, _ in s.acked):
                continue
            for k in range(KEYS):
                for via in VIAS if design in TOMBSTONE else VIAS[:1]:
                    yield from write(
                        design, replace(s, writes=s.writes - 1), doc, k, via
                    )


def delete(design: str, s: S) -> Iterator[tuple[str, S]]:
    t = replace(s, deletes=s.deletes - 1)
    if design in TOMBSTONE:
        if s.rec is None:
            return  # 404, nothing touched
        if s.rec[1]:
            yield "DELETE (tombstoned: nudge)", replace(t, pc=0)
            return
        yield (
            "DELETE (commit)",
            replace(decide(t, s.rec[2]), rec=(s.rec[0], True, s.rec[2]), pc=0),
        )
        return
    if design == "drop_here" and s.rec is None:
        return
    if design == "local" and s.settings is None and all(rep is None for rep in s.reps):
        return
    yield "DELETE", replace(t, pc=0)


VIAS = (
    "view",
    "save",
)  # pass_gates' writers; the writers that skip it and resolve with `creates`


def write(
    design: str, s: S, doc: str, k: int, via: str = "view"
) -> Iterator[tuple[str, S]]:
    rec = s.rec
    tombstoned = design in TOMBSTONE and rec is not None and rec[1]
    if tombstoned and via == "view" and design != "unfenced":
        if s.pc is None and s.resume is None:
            yield f"write {doc}@{k}: 503 (meets the tombstone: leave)", replace(s, pc=0)
        return
    if tombstoned and via == "save" and design != "placed":
        return  # place refuses a tombstoned record: 503, nothing touched
    if tombstoned and s.reps[k] is None:
        return  # found refuses a missing replica of a tombstoned record: 503
    groups: tuple[int, ...]
    if design == "local":
        if s.settings is None:
            s = replace(s, settings=s.next_inc, next_inc=s.next_inc + 1)
        groups = tuple(
            s.next_group + i for i in range(KEYS)
        )  # a new local draw where no replica is
        s = replace(s, next_group=s.next_group + KEYS)
    elif rec is None:  # the create: the root records new groups
        groups = tuple(s.next_group + i for i in range(KEYS))
        s = replace(
            s,
            rec=(s.next_inc, False, groups),
            settings=s.next_inc,
            next_inc=s.next_inc + 1,
        )
        s = replace(s, next_group=s.next_group + KEYS)
    else:
        groups = rec[2]  # a live record founds a missing replica with its group
    rep = s.reps[k]
    rep = (groups[k], frozenset({doc})) if rep is None else (rep[0], rep[1] | {doc})
    s = replace(
        s,
        reps=s.reps[:k] + (rep,) + s.reps[k + 1 :],
        acked=s.acked | {(doc, s.decided)},
    )
    yield f"write {doc}@{k} ({via}): acked", s


# ---- checks ----


def lost(s: S) -> list[str]:
    held = set().union(*(rep[1] for rep in s.reps if rep is not None))
    return [doc for doc, at in s.acked if doc not in held and s.decided == at]


def completes(design: str, s: S) -> bool:
    """The pending work alone, with no new failure, crash, write or delete, ends the delete."""
    s = replace(s, fails=0, crashes=0, writes=0, deletes=0)
    for _ in range(64):
        if s.pc is not None:
            s = STEPS[design](s)
        elif s.resume is not None:
            s = resume_step(design, s)
        elif design in TOMBSTONE and s.rec is not None and s.rec[1]:
            s = replace(s, pc=0)  # a request meets it, or the start's reconcile
        elif s.intent is not None:
            s = replace(s, resume=1)  # the next start
        else:
            break
    tomb = s.rec is not None and s.rec[1]
    stale = any(rep is not None and rep[0] in s.dead for rep in s.reps)
    return (
        s.pc is None
        and s.resume is None
        and s.intent is None
        and not tomb
        and not (stale and design in TOMBSTONE)
    )


def restarts(design: str, s: S) -> bool:
    """A crash here, then the start's own work alone (no request), ends the delete: no intent, no tombstone."""
    s = replace(s, pc=None, fails=0, crashes=0, writes=0, deletes=0)
    s = (
        replace(s, resume=1)
        if s.intent is not None
        else replace(s, resume=None, pc=reconcile(design, s))
    )
    for _ in range(64):
        if s.pc is not None:
            s = STEPS[design](s)
        elif s.resume is not None:
            s = resume_step(design, s)
        else:
            break
    return s.intent is None and not (s.rec is not None and s.rec[1])


Explored = tuple[int, list[str] | None, int, int]


def explore(design: str, fails: int, crashes: int) -> Explored:
    start = initial(design, fails, crashes)
    parent: dict[S, tuple[S, str] | None] = {start: None}
    queue = deque([start])
    first: list[str] | None = None
    stuck = unstarted = 0
    while queue:
        s = queue.popleft()
        if not completes(design, s):
            stuck += 1
        if not restarts(design, s):
            unstarted += 1
        if lost(s) and first is None:
            trace, at = [], s
            while parent[at] is not None:
                before, label = parent[at]  # type: ignore[misc]
                trace.append(label)
                at = before
            first = list(reversed(trace)) + [f"lost {lost(s)}"]
        for label, t in events(design, s):
            if t not in parent:
                parent[t] = (s, label)
                queue.append(t)
    return len(parent), first, stuck, unstarted


# (design, failures, crashes): (loses an acknowledged write, every state completes, every state's restart completes);
# `need` is a label every first loss must hold (F2: the loss needs a failed leave).
Row = tuple[str, int, int]
ROWS: dict[str, dict[Row, tuple[bool, bool, bool]]] = {
    "base": {
        ("tombstone", 1, 1): (False, True, True),
        ("tombstone", 0, 2): (False, True, True),
        ("drop_here", 1, 1): (True, True, True),
        ("local", 1, 1): (True, True, True),
        ("local", 0, 2): (False, True, True),
        ("by_path", 1, 1): (False, True, True),
    },
    "F1": {
        ("tombstone", 1, 1): (
            False,
            True,
            True,
        ),  # saves included: place refuses the tombstone
        ("placed", 0, 2): (False, True, True),  # found alone refuses a missing replica
        ("placed", 1, 1): (
            True,
            True,
            True,
        ),  # a failed leave left a replica: the save lands in it
    },
    "F2": {
        ("unfenced", 0, 2): (
            False,
            True,
            True,
        ),  # D2's window is unreachable: found refuses
        ("unfenced", 1, 1): (
            True,
            True,
            True,
        ),  # X3: a failed leave left a replica; the safety fails-without
    },
    "F3": {
        ("tombstone", 1, 1): (False, True, True),
        ("noreconcile", 1, 1): (
            False,
            True,
            False,
        ),  # a restart leaves the tombstone: the test catches it
        ("noreconcile", 0, 2): (False, True, False),
        ("droprec", 1, 1): (
            False,
            True,
            True,
        ),  # the old mutant: nothing tells it apart on one node
        ("droprec", 0, 2): (False, True, True),
    },
}
NEED = {("placed", 1, 1): "fail at", ("unfenced", 1, 1): "fail at"}


def main(argv: list[str]) -> int:
    chosen = argv or list(ROWS)
    ok = True
    for name in chosen:
        print(f"[{name}]")
        for (design, fails, crashes), (loses, done, restart) in ROWS[name].items():
            states, first, stuck, unstarted = explore(design, fails, crashes)
            need = NEED.get((design, fails, crashes))
            good = (
                (first is not None) == loses
                and (stuck == 0) == done
                and (unstarted == 0) == restart
                and (
                    need is None
                    or (first is not None and any(need in step for step in first))
                )
            )
            ok &= good
            verdict = "loses" if first else "never loses"
            print(
                f"  {design:11} fails={fails} crashes={crashes}: {states} states, {verdict}, {stuck} not completing,"
                f" {unstarted} not finished by a restart alone [{'as expected' if good else 'UNEXPECTED'}]"
            )
            if first:
                print("      first loss: " + "; ".join(first))
    print("RESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
