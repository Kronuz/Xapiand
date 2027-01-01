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

#include "cluster/search_host.h"

#include <cstdint>      // for std::uint64_t
#include <map>          // for std::map
#include <memory>       // for std::unique_ptr
#include <optional>     // for std::optional
#include <utility>      // for std::move

#include "cluster/server.h"               // for Server
#include "database/flags.h"               // for DB_OPEN, DB_LINEARIZABLE
#include "database/lock.h"                // for lock_shard
#include "database/shard.h"               // for Shard (lock_shard's endpoint)
#include "database/shard_group.h"         // for ShardGroup, GroupMarker, NotLeader
#include "endpoint.h"                     // for Endpoint
#include "engine/doc_view.h"              // for engine::DocView
#include "engine/error.h"                 // for engine::Error, engine::errc
#include "engine/host_asio.h"             // for engine::AsioHost
#include "engine/query.h"                 // for engine::Query, engine::QueryNode
#include "aggregations/aggregations.h"    // for AggregationMatchSpy
#include "msgpack.h"                      // for MsgPack
#include "multivalue/geospatialrange.h"   // for GeoSpatialRange
#include "multivalue/keymaker.h"          // for Multi_MultiValueKeyMaker
#include "multivalue/range.h"             // for MultipleValueRange, MultipleValueGE, MultipleValueLE
#include "../node.h"                      // for Node::get_local_node (src/node.h, not the cluster's)
#include "xapiand_exception.h"            // for ClientError
#include "xapiand_strings.hh"             // for strings::format

namespace cluster {

namespace {

// ---- the wire -------------------------------------------------------------------------------------------------------

[[noreturn]] void
malformed(const char* what)
{
	throw PartRefused(rpc::Status::bad_request, std::string("A malformed search part: ") + what);
}

const MsgPack&
item(const MsgPack& array, std::size_t at)
{
	if (!array.is_array() || at >= array.size()) {
		malformed("an array too short");
	}
	return array.at(at);
}

MsgPack
callback(const std::string& name, std::string serialized)
{
	MsgPack out = MsgPack::ARRAY();
	out.push_back(MsgPack(name));
	out.push_back(MsgPack(std::move(serialized)));
	return out;
}

// The host's callbacks, rebuilt by name from their serialized form (engine/callbacks.h).
std::unique_ptr<engine::PostingSource>
source_of(const std::string& name, std::string_view bytes)
{
	static const MultipleValueRange range;
	static const MultipleValueGE ge;
	static const MultipleValueLE le;
	static const GeoSpatialRange geo;
	for (const engine::PostingSource* prototype : {static_cast<const engine::PostingSource*>(&range), static_cast<const engine::PostingSource*>(&ge), static_cast<const engine::PostingSource*>(&le), static_cast<const engine::PostingSource*>(&geo)}) {
		if (prototype->name() == name) {
			return prototype->unserialize(bytes);
		}
	}
	throw engine::Error(engine::errc::invalid, "A search part names an unknown posting source: " + name);
}

std::unique_ptr<engine::KeyMaker>
sorter_of(const std::string& name, std::string_view bytes)
{
	static const Multi_MultiValueKeyMaker prototype;
	if (prototype.name() != name) {
		throw engine::Error(engine::errc::invalid, "A search part names an unknown sorter: " + name);
	}
	return prototype.unserialize(bytes);
}

std::unique_ptr<engine::MatchSpy>
spy_of(const std::string& name, std::string_view bytes)
{
	static const AggregationMatchSpy prototype;
	if (prototype.name() != name) {
		throw engine::Error(engine::errc::invalid, "A search part names an unknown spy: " + name);
	}
	return prototype.unserialize(bytes);
}

enum : std::uint64_t { k_term, k_combine, k_append, k_scale, k_wildcard, k_edit_distance, k_source };

MsgPack
query_to(const engine::Query& query)
{
	const auto* node = query.node();
	if (node == nullptr) {
		return MsgPack::NIL();
	}
	MsgPack out = MsgPack::ARRAY();
	switch (node->kind) {
		case engine::QueryKind::term:
			out.push_back(MsgPack(std::uint64_t(k_term)));
			out.push_back(MsgPack(node->field));
			out.push_back(MsgPack(node->str));
			out.push_back(MsgPack(std::uint64_t(node->wqf)));
			out.push_back(MsgPack(std::uint64_t(node->pos)));
			break;
		case engine::QueryKind::combine: {
			out.push_back(MsgPack(std::uint64_t(k_combine)));
			out.push_back(MsgPack(std::uint64_t(node->op)));
			out.push_back(MsgPack(node->binary));
			out.push_back(MsgPack(std::uint64_t(node->parameter)));
			MsgPack subs = MsgPack::ARRAY();
			for (const auto& sub : node->subqueries) {
				subs.push_back(query_to(sub));
			}
			out.push_back(std::move(subs));
			break;
		}
		case engine::QueryKind::append: {
			// A chain of appends nests without depth (MAX_QUERY_CLAUSES long): walked, never recursed.
			MsgPack links = MsgPack::ARRAY();
			std::vector<const engine::QueryNode*> chain;
			const engine::QueryNode* at = node;
			while (at != nullptr && at->kind == engine::QueryKind::append) {
				chain.push_back(at);
				at = at->subqueries[0].node();
			}
			out.push_back(MsgPack(std::uint64_t(k_append)));
			out.push_back(query_to(chain.back()->subqueries[0]));
			for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
				MsgPack link = MsgPack::ARRAY();
				link.push_back(MsgPack(std::uint64_t((*it)->op)));
				link.push_back(query_to((*it)->subqueries[1]));
				links.push_back(std::move(link));
			}
			out.push_back(std::move(links));
			break;
		}
		case engine::QueryKind::scale:
			out.push_back(MsgPack(std::uint64_t(k_scale)));
			out.push_back(MsgPack(node->factor));
			out.push_back(query_to(node->subqueries[0]));
			break;
		case engine::QueryKind::wildcard:
			out.push_back(MsgPack(std::uint64_t(k_wildcard)));
			out.push_back(MsgPack(node->field));
			out.push_back(MsgPack(node->str));
			out.push_back(MsgPack(std::uint64_t(node->parameter)));
			out.push_back(MsgPack(std::uint64_t(node->limit)));
			out.push_back(MsgPack(std::uint64_t(node->pattern_flags)));
			out.push_back(MsgPack(std::uint64_t(node->op)));
			break;
		case engine::QueryKind::edit_distance:
			out.push_back(MsgPack(std::uint64_t(k_edit_distance)));
			out.push_back(MsgPack(node->field));
			out.push_back(MsgPack(node->str));
			out.push_back(MsgPack(std::uint64_t(node->parameter)));
			out.push_back(MsgPack(std::uint64_t(node->limit)));
			out.push_back(MsgPack(std::uint64_t(node->op)));
			out.push_back(MsgPack(std::uint64_t(node->distance)));
			out.push_back(MsgPack(std::uint64_t(node->prefix_length)));
			break;
		case engine::QueryKind::source:
			out.push_back(MsgPack(std::uint64_t(k_source)));
			out.push_back(callback(node->src->name(), node->src->serialize()));
			break;
	}
	return out;
}

engine::Query
query_from(const MsgPack& in)
{
	if (!in.is_array()) {
		return {};
	}
	const auto u = [&](std::size_t at) { return item(in, at).as_u64(); };
	const auto str = [&](std::size_t at) { return item(in, at).as_str(); };
	switch (u(0)) {
		case k_term:
			return engine::Query::term(str(1), str(2), static_cast<engine::termcount>(u(3)), static_cast<engine::termpos>(u(4)));
		case k_combine: {
			const auto op = static_cast<engine::Op>(u(1));
			const auto& subs = item(in, 4);
			if (item(in, 2).as_boolean()) {
				return engine::Query::combine(op, query_from(item(subs, 0)), query_from(item(subs, 1)));
			}
			std::vector<engine::Query> queries;
			queries.reserve(subs.size());
			for (std::size_t i = 0; i < subs.size(); ++i) {
				queries.push_back(query_from(subs.at(i)));
			}
			return engine::Query::combine(op, std::move(queries), static_cast<engine::termcount>(u(3)));
		}
		case k_append: {
			auto query = query_from(item(in, 1));
			const auto& links = item(in, 2);
			for (std::size_t i = 0; i < links.size(); ++i) {
				const auto& link = links.at(i);
				query = engine::Query::append(static_cast<engine::Op>(item(link, 0).as_u64()), std::move(query), query_from(item(link, 1)));
			}
			return query;
		}
		case k_scale:
			return engine::Query::scale(query_from(item(in, 2)), item(in, 1).as_f64());
		case k_wildcard:
			return engine::Query::wildcard(str(1), str(2), static_cast<engine::termcount>(u(3)), static_cast<engine::Expansion>(u(4)), static_cast<unsigned>(u(5)), static_cast<engine::Op>(u(6)));
		case k_edit_distance:
			return engine::Query::edit_distance(str(1), str(2), static_cast<engine::termcount>(u(3)), static_cast<engine::Expansion>(u(4)), static_cast<engine::Op>(u(5)), static_cast<unsigned>(u(6)), static_cast<std::size_t>(u(7)));
		case k_source: {
			const auto& cb = item(in, 1);
			return engine::Query::source(source_of(item(cb, 0).as_str(), item(cb, 1).as_str()));
		}
		default:
			malformed("an unknown query node");
	}
}

MsgPack
statistics_to(const std::vector<engine::IndexStatistics>& all)
{
	MsgPack out = MsgPack::ARRAY();
	for (const auto& s : all) {
		MsgPack one = MsgPack::ARRAY();
		one.push_back(MsgPack(s.documents));
		one.push_back(MsgPack(s.total_length));
		MsgPack fields = MsgPack::ARRAY();
		for (const auto& [field, terms] : s.terms) {
			MsgPack entry = MsgPack::ARRAY();
			entry.push_back(MsgPack(field));
			MsgPack list = MsgPack::ARRAY();
			for (const auto& [term, t] : terms) {
				MsgPack row = MsgPack::ARRAY();
				row.push_back(MsgPack(term));
				row.push_back(MsgPack(t.df));
				row.push_back(MsgPack(t.cf));
				list.push_back(std::move(row));
			}
			entry.push_back(std::move(list));
			fields.push_back(std::move(entry));
		}
		one.push_back(std::move(fields));
		MsgPack expansions = MsgPack::ARRAY();
		for (const auto& matched : s.expansions) {
			MsgPack list = MsgPack::ARRAY();
			for (const auto& ft : matched) {
				list.push_back(MsgPack(ft.field));
				list.push_back(MsgPack(ft.term));
			}
			expansions.push_back(std::move(list));
		}
		one.push_back(std::move(expansions));
		out.push_back(std::move(one));
	}
	return out;
}

std::vector<engine::IndexStatistics>
statistics_from(const MsgPack& in)
{
	std::vector<engine::IndexStatistics> all;
	for (std::size_t i = 0; i < in.size(); ++i) {
		const auto& one = item(in, i);
		engine::IndexStatistics s;
		s.documents = item(one, 0).as_u64();
		s.total_length = item(one, 1).as_u64();
		const auto& fields = item(one, 2);
		for (std::size_t f = 0; f < fields.size(); ++f) {
			const auto& entry = fields.at(f);
			auto& terms = s.terms[item(entry, 0).as_str()];
			const auto& list = item(entry, 1);
			for (std::size_t t = 0; t < list.size(); ++t) {
				const auto& row = list.at(t);
				terms[item(row, 0).as_str()] = {item(row, 1).as_u64(), item(row, 2).as_u64()};
			}
		}
		const auto& expansions = item(one, 3);
		for (std::size_t e = 0; e < expansions.size(); ++e) {
			const auto& list = expansions.at(e);
			auto& matched = s.expansions.emplace_back();
			for (std::size_t t = 0; t + 1 < list.size(); t += 2) {
				matched.push_back({list.at(t).as_str(), list.at(t + 1).as_str()});
			}
		}
		all.push_back(std::move(s));
	}
	return all;
}

MsgPack
shards_to(const std::vector<PartShard>& shards)
{
	MsgPack out = MsgPack::ARRAY();
	for (const auto& p : shards) {
		MsgPack row = MsgPack::ARRAY();
		row.push_back(MsgPack(p.group));
		row.push_back(MsgPack(p.incarnation));
		row.push_back(MsgPack(std::uint64_t(p.position)));
		row.push_back(MsgPack(std::uint64_t(p.index)));
		row.push_back(MsgPack(std::uint64_t(p.shard)));
		row.push_back(MsgPack(std::uint64_t(p.shards)));
		out.push_back(std::move(row));
	}
	return out;
}

std::vector<PartShard>
shards_from(const MsgPack& in)
{
	std::vector<PartShard> shards;
	for (std::size_t i = 0; i < in.size(); ++i) {
		const auto& row = item(in, i);
		shards.push_back({item(row, 0).as_u64(), item(row, 1).as_u64(), static_cast<std::size_t>(item(row, 2).as_u64()),
			static_cast<std::uint32_t>(item(row, 3).as_u64()), static_cast<std::uint32_t>(item(row, 4).as_u64()),
			static_cast<std::uint32_t>(item(row, 5).as_u64())});
	}
	return shards;
}

MsgPack
names_to(std::span<const std::string> names)
{
	MsgPack out = MsgPack::ARRAY();
	for (const auto& name : names) {
		out.push_back(MsgPack(name));
	}
	return out;
}

std::vector<std::string>
names_from(const MsgPack& in)
{
	std::vector<std::string> names;
	for (std::size_t i = 0; i < in.size(); ++i) {
		names.push_back(item(in, i).as_str());
	}
	return names;
}

// A part's request: everything of engine::SearchRequest a node searches with but the statistics, `index_of` and
// the budget, which are the serving node's to set.
MsgPack
request_to(const engine::SearchRequest& r)
{
	MsgPack out = MsgPack::ARRAY();
	out.push_back(query_to(r.query->source()));
	out.push_back(MsgPack(std::uint64_t(r.first)));
	out.push_back(MsgPack(std::uint64_t(r.maxitems)));
	out.push_back(MsgPack(std::uint64_t(r.check_at_least)));
	out.push_back(r.sorter != nullptr ? callback(r.sorter->name(), r.sorter->serialize()) : MsgPack::ARRAY());
	out.push_back(MsgPack(std::uint64_t(r.collapse_key)));
	out.push_back(MsgPack(std::uint64_t(r.collapse_max)));
	out.push_back(MsgPack(std::uint64_t(r.order)));
	out.push_back(r.spy != nullptr ? callback(r.spy->name(), r.spy->serialize()) : MsgPack::ARRAY());
	out.push_back(MsgPack(r.report_keys));
	return out;
}

// What a decoded request owns: SearchRequest borrows each.
struct Owned {
	std::unique_ptr<engine::PreparedQuery> query;
	std::unique_ptr<engine::KeyMaker> sorter;
	std::unique_ptr<engine::MatchSpy> spy;
	std::vector<engine::IndexStatistics> statistics;
	engine::SearchRequest request;
};

void
request_from(const MsgPack& in, Owned& owned)
{
	owned.query = engine::prepare(query_from(item(in, 0)));
	auto& r = owned.request;
	r.query = owned.query.get();
	r.first = static_cast<engine::doccount>(item(in, 1).as_u64());
	r.maxitems = static_cast<engine::doccount>(item(in, 2).as_u64());
	r.check_at_least = static_cast<engine::doccount>(item(in, 3).as_u64());
	if (const auto& s = item(in, 4); s.size() == 2) {
		owned.sorter = sorter_of(item(s, 0).as_str(), item(s, 1).as_str());
		r.sorter = owned.sorter.get();
	}
	r.collapse_key = static_cast<engine::valueno>(item(in, 5).as_u64());
	r.collapse_max = static_cast<engine::doccount>(item(in, 6).as_u64());
	r.order = static_cast<engine::DocidOrder>(item(in, 7).as_u64());
	if (const auto& s = item(in, 8); s.size() == 2) {
		owned.spy = spy_of(item(s, 0).as_str(), item(s, 1).as_str());
		r.spy = owned.spy.get();
	}
	r.report_keys = item(in, 9).as_boolean();
}

MsgPack
answer_to(const PartAnswer& a)
{
	MsgPack out = MsgPack::ARRAY();
	MsgPack hits = MsgPack::ARRAY();
	for (const auto& h : a.result.hits) {
		MsgPack row = MsgPack::ARRAY();
		row.push_back(MsgPack(std::uint64_t(h.did)));
		row.push_back(MsgPack(h.weight));
		row.push_back(MsgPack(std::uint64_t(h.rank)));
		row.push_back(MsgPack(std::int64_t(h.percent)));
		row.push_back(MsgPack(h.key));
		row.push_back(MsgPack(h.value));
		hits.push_back(std::move(row));
	}
	out.push_back(std::move(hits));
	out.push_back(MsgPack(std::uint64_t(a.result.estimated)));
	out.push_back(MsgPack(a.result.top));
	out.push_back(MsgPack(a.aggregations));
	MsgPack documents = MsgPack::ARRAY();
	for (const auto& d : a.documents) {
		documents.push_back(MsgPack(d));
	}
	out.push_back(std::move(documents));
	return out;
}

PartAnswer
answer_from(const MsgPack& in)
{
	PartAnswer a;
	const auto& hits = item(in, 0);
	for (std::size_t i = 0; i < hits.size(); ++i) {
		const auto& row = hits.at(i);
		engine::Hit h;
		h.did = item(row, 0).as_u64();
		h.weight = item(row, 1).as_f64();
		h.rank = static_cast<engine::doccount>(item(row, 2).as_u64());
		h.percent = static_cast<int>(item(row, 3).as_i64());
		h.key = item(row, 4).as_str();
		h.value = item(row, 5).as_str();
		a.result.hits.push_back(std::move(h));
	}
	a.result.estimated = static_cast<engine::doccount>(item(in, 1).as_u64());
	a.result.top = item(in, 2).as_f64();
	a.aggregations = item(in, 3).as_str();
	const auto& documents = item(in, 4);
	for (std::size_t i = 0; i < documents.size(); ++i) {
		a.documents.push_back(documents.at(i).as_str());
	}
	return a;
}

MsgPack
unpacked(std::string_view bytes)
{
	try {
		return MsgPack::unserialize(bytes);
	} catch (const std::exception&) {
		malformed("not MessagePack");
	}
}

// ---- serving a part -------------------------------------------------------------------------------------------------

// A part's shards opened from this node's pool by path (`recorded_endpoints`' names), pinned until the part ends. The
// asker's flags open read-only (a read with the barrier, D248, keeps it), and no replica at the path, one of another
// group or incarnation, or one whose barrier refused the read (NotLeader) is not the asked shard: the part answers
// that this node does not hold it, so the asker moves on to another replica. Each pin's wait ends by the part's
// `bound` (D208): the coordinator's request bound in process, rpc_entry at a peer.
class PoolShards final : public LocalShards {
public:
	PoolShards(int flags, WaitBound bound) : flags_(DB_OPEN | (flags & DB_LINEARIZABLE)), bound_(bound) { }

	task::task<engine::Shard*> shard(const PartShard& part, std::string_view index) override {
		if (const auto found = open_.find(part.position); found != open_.end()) {
			co_return found->second.engine;
		}
		const auto path = part.shards == 1 ? std::string(index) : strings::format("{}/.__{}", index, part.shard + 1);
		auto& held = open_[part.position];
		held.lock.emplace(Endpoint(path, ::Node::get_local_node()), flags_, task::cancel_token{}, bound_);
		const ShardGroup* group = nullptr;
		try {
			co_await held.lock->pin();
			group = (*held.lock)->group();
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::not_found) {
				throw;
			}
			// Deleted, or never here: not the asked shard either.
		}
		if (group == nullptr || group->marker.group != part.group || group->marker.incarnation != part.incarnation) {
			open_.erase(part.position);
			co_return nullptr;
		}
		bool refused = false;
		try {
			held.engine = co_await (*held.lock)->engine_for_read();
		} catch (const NotLeader&) {
			refused = true;
		}
		if (refused) {
			open_.erase(part.position);
			co_return nullptr;
		}
		co_return held.engine;
	}

private:
	struct Held {
		std::optional<lock_shard> lock;
		engine::Shard* engine = nullptr;
	};
	int flags_;
	WaitBound bound_;
	std::map<std::size_t, Held> open_;  // by position: each lock stays where it was made
};

task::task<std::string>
document_of(engine::Shard& shard, engine::docid did, const std::vector<engine::valueno>& slots)
{
	const auto view = co_await shard.get(did);
	MsgPack doc = MsgPack::ARRAY();
	doc.push_back(MsgPack(view->data()));
	MsgPack values = MsgPack::ARRAY();
	for (const auto slot : slots) {
		values.push_back(MsgPack(view->value(slot)));
	}
	doc.push_back(std::move(values));
	co_return doc.serialize();
}

// A part searched here, each hit's document read from the shard that found it while the part still pins it.
task::task<PartAnswer>
search_here(PoolShards& local, const SearchPart& part, const std::vector<engine::valueno>& slots)
{
	auto answer = co_await serve_search(local, part);
	if (!slots.empty()) {
		const auto k = part.shards.size();
		answer.documents.reserve(answer.result.hits.size());
		for (const auto& hit : answer.result.hits) {
			const auto& at = part.shards[(hit.did - 1) % k];
			auto* shard = co_await local.shard(at, part.indexes[at.index]);
			answer.documents.push_back(co_await document_of(*shard, static_cast<engine::docid>((hit.did - 1) / k + 1), slots));
		}
	}
	co_return answer;
}

std::vector<engine::valueno>
slots_from(const MsgPack& in)
{
	std::vector<engine::valueno> slots;
	for (std::size_t i = 0; i < in.size(); ++i) {
		slots.push_back(static_cast<engine::valueno>(item(in, i).as_u64()));
	}
	return slots;
}

MsgPack
slots_to(const std::vector<engine::valueno>& slots)
{
	MsgPack out = MsgPack::ARRAY();
	for (const auto slot : slots) {
		out.push_back(MsgPack(std::uint64_t(slot)));
	}
	return out;
}

// Stats envelope: [shards, names, query, flags]; search envelope: [shards, names, request, statistics, flags, slots].
task::task<std::string>
serve_part(rpc::Method method, std::string_view envelope, WaitBound bound)
{
	const auto in = unpacked(envelope);
	const auto shards = shards_from(item(in, 0));
	const auto names = names_from(item(in, 1));
	try {
		if (method == rpc::Method::stats) {
			const auto query = engine::prepare(query_from(item(in, 2)));
			PoolShards local(static_cast<int>(item(in, 3).as_i64()), bound);
			const StatsPart part{query.get(), shards, {}, names};
			co_return statistics_to(co_await serve_stats(local, part)).serialize();
		}
		Owned owned;
		request_from(item(in, 2), owned);
		owned.statistics = statistics_from(item(in, 3));
		owned.request.statistics = owned.statistics;
		PoolShards local(static_cast<int>(item(in, 4).as_i64()), bound);
		const SearchPart part{&owned.request, shards, {}, names};
		co_return answer_to(co_await search_here(local, part, slots_from(item(in, 5)))).serialize();
	} catch (const engine::Error& error) {
		if (error.kind == engine::errc::syntax || error.kind == engine::errc::invalid) {
			throw PartRefused(rpc::Status::bad_request, error.description());
		}
		throw;
	} catch (const ClientError& error) {
		throw PartRefused(rpc::Status::bad_request, error.what());
	}
}

// ---- the coordinator ------------------------------------------------------------------------------------------------

class ServerMap final : public ShardMapView {
public:
	explicit ServerMap(Server& server) : server_(server) { }
	NodeId self() const override { return server_.node(); }
	task::task<IndexShards> shards(std::string_view index, Clock::time_point deadline) const override {
		co_return co_await server_.shards(std::string(index), deadline);
	}
	bool up(NodeId node) const override { return server_.up(node); }

private:
	Server& server_;
};

// Its own parts in process, the same function a peer runs; the others' over the shard RPC.
class ServerNodes final : public Nodes {
public:
	ServerNodes(Server& server, int flags, std::vector<engine::valueno> slots, WaitBound bound) :
		server_(server), flags_(flags), slots_(std::move(slots)), bound_(bound) { }

	task::task<std::vector<engine::IndexStatistics>> stats(NodeId node, const StatsPart& part) override {
		if (node == server_.node()) {
			PoolShards local(flags_, bound_);
			co_return co_await serve_stats(local, part);
		}
		MsgPack out = MsgPack::ARRAY();
		out.push_back(shards_to(part.shards));
		out.push_back(names_to(part.indexes));
		out.push_back(query_to(part.query->source()));
		out.push_back(MsgPack(std::int64_t(flags_)));
		co_return statistics_from(co_await asked(node, rpc::Method::stats, out.serialize(), part.deadline));
	}

	task::task<PartAnswer> search(NodeId node, const SearchPart& part) override {
		if (node == server_.node()) {
			PoolShards local(flags_, bound_);
			co_return co_await search_here(local, part, slots_);
		}
		MsgPack out = MsgPack::ARRAY();
		out.push_back(shards_to(part.shards));
		out.push_back(names_to(part.indexes));
		out.push_back(request_to(*part.request));
		out.push_back(statistics_to(std::vector<engine::IndexStatistics>(part.request->statistics.begin(), part.request->statistics.end())));
		out.push_back(MsgPack(std::int64_t(flags_)));
		out.push_back(slots_to(slots_));
		co_return answer_from(co_await asked(node, rpc::Method::search_partial, out.serialize(), part.deadline));
	}

private:
	// The answer, back on the asking task's scheduler; a request error ends the search, anything else is the replica's.
	task::task<MsgPack> asked(NodeId node, rpc::Method method, std::string envelope, Clock::time_point deadline) {
		const auto home = task::current();
		auto answer = co_await server_.ask(node, method, std::move(envelope), deadline);
		co_await task::schedule_on{home};
		if (answer.failure) {
			const auto& f = *answer.failure;
			if (f.fault == rpc::Fault::status && f.status == rpc::Status::bad_request) {
				throw engine::Error(engine::errc::syntax, f.text);
			}
			throw engine::Error(engine::errc::network, f.message());
		}
		try {
			co_return MsgPack::unserialize(answer.envelope);
		} catch (const std::exception&) {
			throw engine::Error(engine::errc::network, "A node answered a search part that is not MessagePack");
		}
	}

	Server& server_;
	int flags_;
	std::vector<engine::valueno> slots_;
	WaitBound bound_;   // the request's: its own parts' pins end by it
};

}  // namespace


HitDocument
HitDocument::decode(std::string_view bytes)
{
	const auto in = MsgPack::unserialize(bytes);
	HitDocument doc;
	doc.data = item(in, 0).as_str();
	const auto& values = item(in, 1);
	for (std::size_t i = 0; i < values.size(); ++i) {
		doc.values.push_back(values.at(i).as_str());
	}
	return doc;
}


std::string
encode_query(const engine::Query& query)
{
	return query_to(query).serialize();
}


engine::Query
decode_query(std::string_view bytes)
{
	return query_from(unpacked(bytes));
}


bool
open(Server& server) noexcept
{
	return !server.closed();
}


task::task<FanoutResult>
fan_out(Server& server, std::vector<std::string> indexes, const engine::SearchRequest& request, int flags, std::vector<engine::valueno> slots,
	WaitBound bound)
{
	ServerMap map(server);
	ServerNodes nodes(server, flags, std::move(slots), bound);
	co_return co_await search(map, nodes, indexes, request, bound.deadline());
}


task::task<StatisticsResult>
fan_out_statistics(Server& server, std::vector<std::string> indexes, const engine::PreparedQuery& query, int flags,
	WaitBound bound)
{
	ServerMap map(server);
	ServerNodes nodes(server, flags, {}, bound);
	co_return co_await statistics(map, nodes, indexes, query, bound.deadline());
}


task::task<std::string>
PoolParts::serve(rpc::Method method, std::string envelope, WaitBound bound)
{
	if (reactors_.empty()) {
		throw PartRefused(rpc::Status::unavailable, "no HTTP reactor serves search parts");
	}
	co_await task::schedule_on{task::scheduler_ref::of(*reactors_[next_.fetch_add(1, std::memory_order_relaxed) % reactors_.size()])};
	co_return co_await serve_part(method, envelope, bound);
}

}  // namespace cluster
