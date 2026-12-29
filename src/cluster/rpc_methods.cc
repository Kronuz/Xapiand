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

#include "cluster/rpc_methods.h"

#include <limits>   // for std::numeric_limits

#include "cluster/ca_replace.h"  // for bundle_pins

namespace cluster::rpc {

namespace {

// A map's required key; unknown keys are ignored, so a newer sender may add fields.
const MsgPack& at(const MsgPack& m, std::string_view key) {
	if (!m.is_map())
		throw Malformed("shard rpc: envelope is not a map");
	auto it = m.find(key);
	if (it == m.end())
		throw Malformed("shard rpc: envelope lacks '" + std::string(key) + "'");
	return it.value();
}
std::uint64_t u64(const MsgPack& v, std::uint64_t most = std::numeric_limits<std::uint64_t>::max()) {
	if (v.get_type() != MsgPack::Type::POSITIVE_INTEGER)
		throw Malformed("shard rpc: expected an unsigned integer");
	const auto n = v.u64();
	if (n > most)
		throw Malformed("shard rpc: integer out of range");
	return n;
}
std::string str(const MsgPack& v) {
	if (!v.is_string())
		throw Malformed("shard rpc: expected a string");
	return v.str();
}
const MsgPack& array(const MsgPack& v) {
	if (!v.is_array())
		throw Malformed("shard rpc: expected an array");
	return v;
}
MsgPack ids(const std::vector<std::uint64_t>& v) {
	MsgPack a = MsgPack::ARRAY();
	for (auto id : v)
		a.push_back(id);
	return a;
}
std::vector<std::uint64_t> ids(const MsgPack& v) {
	std::vector<std::uint64_t> r;
	for (const auto& id : array(v))
		r.push_back(u64(id));
	return r;
}
MsgPack root(std::string_view bytes) {
	std::size_t used = 0;
	MsgPack m = MsgPack::unserialize(bytes, used);
	if (used != bytes.size())
		throw Malformed("shard rpc: bytes after the envelope");
	if (!m.is_map())
		throw Malformed("shard rpc: envelope is not a map");
	return m;
}
// Runs a decoder: whatever MsgPack throws on bytes that are not one envelope becomes Malformed.
template <class F> auto strictly(F f) -> decltype(f()) {
	try {
		return f();
	} catch (const Malformed&) {
		throw;
	} catch (const std::exception& e) {
		throw Malformed(std::string("shard rpc: ") + e.what());
	} catch (...) {
		throw Malformed("shard rpc: undecodable envelope");
	}
}

} // namespace

std::string Relayed::encode() const {
	MsgPack m = MsgPack::MAP();
	m["v"] = verb;
	m["p"] = path;
	m["q"] = query;
	m["ct"] = content_type;
	m["ac"] = accept;
	m["g"] = group;
	m["i"] = incarnation;
	m["h"] = std::uint64_t(hops);
	m["n"] = streamed;
	return m.serialize();
}
Relayed Relayed::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		Relayed r;
		r.verb = str(at(m, "v"));
		r.path = str(at(m, "p"));
		r.query = str(at(m, "q"));
		r.content_type = str(at(m, "ct"));
		r.accept = str(at(m, "ac"));
		r.group = u64(at(m, "g"));
		r.incarnation = u64(at(m, "i"));
		r.hops = std::uint8_t(u64(at(m, "h"), 255));
		r.streamed = u64(at(m, "n"));
		return r;
	});
}

std::string Answer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["s"] = std::uint64_t(status);
	m["ct"] = content_type;
	MsgPack h = MsgPack::ARRAY();
	for (const auto& [k, v] : headers)
		h.push_back(MsgPack({k, v}));
	m["hd"] = h;
	return m.serialize();
}
Answer Answer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		Answer a;
		a.status = std::uint16_t(u64(at(m, "s"), 999));
		a.content_type = str(at(m, "ct"));
		for (const auto& kv : array(at(m, "hd"))) {
			if (!kv.is_array() || kv.size() != 2)
				throw Malformed("shard rpc: a header is not a pair");
			a.headers.emplace_back(str(kv.at(0)), str(kv.at(1)));
		}
		return a;
	});
}

std::string StatsRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["g"] = ids(groups);
	MsgPack t = MsgPack::ARRAY();
	for (const auto& [field, term] : terms)
		t.push_back(MsgPack({field, term}));
	m["t"] = t;
	return m.serialize();
}
StatsRequest StatsRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		StatsRequest r;
		r.groups = ids(at(m, "g"));
		for (const auto& ft : array(at(m, "t"))) {
			if (!ft.is_array() || ft.size() != 2)
				throw Malformed("shard rpc: a term is not a field and a term");
			r.terms.emplace_back(str(ft.at(0)), str(ft.at(1)));
		}
		return r;
	});
}

std::string StatsAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	MsgPack a = MsgPack::ARRAY();
	for (const auto& g : groups) {
		MsgPack e = MsgPack::MAP();
		e["g"] = g.group;
		e["n"] = g.doc_count;
		e["l"] = g.total_length;
		MsgPack fields = MsgPack::MAP();
		for (const auto& [field, by_term] : g.terms) {
			MsgPack terms = MsgPack::MAP();
			for (const auto& [term, t] : by_term)
				terms[term] = MsgPack({t.df, t.cf});
			fields[field] = terms;
		}
		e["t"] = fields;
		a.push_back(e);
	}
	m["g"] = a;
	return m.serialize();
}
StatsAnswer StatsAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		StatsAnswer r;
		for (const auto& e : array(at(m, "g"))) {
			GroupStats g;
			g.group = u64(at(e, "g"));
			g.doc_count = u64(at(e, "n"));
			g.total_length = u64(at(e, "l"));
			const auto& fields = at(e, "t");
			if (!fields.is_map())
				throw Malformed("shard rpc: term statistics are not a map");
			for (auto f = fields.begin(); f != fields.end(); ++f) {
				const auto& terms = f.value();
				if (!terms.is_map())
					throw Malformed("shard rpc: a field's terms are not a map");
				auto& by_term = g.terms[str(*f)];
				for (auto t = terms.begin(); t != terms.end(); ++t) {
					const auto& v = t.value();
					if (!v.is_array() || v.size() != 2)
						throw Malformed("shard rpc: a term's statistics are not df and cf");
					by_term[str(*t)] = {u64(v.at(0)), u64(v.at(1))};
				}
			}
			r.groups.push_back(std::move(g));
		}
		return r;
	});
}

std::string SearchRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["g"] = ids(groups);
	m["q"] = query;
	m["o"] = params;
	m["st"] = stats;
	return m.serialize();
}
SearchRequest SearchRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		SearchRequest r;
		r.groups = ids(at(m, "g"));
		r.query = at(m, "q");
		r.params = at(m, "o");
		r.stats = at(m, "st");
		return r;
	});
}

std::string SearchAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["r"] = partial;
	m["m"] = matches;
	m["f"] = ids(failed);
	return m.serialize();
}
SearchAnswer SearchAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		SearchAnswer r;
		r.partial = str(at(m, "r"));
		r.matches = u64(at(m, "m"));
		r.failed = ids(at(m, "f"));
		return r;
	});
}

std::string CountAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["c"] = count;
	m["f"] = ids(failed);
	return m.serialize();
}
CountAnswer CountAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		CountAnswer r;
		r.count = u64(at(m, "c"));
		r.failed = ids(at(m, "f"));
		return r;
	});
}

std::string InfoRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["g"] = ids(groups);
	return m.serialize();
}
InfoRequest InfoRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		InfoRequest r;
		r.groups = ids(at(m, "g"));
		return r;
	});
}

std::string InfoAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["i"] = info;
	return m.serialize();
}
InfoAnswer InfoAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		InfoAnswer r;
		r.info = at(m, "i");
		if (!r.info.is_map())
			throw Malformed("shard rpc: info is not a map");
		return r;
	});
}

std::string Keepalive::encode() const {
	MsgPack m = MsgPack::MAP();
	m["n"] = name;
	m["h"] = http;
	m["p"] = peer;
	m["b"] = boot;
	m["g"] = groups;
	m["a"] = std::uint64_t(admitting);
	m["x"] = number;
	m["k"] = root_known;
	m["t"] = trusts;
	m["s"] = signed_by;
	return m.serialize();
}
Keepalive Keepalive::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		Keepalive k;
		k.name = str(at(m, "n"));
		k.http = str(at(m, "h"));
		k.peer = str(at(m, "p"));
		k.boot = u64(at(m, "b"));
		k.groups = u64(at(m, "g"));
		k.admitting = u64(at(m, "a")) != 0;
		k.number = u64(at(m, "x"));
		if (m.find("k") != m.end())
			k.root_known = u64(at(m, "k"));
		k.trusts = u64(at(m, "t"));
		k.signed_by = u64(at(m, "s"));
		return k;
	});
}

std::string KeepaliveAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["l"] = leader;
	m["e"] = epoch;
	m["r"] = root_epoch;
	m["a"] = std::uint64_t(admission);
	m["x"] = number;
	m["w"] = std::uint64_t(change.whole);
	MsgPack c = MsgPack::ARRAY();
	for (const auto& p : change.paths)
		c.push_back(p);
	m["c"] = std::move(c);
	return m.serialize();
}
KeepaliveAnswer KeepaliveAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		KeepaliveAnswer r;
		r.leader = u64(at(m, "l"));
		r.epoch = u64(at(m, "e"));
		r.root_epoch = u64(at(m, "r"));
		const auto a = u64(at(m, "a"));
		if (a > std::uint64_t(Admission::duplicate)) {
			throw Malformed("keepalive answer: admission");
		}
		r.admission = Admission(a);
		r.number = u64(at(m, "x"));
		if (m.find("w") != m.end()) {
			const auto w = u64(at(m, "w"));
			if (w >= RootChange::reasons) {
				throw Malformed("keepalive answer: root change");
			}
			r.change.whole = RootChange::Whole(w);
			for (const auto& p : array(at(m, "c")))
				r.change.paths.push_back(str(p));
		}
		return r;
	});
}

std::string DirectoryRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["k"] = known;
	return m.serialize();
}
DirectoryRequest DirectoryRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		DirectoryRequest r;
		r.known = u64(at(m, "k"));
		return r;
	});
}

std::string DirectoryAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["v"] = version;
	MsgPack a = MsgPack::ARRAY();
	for (const auto& member : members) {
		MsgPack e = MsgPack::MAP();
		e["i"] = member.node;
		e["p"] = member.peer;
		e["k"] = member.pin;
		e["b"] = member.boot;
		e["n"] = member.name;
		a.push_back(std::move(e));
	}
	m["m"] = std::move(a);
	MsgPack r = MsgPack::ARRAY();
	for (const auto& x : root) {
		MsgPack e = MsgPack::MAP();
		e["i"] = x.incarnation;
		e["n"] = x.node;
		e["r"] = std::uint64_t(x.role);
		r.push_back(std::move(e));
	}
	m["r"] = std::move(r);
	MsgPack x = MsgPack::ARRAY();
	for (const auto node : retired) {
		x.push_back(node);
	}
	m["x"] = std::move(x);
	MsgPack c = MsgPack::ARRAY();
	for (const auto& pem : ca.cas) {
		c.push_back(pem);
	}
	m["c"] = std::move(c);
	m["g"] = ca.generation;
	m["s"] = std::uint64_t(ca.step);
	return m.serialize();
}
DirectoryAnswer DirectoryAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = rpc::root(bytes);
		DirectoryAnswer r;
		r.version = u64(at(m, "v"));
		for (const auto& e : array(at(m, "m"))) {
			Member member{u64(at(e, "i")), str(at(e, "p")), str(at(e, "k")), u64(at(e, "b")), str(at(e, "n"))};
			if (member.pin.size() != 32)
				throw Malformed("shard rpc: a directory pin is not 32 bytes");
			if (!member.node || (!r.members.empty() && member.node <= r.members.back().node))
				throw Malformed("shard rpc: directory members not in ascending node order");
			r.members.push_back(std::move(member));
		}
		for (const auto& e : array(at(m, "r"))) {
			RootMember x{u64(at(e, "i")), u64(at(e, "n")), std::uint8_t(u64(at(e, "r"), 2))};
			if (!x.incarnation || !x.node || (!r.root.empty() && x.incarnation <= r.root.back().incarnation))
				throw Malformed("shard rpc: root members not in ascending incarnation order");
			r.root.push_back(x);
		}
		for (const auto& e : array(at(m, "x"))) {
			const auto node = u64(e);
			if (!node || (!r.retired.empty() && node <= r.retired.back()))
				throw Malformed("shard rpc: retired nodes not in ascending node order");
			r.retired.push_back(node);
		}
		for (const auto& e : array(at(m, "c")))
			r.ca.cas.push_back(str(e));
		r.ca.generation = u64(at(m, "g"));
		r.ca.step = CaStep(u64(at(m, "s"), std::uint64_t(CaStep::resigning)));
		// None only before founding; one CA settled, two mid-replacement (ca-replace.md D3).
		const bool shaped = r.ca.cas.empty() ? r.ca.generation == 0 && r.ca.step == CaStep::settled
						  : r.ca.cas.size() == 1 ? r.ca.generation != 0 && r.ca.step == CaStep::settled
						  : r.ca.cas.size() == 2 && r.ca.generation > 1 && r.ca.step != CaStep::settled;
		if (!shaped)
			throw Malformed("shard rpc: the directory's CAs, generation and step disagree");
		try {
			bundle_pins(r.ca.cas, "directory CAs");
		} catch (const std::runtime_error& e) {
			throw Malformed(std::string("shard rpc: ") + e.what());
		}
		return r;
	});
}

std::string PlacementRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["o"] = std::uint64_t(op);
	m["p"] = path;
	m["s"] = shards;
	m["r"] = std::uint64_t(rf);
	m["m"] = limit;
	if (op == Op::attributes) {
		m["v"] = version;
		m["g"] = group;
		m["a"] = attributes;
	}
	if (op == Op::tombstones) {
		m["n"] = node;
	}
	return m.serialize();
}
PlacementRequest PlacementRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		PlacementRequest r;
		r.op = Op(u64(at(m, "o"), std::uint64_t(Op::tombstones)));
		r.path = str(at(m, "p"));
		r.shards = u64(at(m, "s"));
		r.rf = std::uint32_t(u64(at(m, "r"), std::numeric_limits<std::uint32_t>::max()));
		r.limit = u64(at(m, "m"));
		if (r.op == Op::attributes) {
			r.version = u64(at(m, "v"));
			r.group = u64(at(m, "g"));
			r.attributes = str(at(m, "a"));
		}
		if (r.op == Op::tombstones) {
			r.node = u64(at(m, "n"));
		}
		return r;
	});
}

std::string PlacementAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["e"] = root_epoch;
	if (record)
		m["n"] = *record;
	MsgPack a = MsgPack::ARRAY();
	for (const auto& p : paths)
		a.push_back(p);
	m["l"] = std::move(a);
	m["d"] = std::uint64_t(done);
	m["i"] = root_index;
	if (record)
		m["v"] = version;
	if (conflict)
		m["c"] = std::uint64_t(1);
	return m.serialize();
}
PlacementAnswer PlacementAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		PlacementAnswer r;
		r.root_epoch = u64(at(m, "e"));
		if (m.find("n") != m.end())
			r.record = str(at(m, "n"));
		for (const auto& p : array(at(m, "l")))
			r.paths.push_back(str(p));
		r.done = u64(at(m, "d"), 1) != 0;
		r.root_index = u64(at(m, "i"));
		if (r.record)
			r.version = u64(at(m, "v"));
		if (m.find("c") != m.end())
			r.conflict = u64(at(m, "c"), 1) != 0;
		return r;
	});
}

std::string DepartureRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["o"] = std::uint64_t(op);
	m["n"] = node;
	m["f"] = std::uint64_t(force);
	return m.serialize();
}
DepartureRequest DepartureRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		DepartureRequest r;
		r.op = Op(u64(at(m, "o"), std::uint64_t(Op::remove)));
		r.node = u64(at(m, "n"));
		r.force = u64(at(m, "f"), 1) != 0;
		return r;
	});
}

std::string ColdRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["b"] = boot;
	m["x"] = number;
	return m.serialize();
}
ColdRequest ColdRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		ColdRequest r;
		r.boot = u64(at(m, "b"));
		r.number = u64(at(m, "x"));
		return r;
	});
}

std::string ColdReply::encode() const {
	MsgPack m = MsgPack::MAP();
	m["a"] = std::uint64_t(answer);
	return m.serialize();
}
ColdReply ColdReply::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		ColdReply r;
		r.answer = Answer(u64(at(m, "a"), std::uint64_t(Answer::wait)));
		return r;
	});
}

std::string DepartureAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["s"] = std::uint64_t(state);
	m["g"] = groups;
	m["r"] = reason;
	return m.serialize();
}
DepartureAnswer DepartureAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		DepartureAnswer r;
		r.state = State(u64(at(m, "s"), std::uint64_t(State::refused)));
		r.groups = u64(at(m, "g"));
		r.reason = str(at(m, "r"));
		return r;
	});
}

namespace {

MsgPack membership_of(const ShardMembership& s) {
	MsgPack m = MsgPack::MAP();
	m["i"] = s.index;
	MsgPack a = MsgPack::ARRAY();
	for (const auto& [member, node] : s.members) {
		a.push_back(member);
		a.push_back(node);
	}
	m["m"] = std::move(a);
	m["x"] = s.next_incarnation;
	return m;
}
ShardMembership membership_of(const MsgPack& m) {
	ShardMembership s;
	s.index = u64(at(m, "i"));
	const auto flat = ids(at(m, "m"));
	if (flat.size() % 2 != 0)
		throw Malformed("shard rpc: a membership's members are (incarnation, node) pairs");
	for (std::size_t k = 0; k < flat.size(); k += 2)
		s.members.emplace_back(flat[k], flat[k + 1]);
	s.next_incarnation = u64(at(m, "x"));
	return s;
}

} // namespace

std::string FoundRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["p"] = path;
	m["g"] = group;
	m["c"] = incarnation;
	m["r"] = root_index;
	return m.serialize();
}
FoundRequest FoundRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		FoundRequest r;
		r.path = str(at(m, "p"));
		r.group = u64(at(m, "g"));
		r.incarnation = u64(at(m, "c"));
		r.root_index = u64(at(m, "r"));
		return r;
	});
}

std::string ReplicaJoinRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["p"] = path;
	m["g"] = group;
	m["c"] = incarnation;
	m["n"] = member;
	m["s"] = membership_of(membership);
	return m.serialize();
}
ReplicaJoinRequest ReplicaJoinRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		ReplicaJoinRequest r;
		r.path = str(at(m, "p"));
		r.group = u64(at(m, "g"));
		r.incarnation = u64(at(m, "c"));
		r.member = u64(at(m, "n"));
		r.membership = membership_of(at(m, "s"));
		return r;
	});
}

std::string LeaveRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["g"] = group;
	m["n"] = member;
	m["i"] = index;
	return m.serialize();
}
LeaveRequest LeaveRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		LeaveRequest r;
		r.group = u64(at(m, "g"));
		r.member = u64(at(m, "n"));
		r.index = u64(at(m, "i"));
		return r;
	});
}

std::string MembersRequest::encode() const {
	MsgPack m = MsgPack::MAP();
	m["g"] = group;
	return m.serialize();
}
MembersRequest MembersRequest::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		MembersRequest r;
		r.group = u64(at(m, "g"));
		return r;
	});
}

std::string MembersAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["s"] = membership_of(membership);
	return m.serialize();
}
MembersAnswer MembersAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		MembersAnswer r;
		r.membership = membership_of(at(m, "s"));
		return r;
	});
}

std::string ReplicaAnswer::encode() const {
	MsgPack m = MsgPack::MAP();
	m["o"] = std::uint64_t(outcome);
	return m.serialize();
}
ReplicaAnswer ReplicaAnswer::decode(std::string_view bytes) {
	return strictly([&] {
		const auto m = root(bytes);
		ReplicaAnswer r;
		r.outcome = Outcome(u64(at(m, "o"), std::uint64_t(Outcome::member)));
		return r;
	});
}

const char* name(ReplicaAnswer::Outcome o) noexcept {
	switch (o) {
		case ReplicaAnswer::Outcome::ok: return "ok";
		case ReplicaAnswer::Outcome::done: return "done";
		case ReplicaAnswer::Outcome::path: return "path";
		case ReplicaAnswer::Outcome::held: return "held";
		case ReplicaAnswer::Outcome::record: return "record";
		case ReplicaAnswer::Outcome::unknown: return "unknown";
		case ReplicaAnswer::Outcome::member: return "member";
	}
	return "unknown";
}

const char* name(DepartureAnswer::State s) noexcept {
	switch (s) {
		case DepartureAnswer::State::active: return "active";
		case DepartureAnswer::State::leaving: return "leaving";
		case DepartureAnswer::State::drained: return "drained";
		case DepartureAnswer::State::retired: return "retired";
		case DepartureAnswer::State::refused: return "refused";
	}
	return "unknown";
}

} // namespace cluster::rpc
