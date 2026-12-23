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

// The shard RPC's seven methods with their envelopes (src/cluster/rpc_methods.h):
//   codec      each message round-trips with values, extremes included
//   malformed  truncations, wrong types, missing keys, trailing bytes and 20,000 random
//              mutations decode or throw Malformed, nothing else
//   wire       each method between two hosts with real messages; forward_write and get stream
//              their bodies; a malformed envelope is answered bad_request
//   xapiand_cluster_test_rpc_methods [case]

#include "cluster/replica_calls.h"
#include "cluster/rpc_methods.h"
#include "rpc_pair.h"
#include "rpc_samples.h"
#include "test_harness.h"

#include <cstring>  // for std::strcmp
#include <limits>   // for std::numeric_limits
#include <random>   // for std::mt19937_64

namespace {

using namespace rpc_samples;

void test_codec() {
	CHECK(rpc::Relayed::decode(relayed().encode()) == relayed());
	CHECK(rpc::Relayed::decode(rpc::Relayed{}.encode()) == rpc::Relayed{});
	CHECK(rpc::Answer::decode(answer().encode()) == answer());
	CHECK(rpc::StatsRequest::decode(stats_request().encode()) == stats_request());
	CHECK(rpc::StatsAnswer::decode(stats_answer().encode()) == stats_answer());
	const auto s = rpc::SearchRequest::decode(search_request().encode());
	CHECK(s.groups == search_request().groups);
	CHECK(s.query == search_request().query);
	CHECK(s.params == search_request().params);
	CHECK(s.stats == search_request().stats);
	CHECK(rpc::SearchAnswer::decode(search_answer().encode()) == search_answer());
	CHECK((rpc::CountAnswer::decode(rpc::CountAnswer{max64, {1, 2}}.encode()) == rpc::CountAnswer{max64, {1, 2}}));
	CHECK((rpc::InfoRequest::decode(rpc::InfoRequest{{9}}.encode()) == rpc::InfoRequest{{9}}));
	rpc::InfoAnswer info{MsgPack({{"7", {{"docs", 40}, {"leader", 2}}}})};
	CHECK(rpc::InfoAnswer::decode(info.encode()).info == info.info);
	const rpc::Keepalive k{"node1", "127.0.0.1:8880", "127.0.0.1:9880", max64, 12};
	CHECK(rpc::Keepalive::decode(k.encode()) == k);
	CHECK((rpc::KeepaliveAnswer::decode(rpc::KeepaliveAnswer{3, 99, max64}.encode()) == rpc::KeepaliveAnswer{3, 99, max64}));
	// Path invalidation's fields: the cache's epoch, the paths changed or a whole drop's reason.
	auto known = k;
	known.root_known = max64;
	CHECK(rpc::Keepalive::decode(known.encode()) == known);
	rpc::KeepaliveAnswer paths{3, 99, max64};
	paths.change = rpc::RootChange{rpc::RootChange::Whole::no, {"twitter", "twitter/user"}};
	CHECK(rpc::KeepaliveAnswer::decode(paths.encode()) == paths);
	paths.change = rpc::RootChange{rpc::RootChange::Whole::lead, {}};
	CHECK(rpc::KeepaliveAnswer::decode(paths.encode()) == paths);
	using Op = rpc::PlacementRequest::Op;
	for (const auto& r : {rpc::PlacementRequest{Op::record, "twitter/user", 0, 0}, rpc::PlacementRequest{Op::paths, "", 0, 0, max64},
						  rpc::PlacementRequest{Op::create, "a", max64, 0xffffffffu}, rpc::PlacementRequest{Op::tombstones, "twitter/user", 0, 0}})
		CHECK(rpc::PlacementRequest::decode(r.encode()) == r);
	rpc::PlacementRequest replace{Op::attributes, "twitter", 0, 0};
	replace.version = max64;
	replace.group = 0x4a33;
	replace.attributes = std::string("\x81\xa1x\x01", 4);
	CHECK(rpc::PlacementRequest::decode(replace.encode()) == replace);
	rpc::PlacementAnswer conflict{9, std::string("\x01\x03\x00", 3), {}, false, 9};
	conflict.version = 3;
	conflict.conflict = true;
	CHECK(rpc::PlacementAnswer::decode(conflict.encode()) == conflict);
	const rpc::PlacementAnswer found{max64, std::string("\x01\x03\x00", 3), {}, false, max64}, listed{7, std::nullopt, {"a", "a/b"}},
		dropped{8, std::nullopt, {}, true}, absent{9, std::nullopt, {}, false, 12};
	CHECK(rpc::PlacementAnswer::decode(found.encode()) == found);
	CHECK(rpc::PlacementAnswer::decode(listed.encode()) == listed);
	CHECK(rpc::PlacementAnswer::decode(dropped.encode()) == dropped);
	CHECK(rpc::PlacementAnswer::decode(absent.encode()) == absent);
	using DOp = rpc::DepartureRequest::Op;
	for (const auto& r : {rpc::DepartureRequest{DOp::state, 0, false}, rpc::DepartureRequest{DOp::leave, 0, false},
						  rpc::DepartureRequest{DOp::retire, 0, false}, rpc::DepartureRequest{DOp::remove, max64, true}})
		CHECK(rpc::DepartureRequest::decode(r.encode()) == r);
	using DState = rpc::DepartureAnswer::State;
	for (const auto& a : {rpc::DepartureAnswer{DState::active, 0, ""}, rpc::DepartureAnswer{DState::leaving, max64, ""},
						  rpc::DepartureAnswer{DState::drained, 0, ""}, rpc::DepartureAnswer{DState::retired, 0, ""},
						  rpc::DepartureAnswer{DState::refused, 0, "root: node 1 holds the root group's only replica"}})
		CHECK(rpc::DepartureAnswer::decode(a.encode()) == a);
	CHECK((rpc::ColdRequest::decode(rpc::ColdRequest{max64, 0}.encode()) == rpc::ColdRequest{max64, 0}));
	using Cold = rpc::ColdReply::Answer;
	for (const auto a : {Cold::accepted, Cold::stale, Cold::wait})
		CHECK(rpc::ColdReply::decode(rpc::ColdReply{a}.encode()) == rpc::ColdReply{a});
	// D5's calls (join-leave.md, "The calls").
	const rpc::ShardMembership ms{max64, {{1, 3}, {4, max64}}, 5};
	const rpc::FoundRequest fr{"twitter/user/.__2", max64, 7, max64};
	CHECK(rpc::FoundRequest::decode(fr.encode()) == fr);
	const rpc::ReplicaJoinRequest jr{"twitter/user", 9, 1, 5, ms};
	CHECK(rpc::ReplicaJoinRequest::decode(jr.encode()) == jr);
	CHECK((rpc::ReplicaJoinRequest::decode(rpc::ReplicaJoinRequest{}.encode()) == rpc::ReplicaJoinRequest{}));
	CHECK((rpc::LeaveRequest::decode(rpc::LeaveRequest{9, max64, 12}.encode()) == rpc::LeaveRequest{9, max64, 12}));
	CHECK((rpc::MembersRequest::decode(rpc::MembersRequest{max64}.encode()) == rpc::MembersRequest{max64}));
	CHECK(rpc::MembersAnswer::decode(rpc::MembersAnswer{ms}.encode()) == rpc::MembersAnswer{ms});
	using Outcome = rpc::ReplicaAnswer::Outcome;
	for (const auto o : {Outcome::ok, Outcome::done, Outcome::path, Outcome::held, Outcome::record, Outcome::unknown, Outcome::member})
		CHECK(rpc::ReplicaAnswer::decode(rpc::ReplicaAnswer{o}.encode()) == rpc::ReplicaAnswer{o});
	CHECK((rpc::DirectoryRequest::decode(rpc::DirectoryRequest{max64}.encode()) == rpc::DirectoryRequest{max64}));
	const rpc::DirectoryAnswer d{7, {{1, "127.0.0.1:9880", std::string(32, '\x5a'), 0, "node1"}, {max64, "[::1]:9880", std::string(32, '\0'), max64}}, {}, {2, max64 - 1}};
	CHECK(rpc::DirectoryAnswer::decode(d.encode()) == d);
	CHECK((rpc::DirectoryAnswer::decode(d.encode()).retired == std::vector<std::uint64_t>{2, max64 - 1}));  // M5's retired nodes
	CHECK(rpc::DirectoryAnswer::decode(d.encode()).members[1].boot == max64);  // the admitted boot (M7)
	CHECK(rpc::DirectoryAnswer::decode(d.encode()).members[0].name == "node1");  // its record's name (`GET /`)
	CHECK(rpc::DirectoryAnswer::decode(rpc::DirectoryAnswer{3, {}}.encode()).members.empty());
}

template <class T> bool malformed(std::string_view bytes) {
	try {
		(void)T::decode(bytes);
		return false;
	} catch (const rpc::Malformed&) {
		return true;
	}
}

// Every byte string decodes or throws Malformed; nothing else escapes.
template <class T> bool decodes_or_malformed(std::string_view bytes) {
	try {
		(void)T::decode(bytes);
	} catch (const rpc::Malformed&) {
	} catch (...) {
		return false;
	}
	return true;
}

void test_malformed() {
	const auto good = relayed().encode();
	for (std::size_t n = 0; n < good.size(); ++n)
		CHECK(malformed<rpc::Relayed>(std::string_view(good).substr(0, n)));
	CHECK(malformed<rpc::Relayed>(good + "x"));                                   // trailing bytes
	CHECK(malformed<rpc::PlacementRequest>(MsgPack({{"o", 3}, {"p", "a"}, {"s", 1}, {"r", 1}}).serialize()));  // no such operation
	CHECK(malformed<rpc::PlacementRequest>(MsgPack({{"o", 5}, {"p", "a"}, {"s", 1}, {"r", 1}, {"m", 0}}).serialize()));  // no such operation
	CHECK(malformed<rpc::PlacementRequest>(MsgPack({{"o", 4}, {"p", "a"}, {"s", 0}, {"r", 0}, {"m", 0}}).serialize()));  // attributes' stamp missing
	CHECK(malformed<rpc::DepartureRequest>(MsgPack({{"o", 4}, {"n", 0}, {"f", 0}}).serialize()));             // no such operation
	CHECK(malformed<rpc::DepartureRequest>(MsgPack({{"o", 3}, {"n", 2}, {"f", 2}}).serialize()));             // force not 0 or 1
	CHECK(malformed<rpc::DepartureAnswer>(MsgPack({{"s", 5}, {"g", 0}, {"r", ""}}).serialize()));             // no such state
	CHECK(malformed<rpc::ColdReply>(MsgPack({{"a", 3}}).serialize()));                                     // no such answer
	CHECK(malformed<rpc::ReplicaAnswer>(MsgPack({{"o", 7}}).serialize()));                                 // no such outcome
	CHECK(malformed<rpc::MembersAnswer>(MsgPack({{"s", {{"i", 1}, {"m", {1, 2, 3}}, {"x", 4}}}}).serialize()));  // a member without its node
	CHECK(malformed<rpc::ReplicaJoinRequest>(MsgPack({{"p", "a"}, {"g", 1}, {"c", 1}, {"n", 2}}).serialize()));  // no membership
	CHECK(malformed<rpc::FoundRequest>(MsgPack({{"p", 1}, {"g", 1}, {"c", 1}, {"r", 1}}).serialize()));  // a path that is not a string
	CHECK(malformed<rpc::Relayed>(MsgPack::ARRAY().serialize()));                 // not a map
	CHECK(malformed<rpc::Relayed>(MsgPack({{"v", "PUT"}}).serialize()));          // missing keys
	auto wrong = MsgPack::unserialize(good);
	wrong["h"] = 256;  // hops past a byte
	CHECK(malformed<rpc::Relayed>(wrong.serialize()));
	wrong = MsgPack::unserialize(good);
	wrong["g"] = -1;  // a negative group
	CHECK(malformed<rpc::Relayed>(wrong.serialize()));
	wrong = MsgPack::unserialize(good);
	wrong["p"] = 7;  // a path that is not a string
	CHECK(malformed<rpc::Relayed>(wrong.serialize()));
	auto stats = MsgPack::unserialize(stats_answer().encode());
	stats["g"].at(0)["t"]["text"]["hello"] = MsgPack({1});  // df without cf
	CHECK(malformed<rpc::StatsAnswer>(stats.serialize()));
	CHECK(malformed<rpc::InfoAnswer>(MsgPack({{"i", 1}}).serialize()));
	// Directory members: node 0, a repeated node, descending order and a short pin are malformed.
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {{0, "a:1", std::string(32, 'p')}}}.encode()));
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {{2, "a:1", std::string(32, 'p')}, {2, "b:1", std::string(32, 'q')}}}.encode()));
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {{3, "a:1", std::string(32, 'p')}, {2, "b:1", std::string(32, 'q')}}}.encode()));
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {{2, "a:1", std::string(31, 'p')}}}.encode()));
	// Retired nodes: node 0, a repeated node and descending order are malformed.
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {}, {}, {0}}.encode()));
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {}, {}, {3, 3}}.encode()));
	CHECK(malformed<rpc::DirectoryAnswer>(rpc::DirectoryAnswer{1, {}, {}, {3, 2}}.encode()));
	// A newer sender's extra key is ignored.
	auto newer = MsgPack::unserialize(good);
	newer["zz"] = "later";
	CHECK(rpc::Relayed::decode(newer.serialize()) == relayed());

	const std::string seeds[] = {good, answer().encode(), stats_request().encode(), stats_answer().encode(),
								 search_request().encode(), search_answer().encode(), rpc::Keepalive{}.encode(),
								 rpc::DirectoryAnswer{7, {{1, "a:1", std::string(32, 'p')}, {2, "b:2", std::string(32, 'q')}}}.encode(),
								 rpc::ReplicaJoinRequest{"a", 1, 1, 2, {1, {{1, 2}}, 2}}.encode()};
	std::mt19937_64 random(20261120);
	std::size_t escaped = 0;
	for (int i = 0; i < 20000; ++i) {
		std::string b = seeds[i % std::size(seeds)];
		for (int m = 1 + int(random() % 4); m--;) {
			const auto at = random() % (b.size() + 1);
			switch (random() % 3) {
				case 0: if (at < b.size()) b[at] = char(random()); break;
				case 1: b.insert(b.begin() + std::ptrdiff_t(at), char(random())); break;
				default: b.erase(at, 1 + random() % 4); break;
			}
		}
		escaped += !decodes_or_malformed<rpc::Relayed>(b) + !decodes_or_malformed<rpc::Answer>(b) +
				   !decodes_or_malformed<rpc::StatsRequest>(b) + !decodes_or_malformed<rpc::StatsAnswer>(b) +
				   !decodes_or_malformed<rpc::SearchRequest>(b) + !decodes_or_malformed<rpc::SearchAnswer>(b) +
				   !decodes_or_malformed<rpc::CountAnswer>(b) + !decodes_or_malformed<rpc::InfoRequest>(b) +
				   !decodes_or_malformed<rpc::InfoAnswer>(b) + !decodes_or_malformed<rpc::Keepalive>(b) +
				   !decodes_or_malformed<rpc::KeepaliveAnswer>(b) + !decodes_or_malformed<rpc::DirectoryRequest>(b) +
				   !decodes_or_malformed<rpc::DirectoryAnswer>(b) + !decodes_or_malformed<rpc::PlacementRequest>(b) +
				   !decodes_or_malformed<rpc::PlacementAnswer>(b) + !decodes_or_malformed<rpc::FoundRequest>(b) +
				   !decodes_or_malformed<rpc::ReplicaJoinRequest>(b) + !decodes_or_malformed<rpc::LeaveRequest>(b) +
				   !decodes_or_malformed<rpc::MembersAnswer>(b) + !decodes_or_malformed<rpc::ReplicaAnswer>(b);
	}
	CHECK_EQ(escaped, 0u);
}

void test_wire() {
	Pair p;
	auto& s = *p.service;
	// forward_write: the relayed request's body streamed in, the answer's body streamed out.
	s.serve(rpc::Method::forward_write, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::Relayed>(*call);
		if (!r)
			return;
		auto body = std::make_shared<std::string>();
		call->payload([call, body, r = *r](std::string_view bytes, bool end) {
			body->append(bytes);
			if (!end)
				return;
			rpc::Answer a{201, r.content_type, {{"X-Path", r.path}, {"X-Hops", std::to_string(r.hops)}}};
			const auto echo = std::to_string(body->size()) + ":" + r.verb;
			call->reply(a.encode(), echo.size(), echo);
		});
	});
	// get: the blob streamed out.
	s.serve(rpc::Method::get, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::Relayed>(*call);
		if (!r)
			return;
		const auto blob = bytes_at(r->group, 1 << 20);
		call->reply(answer().encode(), blob.size(), blob);
	});
	s.serve(rpc::Method::stats, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::StatsRequest>(*call);
		if (!r)
			return;
		rpc::StatsAnswer a;
		for (auto g : r->groups) {
			rpc::GroupStats gs{g, g * 10, g * 100, {}};
			for (const auto& [field, term] : r->terms)
				gs.terms[field][term] = {g, g + term.size()};
			a.groups.push_back(gs);
		}
		call->reply(a.encode());
	});
	s.serve(rpc::Method::search_partial, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::SearchRequest>(*call);
		if (!r)
			return;
		call->reply(rpc::SearchAnswer{r->query.serialize(), r->groups.size(), {r->groups.back()}}.encode());
	});
	s.serve(rpc::Method::count, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::SearchRequest>(*call);
		if (!r)
			return;
		call->reply(rpc::CountAnswer{r->groups.size() * 1000, {}}.encode());
	});
	s.serve(rpc::Method::info, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::InfoRequest>(*call);
		if (!r)
			return;
		MsgPack info = MsgPack::MAP();
		for (auto g : r->groups)
			info[std::to_string(g)] = MsgPack({{"docs", g}});
		call->reply(rpc::InfoAnswer{info}.encode());
	});
	s.serve(rpc::Method::keepalive, [](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<rpc::Keepalive>(*call);
		if (!r)
			return;
		call->reply(rpc::KeepaliveAnswer{call->node(), r->boot + 1}.encode());  // the caller's node, as authenticated
	});
	p.start();

	auto w = p.unary(rpc::Method::forward_write, relayed().encode(), bytes_at(0, 3 << 20));
	REQUIRE(w->wait());
	REQUIRE(!w->failure);
	const auto wa = rpc::Answer::decode(w->reply.envelope);
	CHECK_EQ(wa.status, 201);
	CHECK((wa.headers == std::vector<std::pair<std::string, std::string>>{{"X-Path", "/twitter/user/42"}, {"X-Hops", "1"}}));
	CHECK(w->reply.payload == std::to_string(3 << 20) + ":PUT");

	auto g = p.unary(rpc::Method::get, relayed().encode());
	REQUIRE(g->wait());
	REQUIRE(!g->failure);
	CHECK(rpc::Answer::decode(g->reply.envelope) == answer());
	CHECK(g->reply.payload == bytes_at(relayed().group, 1 << 20));

	auto st = p.unary(rpc::Method::stats, stats_request().encode());
	REQUIRE(st->wait());
	REQUIRE(!st->failure);
	const auto sa = rpc::StatsAnswer::decode(st->reply.envelope);
	REQUIRE_EQ(sa.groups.size(), 3u);
	CHECK_EQ(sa.groups[1].doc_count, 20u);
	CHECK_EQ(sa.groups[1].total_length, 200u);
	CHECK((sa.groups[1].terms.at("text").at("wörld") == rpc::TermStats{2, 2 + std::string("wörld").size()}));
	CHECK((sa.groups[2].terms.at("").at(std::string("\0b", 2)) == rpc::TermStats{max64, max64 + 2}));

	auto sp = p.unary(rpc::Method::search_partial, search_request().encode());
	REQUIRE(sp->wait());
	REQUIRE(!sp->failure);
	const auto spa = rpc::SearchAnswer::decode(sp->reply.envelope);
	CHECK(MsgPack::unserialize(spa.partial) == search_request().query);
	CHECK_EQ(spa.matches, 2u);
	CHECK((spa.failed == std::vector<std::uint64_t>{8}));

	auto c = p.unary(rpc::Method::count, search_request().encode());
	REQUIRE(c->wait());
	REQUIRE(!c->failure);
	CHECK_EQ(rpc::CountAnswer::decode(c->reply.envelope).count, 2000u);

	auto i = p.unary(rpc::Method::info, rpc::InfoRequest{{5, 6}}.encode());
	REQUIRE(i->wait());
	REQUIRE(!i->failure);
	CHECK(rpc::InfoAnswer::decode(i->reply.envelope).info == MsgPack({{"5", {{"docs", 5}}}, {"6", {{"docs", 6}}}}));

	auto k = p.unary(rpc::Method::keepalive, rpc::Keepalive{"node1", "a:1", "b:2", 41, 0}.encode());
	REQUIRE(k->wait());
	REQUIRE(!k->failure);
	CHECK((rpc::KeepaliveAnswer::decode(k->reply.envelope) == rpc::KeepaliveAnswer{1, 42}));

	// A malformed envelope is answered bad_request, with the decoder's reason.
	auto bad = p.unary(rpc::Method::keepalive, MsgPack({{"n", "x"}}).serialize());
	REQUIRE(bad->wait());
	REQUIRE(bad->failure.has_value());
	CHECK(bad->failure->status == rpc::Status::bad_request);
	CHECK(bad->failure->text.find("lacks") != std::string::npos);
}

// D5's calls served (join-leave.md, "The calls"): found, replica_join and leave reach the ReplicaCalls set at the
// call, each request whole and each outcome answered; none set answers unavailable, a step that fails internal, and a
// malformed request bad_request before the calls see it.
struct Calls final : cluster::ReplicaCalls {
	std::mutex mutex;
	std::vector<rpc::FoundRequest> founds;
	std::vector<rpc::ReplicaJoinRequest> joins;
	std::vector<rpc::LeaveRequest> leaves;
	std::optional<rpc::ReplicaAnswer::Outcome> next = rpc::ReplicaAnswer::Outcome::ok;
	// Set under the mutex the served thread reads it under: the reply that orders the two crosses a socket, unseen by TSan.
	void answer(std::optional<rpc::ReplicaAnswer::Outcome> outcome) {
		std::lock_guard hold(mutex);
		next = outcome;
	}
	void found(rpc::FoundRequest r, const cluster::WaitBound&, Done done) override {
		std::lock_guard hold(mutex);
		founds.push_back(std::move(r));
		std::thread([done = std::move(done), a = next] { done(a); }).detach();  // answered from another thread
	}
	void join(rpc::ReplicaJoinRequest r, Done done) override {
		std::lock_guard hold(mutex);
		joins.push_back(std::move(r));
		done(next);
	}
	void leave(rpc::LeaveRequest r, Done done) override {
		std::lock_guard hold(mutex);
		leaves.push_back(r);
		done(next);
	}
};

void test_replicas() {
	Pair p;
	std::atomic<cluster::ReplicaCalls*> current{nullptr};
	cluster::serve_replicas(*p.service, [&] { return current.load(); });
	p.start();
	using O = rpc::ReplicaAnswer::Outcome;
	const auto outcome = [&](rpc::Method m, std::string envelope) -> std::optional<O> {
		auto c = p.unary(m, std::move(envelope));
		CHECK(c->wait());
		if (!c->done || c->failure) {
			if (!c->done)
				return std::nullopt;
			std::printf("replicas: %s failed %s\n", std::string(rpc::name(m)).c_str(), std::string(rpc::name(c->failure->status)).c_str());
			return std::nullopt;
		}
		return rpc::ReplicaAnswer::decode(c->reply.envelope).outcome;
	};
	const rpc::FoundRequest found{"twitter/.__1", 77, 3, 41};
	const rpc::ReplicaJoinRequest join{"twitter/.__1", 77, 3, 5, {40, {{1, 2}, {4, 3}}, 5}};
	const rpc::LeaveRequest leave{77, 4, 42};
	// No calls set: unavailable.
	auto none = p.unary(rpc::Method::found, found.encode());
	REQUIRE(none->wait());
	CHECK(none->failure && none->failure->status == rpc::Status::unavailable);
	Calls calls;
	current = &calls;
	CHECK(outcome(rpc::Method::found, found.encode()) == O::ok);
	calls.answer(O::record);
	CHECK(outcome(rpc::Method::found, found.encode()) == O::record);
	calls.answer(O::member);
	CHECK(outcome(rpc::Method::replica_join, join.encode()) == O::member);
	calls.answer(O::done);
	CHECK(outcome(rpc::Method::leave, leave.encode()) == O::done);
	calls.answer(std::nullopt);  // the step threw
	auto failed = p.unary(rpc::Method::leave, leave.encode());
	REQUIRE(failed->wait());
	CHECK(failed->failure && failed->failure->status == rpc::Status::internal);
	auto bad = p.unary(rpc::Method::replica_join, MsgPack({{"p", "a"}, {"g", 1}, {"c", 1}, {"n", 2}}).serialize());
	REQUIRE(bad->wait());
	CHECK(bad->failure && bad->failure->status == rpc::Status::bad_request);
	std::lock_guard hold(calls.mutex);
	CHECK((calls.founds == std::vector<rpc::FoundRequest>{found, found}));
	CHECK((calls.joins == std::vector<rpc::ReplicaJoinRequest>{join}));
	CHECK((calls.leaves == std::vector<rpc::LeaveRequest>{leave, leave}));
	current = nullptr;
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"codec", test_codec}, {"malformed", test_malformed}, {"wire", test_wire}, {"replicas", test_replicas}};
	for (const auto& c : cases) {
		if (argc > 1 && std::strcmp(argv[1], c.name) != 0)
			continue;
		std::printf("%s\n", c.name);
		c.run();
	}
	if (testh::failures) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
