#!/usr/bin/env python3
"""Shard-group host orderings (docs/design/shard-group-host.md), checked exhaustively.

A. A founder writes its marker before its host row. Restart deletes a row no marker names.
   Checked: a vote given before a crash is never given again in the same term.
B. A drop commits in the shard group before the root erases the record. Checked over every
   set of members down during the drop: once the drop is acknowledged, no write commits in
   the dropped group, even when the down members return before they hear the root.
C. A member that leaves (a drop or its removal) turns its marker into a tombstone before its
   directory goes, and keeps it until the root's record no longer names it. Checked at every crash
   point: the member never founds the group again.

Each ordering is run as designed and as its mutant.

Part 2 runs the durability review's scenarios S1-S7 (R1-R6) under the old rules and the revised
ones: the three-outcome root read, the record's lag, path reuse, missed leave calls and a salvage
that lost a creation. Part 3 mutates each revised rule and requires its scenario to fail.

Exit 0 when every designed order holds, every old rule fails its scenario, every revised rule holds
and every mutant is caught.
"""
import itertools
import sys


def founding(order):
    """A: crash after each step of a rf 3 founder's create, then restart and a rival's vote request."""
    steps = {"marker_first": ["marker", "row", "vote"], "row_first": ["row", "vote", "marker"]}[order]
    bad = []
    for k in range(len(steps) + 1):
        marker, row, vote, voted = False, False, None, False
        for step in steps[:k]:
            if step == "marker":
                marker = True
            elif step == "row":
                row = True
            else:
                vote, voted = "X", True
        if row and not marker:  # start: a row no marker names maps to no path; it is deleted
            row, vote = False, None
        if not marker:  # open: the record names this node a voter, no marker here
            marker = True
        if not row:  # a marker, no row, an empty index: founded, with no vote yet
            row, vote = True, None
        if voted and vote is None:  # candidate Y asks for the term X was granted
            bad.append(f"{order}: crash after {steps[:k]}: the vote for X is lost and Y is granted")
    return bad


def dropping(order, nodes=("A", "B", "C")):
    """B: every down set during a rf 3 drop; the down members return before hearing the root."""
    bad = []
    for r in range(len(nodes) + 1):
        for down in itertools.combinations(nodes, r):
            up = [n for n in nodes if n not in down]
            if order == "group_first" and len(up) < 2:
                continue  # the drop entry cannot commit: the delete is not acknowledged
            # group_first: the up members applied the drop and left. record_first: the root erased
            # the record, and (at best) every up member heard it at once and left.
            serving = set(down)
            if len(serving) >= 2:
                bad.append(f"{order}: down {list(down)}: {sorted(serving)} commit a write after the acknowledged drop")
    return bad


def leaving(tombstone):
    """C: a member's crash after each step of leaving (a committed drop or its removal), then restart
    and an open while the root's record still names it, as it does until the root hears."""
    steps = (["tombstone"] if tombstone else []) + ["close", "rename", "delete_row", "remove_files"]
    if not tombstone:
        steps.append("remove_marker")
    bad = []
    for k in range(len(steps) + 1):
        marker, row, data, moved = "live", True, True, False
        for step in steps[:k]:
            if step == "tombstone":
                marker = "dropped"
            elif step == "rename":
                data, moved = False, True
            elif step == "delete_row":
                row = False
            elif step == "remove_files":
                moved = False
            elif step == "remove_marker":
                marker = None
        if moved:  # start: finish_drops ends a move: the row goes, then the files
            row, moved = False, False
        # a frame, a request or start's reconciliation opens the replica
        if marker == "live" and row:
            continue  # recovers and replays what it committed: it leaves again
        founds = (marker == "live" and not row and not data) or (marker is None and not row)
        if founds:
            bad.append(f"tombstone={tombstone}: crash after {steps[:k]}: the member that left founds the group again")
    return bad


# Part 2 (durability review R1-R6, N3): one node's replicas against the root's reads, the record's
# lag, path reuse, lost leave calls and a root salvage. Each scenario explores every event sequence
# up to a horizon under the old rules (Xapiand:e107ed565) and the revised ones (D5, D7, D8 as
# revised). It passes when the old rules reach a violation and the revised ones reach none.

import copy

# A root read either answers, at a named root index, with what the root holds, or is unknown
# (no leader, past its deadline, a corrupt record).
ANSWERED, UNKNOWN = "answered", "unknown"
OUTCOMES = (ANSWERED, UNKNOWN)


class World:
    def __init__(self):
        self.config = {}      # group -> {(node, member)}: the group's committed membership
        self.dropped = set()  # groups whose drop entry committed
        self.has_drop = {}    # group -> nodes whose log holds the drop entry
        self.record = {}      # path -> (group, {nodes}): the root's record, which may lag the group
        self.pending = set()  # (node, group, reason): the root's pending leaves (revised)
        self.marker = {}      # (node, path) -> [group, member, "live" | "unclaimed" | "tomb"]
        self.rows = set()     # (node, group, member): host rows
        self.files = {}       # (node, path) -> the group whose strata/ state is there
        self.bad = []

    def evidence(self, node, group, member):
        """Positive evidence (B43): a committed drop, or a membership that excludes this member."""
        return group in self.dropped or (node, member) not in self.config.get(group, set())


def read(w, rev, path, outcome):
    """The record at `path`. The built API folds absent and unknown into one nullopt
    (shard_map.cc:206, :271); the revised read keeps "unknown" apart from an answer."""
    if outcome == UNKNOWN:
        return None if rev == "old" else UNKNOWN
    return w.record.get(path)


def finish(w, node, path):
    """A tombstone's remaining steps: rows, then files."""
    group = w.marker[(node, path)][0]
    w.rows = {r for r in w.rows if r[:2] != (node, group)}
    if w.files.get((node, path)) == group:
        del w.files[(node, path)]


def leave(w, node, path):
    """A member's leave: tombstone, close, move, rows, files. Deleting needs positive evidence."""
    group, member, _ = w.marker[(node, path)]
    if not w.evidence(node, group, member):
        w.bad.append(f"{node} deletes its replica of {group} with no committed drop or removal")
    w.marker[(node, path)] = [group, member, "tomb"]
    finish(w, node, path)


def ack(w, rev, node, path, outcome):
    """Revised: the ack erases this node's pending leave (a root write). The tombstone goes once an
    answered read shows neither a record naming this replica nor a pending leave for it."""
    group = w.marker[(node, path)][0]
    if outcome == UNKNOWN:
        return
    w.pending = {p for p in w.pending if p[:2] != (node, group)}
    rec = w.record.get(path)
    if not (rec and rec[0] == group and node in rec[1]):
        del w.marker[(node, path)]


def ask_group(w, node, group, member, answers):
    return "excluded" if answers and (node, member) not in w.config.get(group, set()) else "unknown"


def reconcile(w, rev, node, event, outcome, answers=True):
    """D8 at `event` ("start" or "epoch"), one scan of this node's markers."""
    for (n, path), (group, member, state) in sorted(w.marker.items()):
        if n != node:
            continue
        rec = read(w, rev, path, outcome)
        if rev == "old":
            if state == "live" and event == "start":
                if not (rec and rec[0] == group):
                    leave(w, node, path)  # D8 row 2: gone, or another group
            elif state == "tomb":
                if event == "start":
                    finish(w, node, path)  # the crash table: a dropped marker finishes its steps
                if not rec or rec[0] != group or node not in rec[1]:
                    del w.marker[(node, path)]  # "no longer names this replica"
            continue
        if rec == UNKNOWN:
            continue  # no answer decides nothing
        if state == "tomb":
            finish(w, node, path)
            ack(w, rev, node, path, outcome)
        elif (node, group, "dropped") in w.pending:
            leave(w, node, path)
            ack(w, rev, node, path, outcome)
        elif event == "epoch" and (node, group, "removed") not in w.pending:
            continue  # an epoch move reads the pending leaves only (N4)
        elif rec and rec[0] == group and node in rec[1]:
            w.marker[(node, path)][2] = "live"  # an unclaimed replica reopens once a record names it
        elif rec and rec[0] == group or (node, group, "removed") in w.pending:
            if ask_group(w, node, group, member, answers) == "excluded":
                leave(w, node, path)
                ack(w, rev, node, path, outcome)
        else:
            w.marker[(node, path)][2] = "unclaimed"  # closed and reported, never deleted (R2)


def found(w, rev, node, path, group, outcome):
    """Old: D5's guard at an open. Revised: a found call, its local check, then the root's read."""
    rec = read(w, rev, path, outcome)
    m = w.marker.get((node, path))
    if rev == "old":
        names = rec and rec[0] == group and node in rec[1]
        if not names or (m and m[0] == group) or any(r[:2] == (node, group) for r in w.rows):
            return
        if m and any(r[:2] == (node, m[0]) for r in w.rows):
            w.bad.append(f"{node}: {group}'s marker replaces {m[0]}'s; {m[0]}'s rows have no marker left")
    else:
        if m and m[0] != group:  # R4: another group's replica holds the path
            if outcome == UNKNOWN or (node, m[0], "dropped") not in w.pending and m[2] != "tomb":
                return  # refused; the call is retried
            if m[2] != "tomb":
                leave(w, node, path)
            finish(w, node, path)
            ack(w, rev, node, path, outcome)
            m = w.marker.get((node, path))
        if m or any(r[:2] == (node, group) for r in w.rows):
            return
        if rec == UNKNOWN or not rec or rec[0] != group or node not in rec[1]:
            return
    if w.files.get((node, path), group) != group:
        w.bad.append(f"{node}: {group} is created over {w.files[(node, path)]}'s strata/: fenced, never served")
    w.marker[(node, path)] = [group, node, "live"]
    w.rows.add((node, group, node))
    w.files.setdefault((node, path), group)
    w.has_drop.get(group, set()).discard(node)  # a founder starts with an empty log


def join(w, rev, node, path, group, member, attested, variant):
    """A join call for `group` as `member` at a node that holds the group as another member."""
    m = w.marker.get((node, path))
    if m and m[0] == group and m[1] != member:
        if rev == "old":
            if variant == "refuse":
                return  # no lifecycle row: the old member stays
            if any(r[:2] == (node, group) for r in w.rows):
                w.bad.append(f"{node} rejoins {group} as {member} over {m[1]}'s log and hard state")
        else:
            if not attested:
                return  # refused until the call attests the old member's removal committed
            leave(w, node, path)
            ack(w, rev, node, path, ANSWERED)
    w.marker[(node, path)] = [group, member, "live"]
    w.rows.add((node, group, member))


def route(w, rev, node, path, group):
    """A request routed to `group` at `path` on `node`: which group's documents answer it."""
    m = w.marker.get((node, path))
    if rev == "old":
        return w.files.get((node, path)) if m and m[2] == "live" else None  # the catalog is by path
    return group if m and m[0] == group and m[2] == "live" else None  # 404 otherwise


def quorum_without_drop(w, group):
    cfg = w.config[group]
    live = [n for (n, p), (g, mem, st) in w.marker.items()
            if g == group and st == "live" and (n, mem) in cfg and n not in w.has_drop[group]]
    return len(live) > len(cfg) // 2


def explore(world, events, horizon, step, check):
    """Every event sequence up to `horizon`; returns the violations and the reachable end states."""
    found_bad, ends = set(), []
    frontier = [(world, ())]
    for _ in range(horizon + 1):
        nxt = []
        for w, seq in frontier:
            for line in w.bad:
                found_bad.add(f"{line} [after {list(seq)}]" if seq else line)
            for line in check(w):
                found_bad.add(f"{line} [after {list(seq)}]")
            ends.append(w)
            if len(seq) < horizon and not w.bad:
                for e in events:
                    w2 = copy.deepcopy(w)
                    step(w2, e)
                    nxt.append((w2, seq + (e,)))
        frontier = nxt
    return sorted(found_bad), ends


def first(lines):
    return lines[:1]


def s1_start_without_root(rev):
    """R1: a live replica its record names; the root's read answers present or unknown."""
    bad = []
    for voters in (["X"], ["X", "Y", "Z"]):
        w = World()
        w.config["G"] = {(n, n) for n in voters}
        w.record["P"] = ("G", set(voters))
        w.marker[("X", "P")] = ["G", "X", "live"]
        w.rows.add(("X", "G", "X"))
        events = [(e, o) for e in ("start", "epoch") for o in OUTCOMES]
        closed = lambda w2: [] if w2.marker.get(("X", "P"), [0, 0, 0])[2] == "live" else \
            ["a live replica its record names stops serving"]
        b, _ = explore(w, events, 2, lambda w2, e: reconcile(w2, rev, "X", *e), closed)
        bad += first(b)
    return bad


def s1b_tombstone_then_found(rev):
    """R1: A and B applied G's drop; C missed it. A's tombstone meets every read, then a found."""
    bad = []
    for lag in (True, False):
        w = World()
        w.config["G"] = {("A", "A"), ("B", "B"), ("C", "C")}
        w.dropped.add("G")
        w.has_drop["G"] = {"A", "B"}
        w.marker[("A", "P")] = ["G", "A", "tomb"]
        w.marker[("C", "P")] = ["G", "C", "live"]
        w.rows.add(("C", "G", "C"))
        if rev == "old" and lag:
            w.record["P"] = ("G", {"A", "B", "C"})  # the intent is still calling leave
        if rev == "new" and lag:
            w.record["P"] = ("G", {"A", "B", "C"})  # the drop committed; the root's commit not yet
        if rev == "new" and not lag:
            w.pending = {(n, "G", "dropped") for n in "ABC"}  # the record went with the root's commit
        events = [(k, o) for k in ("epoch", "found") for o in OUTCOMES] + [("commit", None)]

        def step(w2, e):
            if e[0] == "commit":
                if rev == "new" and "P" in w2.record:
                    del w2.record["P"]
                    w2.pending = {(n, "G", "dropped") for n in "ABC"}
            elif e[0] == "epoch":
                reconcile(w2, rev, "A", "epoch", e[1])
            else:
                found(w2, rev, "A", "P", "G", e[1])

        def check(w2):
            return ["a quorum of G's members lacks the committed drop: a write commits over it"] \
                if quorum_without_drop(w2, "G") else []

        b, _ = explore(w, events, 3, step, check)
        bad += first(b)
    return bad


def s2_salvage(rev):
    """R2: a root salvage lost P's creation; every replica is live; M9's rebuild comes later."""
    w = World()
    w.config["G"] = {(n, n) for n in "ABC"}
    for n in "ABC":
        w.marker[(n, "P")] = ["G", n, "live"]
        w.rows.add((n, "G", n))
    events = [("start", n, ANSWERED) for n in "AB"] + [("rebuild",)]

    def step(w2, e):
        if e[0] == "rebuild":
            w2.record["P"] = ("G", {"A", "B", "C"})  # M9: index records from the groups' metadata
        else:
            reconcile(w2, rev, e[1], "start", e[2])

    b, ends = explore(w, events, 3, step, lambda w2: [])
    if rev == "new" and not any(w2.record and w2.marker[("A", "P")][2] == "live" for w2 in ends):
        b.append("the rebuilt record never reopens A's replica")
    return first(b)


def orphan_scenario(rev, setup, events, step, horizon):
    """Safety over every sequence; then, with the root and the group answering, some sequence
    ends with X holding nothing of G."""
    b, _ = explore(setup(), events, horizon, step, lambda w2: [])
    events = [e for e in events if UNKNOWN not in e and False not in e]
    _, ends = explore(setup(), events, horizon, step, lambda w2: [])
    clean = any(not any(k[0] == "X" for k in w2.marker) and not any(r[0] == "X" for r in w2.rows) for w2 in ends)
    if not clean:
        b.append(f"no sequence of {horizon} events in {sorted({e[0] for e in events})} leaves X clean: an orphan")
    return first(b)


def s3_removed_missed_leave(rev):
    """R3 (a): X's removal committed while X was down; the leave call was lost; X restarts."""
    bad = []
    for lag in (False, True):
        def setup():
            w = World()
            w.config["G"] = {("A", "A"), ("B", "B")}
            w.record["P"] = ("G", {"A", "B", "X"} if lag else {"A", "B"})
            if rev == "new" and not lag:
                w.pending.add(("X", "G", "removed"))  # written by the record pass that removes X
            w.marker[("X", "P")] = ["G", "X", "live"]
            w.rows.add(("X", "G", "X"))
            return w

        def step(w2, e):
            if e[0] == "pass":
                w2.record["P"] = ("G", {"A", "B"})  # the record follows the group a pass later
                if rev == "new":
                    w2.pending.add(("X", "G", "removed"))
            else:
                reconcile(w2, rev, "X", e[0], e[1], answers=e[2])

        events = [(e, o, a) for e in ("start", "epoch") for o in OUTCOMES for a in (True, False)] + [("pass",)]
        bad += orphan_scenario(rev, setup, events, step, 3)
    # Safety: with the removal not committed, a lagging record never removes X.
    w = World()
    w.config["G"] = {("A", "A"), ("B", "B"), ("X", "X")}
    w.record["P"] = ("G", {"A", "B"})
    w.marker[("X", "P")] = ["G", "X", "live"]
    w.rows.add(("X", "G", "X"))
    b, _ = explore(w, [("epoch", ANSWERED), ("start", ANSWERED)], 2,
                   lambda w2, e: reconcile(w2, rev, "X", e[0], e[1]), lambda w2: [])
    return bad + first(b)


def s4_partitioned_through_drop(rev):
    """R3 (b): X up but partitioned (a voter, or a learner the record does not name yet) while G's
    drop commits and the record goes; no restart."""
    bad = []
    for learner in (False, True):
        def setup():
            w = World()
            w.config["G"] = {("A", "A"), ("B", "B"), ("X", "X")}
            w.dropped.add("G")
            named = {"A", "B"} if learner else {"A", "B", "X"}  # what the record named before it went
            if rev == "new":  # pending leaves come from the drop's membership, not the record
                w.pending = {(n, "G", "dropped") for n, _ in w.config["G"]}
            assert named <= {n for n, _ in w.config["G"]}
            w.marker[("X", "P")] = ["G", "X", "live"]
            w.rows.add(("X", "G", "X"))
            return w

        events = [("epoch", o) for o in OUTCOMES] + [("pass", None), ("frame", None)]

        def step(w2, e):
            if e[0] == "epoch":
                reconcile(w2, rev, "X", "epoch", e[1])

        bad += orphan_scenario(rev, setup, events, step, 3)
    return bad


def s5_path_reuse(rev):
    """R4: P is deleted (G1) and created again (G2, X a founder). X's G1 state at P varies."""
    bad = []
    for state in ("live", "tomb, steps stopped", "tomb, steps done"):
        def setup():
            w = World()
            w.config["G1"] = {(n, n) for n in "ABX"}
            w.dropped.add("G1")
            w.config["G2"] = {(n, n) for n in "ABX"}
            w.record["P"] = ("G2", {"A", "B", "X"})
            if rev == "new":
                w.pending = {(n, "G1", "dropped") for n in "ABX"}
            w.marker[("X", "P")] = ["G1", "X", "tomb" if state.startswith("tomb") else "live"]
            if state != "tomb, steps done":
                w.rows.add(("X", "G1", "X"))
                w.files[("X", "P")] = "G1"
            return w

        events = [("found", o) for o in OUTCOMES] + [("epoch", o) for o in OUTCOMES] + [("route", None)]

        def step(w2, e):
            if e[0] == "found":
                found(w2, rev, "X", "P", "G2", e[1])
            elif e[0] == "epoch":
                reconcile(w2, rev, "X", "epoch", e[1])
            elif route(w2, rev, "X", "P", "G2") not in (None, "G2"):
                w2.bad.append("a request routed to G2 reads G1's documents")

        b, ends = explore(setup(), events, 3, step, lambda w2: [])
        served = any(route(w2, rev, "X", "P", "G2") == "G2" and not any(r[1] == "G1" for r in w2.rows)
                     for w2 in ends)
        if not served:
            b.append(f"G1 {state}: no sequence serves G2 at X with G1's rows gone")
        bad += first(b)
    return bad


def s6_rejoin_new_incarnation(rev):
    """R5: X holds G as member X (removed, its leave lost); repair adds X again as member X2."""
    bad = []
    for variant in ("overwrite", "refuse"):
        for attested, removed in ((True, True), (False, True), (False, False)):
            w = World()
            w.config["G"] = {("A", "A"), ("B", "B")} | (set() if removed else {("X", "X")})
            w.record["P"] = ("G", {"A", "B"})
            w.marker[("X", "P")] = ["G", "X", "live"]
            w.rows.add(("X", "G", "X"))
            join(w, rev, "X", "P", "G", "X2", attested, variant)
            olds = ("X", "G", "X") in w.rows
            if olds and ("X", "G", "X2") in w.rows:
                w.bad.append("X2's rows beside X's")
            if attested and olds:
                w.bad.append(f"{variant}: the attested join leaves member X's replica behind: an orphan")
            bad += first(w.bad)
    return bad


def s7_directory_chain(rev):
    """R6: mkdir -p of a new shard directory, the marker, the row; a cut drops unsynced entries."""
    steps = ["mkdir", "marker", "sync P", "row"] if rev == "old" else \
            ["mkdir", "sync ancestors", "marker", "sync P", "row"]
    bad = []
    for k in range(1, len(steps) + 1):
        done = steps[:k]
        chain = "sync ancestors" in done
        if "row" in done and not ("sync P" in done and chain):
            bad.append(f"a cut after {done} keeps the row and loses the marker: nothing opens it")
    return first(bad)


SCENARIOS = [
    ("S1 start or epoch move with the root unknown (R1)", s1_start_without_root),
    ("S1b tombstone on an unknown read, then a founding (R1)", s1b_tombstone_then_found),
    ("S2 root salvage lost the creation (R2)", s2_salvage),
    ("S3 removed member, leave call lost (R3 a)", s3_removed_missed_leave),
    ("S4 partitioned through a drop, voter or learner (R3 b)", s4_partitioned_through_drop),
    ("S5 path reused by a new group (R4)", s5_path_reuse),
    ("S6 join as a newer incarnation (R5)", s6_rejoin_new_incarnation),
    ("S7 the marker's directory chain (R6)", s7_directory_chain),
]


# Mutants of the revised rules: each must make the named scenario fail (the model is not vacuous).
MUTANTS = [
    ("an unknown read taken as absent", "S1",
     "        if rec == UNKNOWN:\n            continue  # no answer decides nothing\n",
     "        if rec == UNKNOWN:\n            rec = None\n"),
    ("an unclaimed replica deleted", "S2",
     '            w.marker[(node, path)][2] = "unclaimed"  # closed and reported, never deleted (R2)',
     "            leave(w, node, path)"),
    ("a found replaces another group's marker", "S5",
     "        if m and m[0] != group:  # R4", "        if m and m[0] != group:\n            m = None\n        if False:  # R4"),
    ("a join over the old member's rows", "S6",
     "            leave(w, node, path)\n            ack(w, rev, node, path, ANSWERED)\n", ""),
    ("an unattested join leaves", "S6", "            if not attested:\n                return",
     "            if False:\n                return"),
    ("a found without its local check", "S1b",
     "        if m or any(r[:2] == (node, group) for r in w.rows):\n            return\n", ""),
    ("an epoch move ignores pending leaves", "S4",
     '        elif (node, group, "dropped") in w.pending:\n            leave',
     '        elif event == "start" and (node, group, "dropped") in w.pending:\n            leave'),
    ("a tombstone goes while a record names it", "S1b",
     "    if not (rec and rec[0] == group and node in rec[1]):\n        del w.marker[(node, path)]",
     "    del w.marker[(node, path)]"),
]


def run_mutants():
    rules, cut, rest = open(__file__).read().partition("# Mutants of the revised rules")
    ok = True
    for name, scenario, a, b in MUTANTS:
        if rules.count(a) != 1:
            print(f"mutant '{name}': its text is not in the rules once")
            ok = False
            continue
        ns = {"__name__": "mutant"}
        exec(compile(rules.replace(a, b) + cut + rest, __file__ + ":mutant", "exec"), ns)
        fn = dict((n.split()[0], f) for n, f in ns["SCENARIOS"])[scenario]
        caught = bool(fn("new"))
        ok &= caught
        print(f"mutant '{name}': {scenario} {'fails as required' if caught else 'STILL HOLDS'}")
    return ok


def main():
    checks = [
        ("A marker before row", founding("marker_first"), False),
        ("A mutant: row before marker", founding("row_first"), True),
        ("B drop: group before record", dropping("group_first"), False),
        ("B mutant: record before group", dropping("record_first"), True),
        ("C tombstone before directory", leaving(True), False),
        ("C mutant: no tombstone", leaving(False), True),
    ]
    ok = True
    for name, bad, mutant in checks:
        good = bool(bad) == mutant
        ok &= good
        verdict = ("caught" if bad else "NOT CAUGHT") if mutant else ("holds" if not bad else "FAILS")
        print(f"{name}: {verdict}")
    for name, scenario in SCENARIOS:
        old, new = scenario("old"), scenario("new")
        good = bool(old) and not new
        ok &= good
        print(f"{name}: old {'VIOLATED' if old else 'HOLDS (model gap)'}; revised {'VIOLATED' if new else 'holds'}")
        for line in old:
            print(f"    old: {line}")
        for line in new:
            print(f"    revised: {line}")
    ok &= run_mutants()
    print("ALL ORDERINGS HOLD, EVERY OLD RULE FAILS ITS SCENARIO, EVERY REVISED RULE HOLDS, EVERY MUTANT CAUGHT"
          if ok else "MODEL FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
