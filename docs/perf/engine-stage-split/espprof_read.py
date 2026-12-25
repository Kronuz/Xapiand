#!/usr/bin/env python3
"""engine-stage-split: reads esp_prof.py's `sample` call graphs into the engine stage's split by repository.

  espprof_read.py OUT_PREFIX [TOP]

  espprof_read.py OUT_PREFIX [TOP] --parts   (S's engine samples by the stamped part whose frame is innermost)

A sample is in the engine stage when a frame on its stack is the engine's search (ENGINE_FRAMES). Each sample's
self frame is named by its library (the innermost frame's namespace or image) and owned by the innermost frame of
a repository (std::, libc++ and system frames go to the frame that called them).
"""

from __future__ import annotations

import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

ENGINE_FRAMES = ("engine::search(", "engine::strata::search(", "engine::strata::(anonymous namespace)::run(",
                 "engine::xapian::(anonymous namespace)::run(", "prospect::search_task(", "prospect::top_k_task(",
                 "prospect::count_task(")  # fmt: skip
LINE = re.compile(r"^([ +!:|]*)(\d+) (.*?)(?:  \(in ([^)]+)\)(?: \+ \d+)?)?(?:  \[0x[0-9a-f,]+\])?(?:  .*)?$")
NS = [("prospect::", "prospect"), ("strata::", "strata"), ("termdict::", "termdict"), ("fst::", "fst"),
      ("docset::", "docset"), ("bitpack::", "bitpack"), ("varint::", "varint"), ("automata::", "automata"),
      ("task::", "task"), ("std::", "std"), ("Xapian::", "Xapian")]  # fmt: skip
XAPIAN_HINT = re.compile(r"(PostList|Glass|Honey|Matcher|Weight|BM25|Enquire|MSet|LeafPost|AndContext|OrContext|"
                         r"Position|Postlist|ExactPhrase|PhrasePost|Btree|Table|Cursor|Inverter|LocalSubMatch|"
                         r"MultiMatch|TermList|Database|Query)")  # fmt: skip


# S's parts as frames, innermost first wins: a term lookup inside build is a term lookup.
PART_FRAMES = [
    ("term lookups", ("prospect::term_table::column(", "prospect::term_table::add(", "prospect::find_term(")),
    ("exact_count", ("prospect::conjunction_scorer::exact_count(", "prospect::term_scorer::exact_count(",
                     "prospect::phrase_scorer::exact_count(")),
    ("iteration", ("prospect::count_task(", "prospect::top_k_task(", "prospect::collect_top_k(")),
    ("build", ("engine::strata::(anonymous namespace)::build(", "engine::strata::(anonymous namespace)::build_positional(")),
    ("hold (views, snapshot, scopes)", ("engine::strata::(anonymous namespace)::hold(",)),
    ("search_task (frames, seeds, merge)", ("prospect::search_task(",)),
]  # fmt: skip


def part_of(syms: list[str]) -> str:
    for sym in reversed(syms):
        for name, frames in PART_FRAMES:
            if sym.startswith(frames):
                return name
    return "the rest (adapter frames, result)"


def lib_of(sym: str, image: str | None, xbin: bool) -> str:
    if image and image not in ("xapiand",) and not image.startswith("xapiand"):
        return "system" if image.startswith(("lib", "dyld")) else image
    head = re.split(r"[<(]", sym, maxsplit=1)[0].strip()
    head = head.split(" ")[-1] if " " in head else head
    for prefix, name in NS:
        if head.startswith(prefix):
            return name
    if head.startswith("engine::") or not xbin:
        return "Xapiand"
    return "Xapian" if XAPIAN_HINT.search(head) or not head.startswith(("engine", "Database", "Xapiand")) else "Xapiand"


PARTS_SEEN: dict[str, Counter[str]] = defaultdict(Counter)  # part -> self frame -> samples, of the last read


def read(path: Path, xbin: bool) -> tuple[Counter[str], Counter[str], Counter[tuple[str, str]], int, int]:
    PARTS_SEEN.clear()
    owned: Counter[str] = Counter()
    selflib: Counter[str] = Counter()
    funcs: Counter[tuple[str, str]] = Counter()
    busy = engine = 0
    lines = path.read_text(errors="replace").splitlines()
    try:
        start = lines.index("Call graph:") + 1
    except ValueError:
        return owned, selflib, funcs, 0, 0
    stack: list[tuple[int, int, str, str | None]] = []  # depth, count, sym, image
    nodes: list[tuple[list[tuple[int, int, str, str | None]], int]] = []
    child_sum: dict[int, int] = defaultdict(int)
    for raw in lines[start:]:
        if not raw.strip():
            break
        m = LINE.match(raw)
        if not m:
            continue
        depth = len(m.group(1)) // 2
        count, sym, image = int(m.group(2)), m.group(3).strip(), m.group(4)
        while stack and stack[-1][0] >= depth:
            stack.pop()
        if stack:
            child_sum[id(stack[-1])] += count
        node = (depth, count, sym, image)
        stack.append(node)
        nodes.append((list(stack), count))
    for path_nodes, count in nodes:
        self_n = count - child_sum.get(id(path_nodes[-1]), 0)
        if self_n <= 0:
            continue
        syms = [n[2] for n in path_nodes]
        leaf = path_nodes[-1]
        if any(s.startswith(("__psynch_cvwait", "kevent", "__workq_kernreturn", "mach_msg", "__semwait", "__select",
                             "semaphore_wait", "__psynch_mutexwait", "__ulock_wait", "nanosleep", "__sigsuspend"))  # fmt: skip
               for s in syms[-1:]):
            continue
        busy += self_n
        if not any(s.startswith(ENGINE_FRAMES) for s in syms):
            continue
        engine += self_n
        lib = lib_of(leaf[2], leaf[3], xbin)
        selflib[lib] += self_n
        owner = lib
        for n in reversed(path_nodes):
            o = lib_of(n[2], n[3], xbin)
            if o not in ("std", "system", "task"):
                owner = o
                break
        owned[owner] += self_n
        funcs[(re.sub(r"\s+", " ", leaf[2])[:150], owner)] += self_n
        PARTS_SEEN[part_of(syms)][re.sub(r"\s+", " ", leaf[2])[:90]] += self_n
    return owned, selflib, funcs, busy, engine


def main() -> None:
    prefix = sys.argv[1]
    top = int(sys.argv[2]) if len(sys.argv) > 2 else 15
    if "--parts" in sys.argv:
        for cls in ("and-count", "and-search", "phrase-count", "phrase-search"):
            f = Path(f"{prefix}/prof-spo.{cls}.txt")
            if not f.exists():
                continue
            _, _, _, _, engine = read(f, False)
            print(f"## spo {cls}: the engine stage's {engine} samples by part\n")
            print("| part | share | top self frames (share of the engine stage) |")
            print("|---|---|---|")
            for part, frames in sorted(PARTS_SEEN.items(), key=lambda kv: -sum(kv[1].values())):
                n = sum(frames.values())
                tops = "; ".join(f"`{k}` {v / max(engine, 1):.1%}" for k, v in frames.most_common(4))
                print(f"| {part} | {n / max(engine, 1):.1%} | {tops} |")
            print()
        return
    for arm in ("spo", "x"):
        for cls in ("and-count", "and-search", "phrase-count", "phrase-search"):
            f = Path(f"{prefix}/prof-{arm}.{cls}.txt")
            if not f.exists():
                continue
            owned, selflib, funcs, busy, engine = read(f, arm == "x")
            print(f"## {arm} {cls}: {busy} busy samples, {engine} in the engine stage ({engine / max(busy, 1):.1%})\n")
            print("Owned by: " + ", ".join(f"{k} {v / max(engine, 1):.1%}" for k, v in owned.most_common()))
            print("Self frame in: " + ", ".join(f"{k} {v / max(engine, 1):.1%}" for k, v in selflib.most_common()) + "\n")
            print("| self frame | owner | share of the engine stage |")
            print("|---|---|---|")
            for (sym, owner), v in funcs.most_common(top):
                print(f"| `{sym}` | {owner} | {v / max(engine, 1):.1%} |")
            print()


if __name__ == "__main__":
    main()
