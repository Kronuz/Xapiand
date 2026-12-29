/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

/*
 * D8's reconcile (docs/design/shard-group-host.md, D8; shard-group-host/reconcile.md): what a
 * replica at this node does with one answer of the root's scan. One pure function of the replica's
 * marker and the answer; the pool runs the action it names. Deleting needs positive evidence
 * (B43): an unknown answer, or a record the scan did not read, changes nothing on disk.
 */

#pragma once

#include <cstdint>  // for std::uint8_t, std::uint64_t
#include <vector>   // for std::vector

namespace cluster::reconcile {

// A replica at this node as its marker names it (D3).
struct Replica {
	std::uint64_t group = 0;
	std::uint64_t member = 0;  // its member incarnation
	bool live = true;          // false: a tombstone
};

// One shard of a record: its group and every node the record names in it, learners and witnesses included.
struct Shard {
	std::uint64_t group = 0;
	std::vector<std::uint64_t> nodes;
};

// The record at a replica's index path as the scan read it (R1). An epoch move's scan reads no
// record (`unread`): it cannot tell whether one names the replica.
struct Record {
	enum class State : std::uint8_t { unread, absent, present };
	State state = State::unread;
	std::vector<Shard> shards;  // present's
};

// A pending leave the root holds for this node (D7): its group dropped, or its member removed.
struct Leave {
	enum class Kind : std::uint8_t { dropped, removed };
	std::uint64_t group = 0;
	Kind kind = Kind::dropped;
	std::uint64_t member = 0;  // removed's: the member incarnation removed
};

// One scan's answer: one linearizable read at the root leader, at root index `index`, or unknown
// (no leader, past its deadline, a corrupt record).
struct Answer {
	bool known = false;
	std::uint64_t index = 0;
	std::vector<Leave> leaves;  // this node's
};

enum class Act : std::uint8_t {
	nothing,    // unknown, or a live replica whose record the scan did not read
	keep,       // a record names its group and this node
	leave,      // a pending leave drops its group: tombstone, close, the steps, the ack
	ask,        // the group's leader decides (D5's members(group)): a record without this node, or its member removed
	unclaimed,  // no record names its group: closed and reported, never deleted (R2)
	finish,     // a tombstone something still names: its steps run and it acks; the tombstone stays
	remove,     // a tombstone nothing names: its steps run, it acks, and the tombstone goes
};

// What replica `r` at node `self` does with the scan's answer `a` and the record at its path.
Act decide(const Replica& r, std::uint64_t self, const Record& record, const Answer& a);

const char* name(Act act) noexcept;

}  // namespace cluster::reconcile
