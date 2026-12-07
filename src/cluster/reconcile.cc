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

#include "cluster/reconcile.h"

#include <algorithm>  // for std::any_of, std::find

namespace cluster::reconcile {

Act decide(const Replica& r, std::uint64_t self, const Record& record, const Answer& a) {
	if (!a.known) {
		return Act::nothing;
	}
	// A leave row for this replica: its group dropped, or this member incarnation removed (an older
	// incarnation's row is not this replica's).
	const Leave* leave = nullptr;
	for (const auto& l : a.leaves) {
		if (l.group == r.group && (l.kind == Leave::Kind::dropped || l.member == r.member)) {
			leave = &l;
			break;
		}
	}
	const Shard* shard = nullptr;
	if (record.state == Record::State::present) {
		const auto it = std::find_if(record.shards.begin(), record.shards.end(), [&](const Shard& s) { return s.group == r.group; });
		shard = it != record.shards.end() ? &*it : nullptr;
	}
	if (!r.live) {
		const bool named = leave || shard || record.state == Record::State::unread;
		return named ? Act::finish : Act::remove;
	}
	if (leave) {
		return leave->kind == Leave::Kind::dropped ? Act::leave : Act::ask;
	}
	if (shard) {
		const bool here = std::find(shard->nodes.begin(), shard->nodes.end(), self) != shard->nodes.end();
		return here ? Act::keep : Act::ask;
	}
	return record.state == Record::State::unread ? Act::nothing : Act::unclaimed;
}

const char* name(Act act) noexcept {
	switch (act) {
		case Act::nothing: return "nothing";
		case Act::keep: return "keep";
		case Act::leave: return "leave";
		case Act::ask: return "ask";
		case Act::unclaimed: return "unclaimed";
		case Act::finish: return "finish";
		case Act::remove: return "remove";
	}
	return "?";
}

}  // namespace cluster::reconcile
