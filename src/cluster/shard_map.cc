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

#include "cluster/shard_map.h"

#include <algorithm>  // for std::max
#include <chrono>     // for std::chrono::seconds
#include <future>     // for std::promise
#include <memory>     // for std::make_shared
#include <tuple>      // for std::tuple
#include <utility>    // for std::move

#include <asio/post.hpp>
#include <asio/steady_timer.hpp>

#include "cluster/replica_calls.h"  // for ReplicaCalls
#include "cluster/root_write_trace.h" // for cluster::trace::root_write (exploration probe)
#include "cluster/tombstone.h"      // for cluster::tombstoned

#include "task_asio.hh"  // for task::await_asio

namespace cluster {

namespace sp = strata::placement;
namespace cs = kronuz::consensus;

std::vector<ShardReplicas>
replicas_of(const sp::namespace_record& record)
{
	std::vector<ShardReplicas> out;
	out.reserve(record.shards.size());
	for (const auto& s : record.shards) {
		ShardReplicas r{s.group, s.incarnation, {}};
		for (const auto& m : s.members) {
			if (m.role != sp::role::witness) {
				r.replicas.push_back(m.node);
			}
		}
		out.push_back(std::move(r));
	}
	return out;
}


GroupInstall
install_of(cs::Identity cluster, const sp::shard& shard, NodeId self)
{
	GroupInstall g;
	g.group = shard.group;
	g.incarnation = shard.incarnation;
	for (const auto& m : shard.members) {
		if (m.node == self) {
			g.role = m.role == sp::role::voter ? GroupInstall::Role::founder : GroupInstall::Role::joiner;
		}
	}
	if (g.role == GroupInstall::Role::none) {
		return g;
	}
	g.configuration.cluster = cluster;
	g.configuration.local = self;
	// One configuration id per group incarnation, the same at every founder: 'G', the group id
	// and the incarnation's low 56 bits, big-endian.
	g.configuration.configuration[0] = 'G';
	for (int i = 0; i != 8; ++i) {
		g.configuration.configuration[std::size_t(1 + i)] = static_cast<char>((shard.group >> (8 * (7 - i))) & 0xff);
	}
	for (int i = 0; i != 7; ++i) {
		g.configuration.configuration[std::size_t(9 + i)] = static_cast<char>((shard.incarnation >> (8 * (6 - i))) & 0xff);
	}
	if (g.role == GroupInstall::Role::founder) {
		for (const auto& m : shard.members) {
			if (m.role == sp::role::voter) {
				g.configuration.voters.push_back(m.node);
			}
		}
	}
	return g;
}


std::vector<GroupInstall>
installs_of(cs::Identity cluster, const sp::namespace_record& record, NodeId self)
{
	std::vector<GroupInstall> out;
	for (const auto& s : record.shards) {
		auto g = install_of(cluster, s, self);
		if (g.role != GroupInstall::Role::none) {
			out.push_back(std::move(g));
		}
	}
	return out;
}


ShardMap::ShardMap(membership::RootRecords* root, NodeId self, std::function<bool(NodeId)> up, asio::any_io_executor home,
				   Remote remote, std::size_t capacity)
	: root_(root), self_(self), up_(std::move(up)), home_(std::move(home)), remote_(std::move(remote)),
	  capacity_(std::max<std::size_t>(1, capacity)), view_(root ? root->view() : std::make_shared<membership::RecordsView>())
{
}


ShardMap::~ShardMap()
{
	end();
}


void
ShardMap::end() const
{
	const std::lock_guard held(life_->m);
	life_->alive = false;
}


ShardMap::Held
ShardMap::hold(Life& life)
{
	Held held(life.m);
	if (!life.alive) {
		held.unlock();
	}
	return held;
}


bool
ShardMap::leads() const
{
	return root_ && root_->leader() == self_;
}


void
ShardMap::changed(std::uint64_t known, std::uint64_t epoch, const rpc::RootChange& change)
{
	using Whole = rpc::RootChange::Whole;
	auto whole = change.whole;
	if (whole == Whole::no && known != epoch_) {
		whole = Whole::floor;  // the paths answer another epoch than the one this cache is at
	} else if (whole != Whole::lead && epoch < epoch_) {
		whole = Whole::back;
	}
	epoch_ = epoch;
	if (whole == Whole::no) {
		if (change.paths.empty()) {
			return;  // no namespace command applied: records, placements and answers in flight all stand
		}
		for (const auto& path : change.paths) {
			placed_.erase(path);
			view_->erase(membership::ViewKey{path});  // an answer in flight may predate the change: used, not kept
		}
		return;
	}
	drops_[std::size_t(whole)].fetch_add(1, std::memory_order_relaxed);
	if (whole != Whole::lead) {
		view_->clear();  // a lost lead is RootRecords::take's clear, the view's one role clear
	}
	placed_.clear();
}


void
ShardMap::forget(const std::string& index) const
{
	placed_.erase(index);
	view_->erase(membership::ViewKey{index});
}


void
ShardMap::fill(const membership::ViewKey& key, const membership::RootRead& r, Generation at) const
{
	using Outcome = membership::RootRead::Outcome;
	if (r.outcome == Outcome::absent) {
		view_->erase(key);
		return;
	}
	if (r.outcome != Outcome::present) {
		return;
	}
	if (view_->size() >= capacity_ && !view_->get(key)) {
		bounded_.fetch_add(1, std::memory_order_relaxed);
		view_->clear();  // a miss reads the record again; the clear refuses this fill too
		return;
	}
	view_->try_insert(key, std::make_shared<const membership::Kept>(membership::Kept{*r.record, r.version}), at);
}


// At the root leader, from its records; the answer's root is the epoch they were read at, or later.
void
ShardMap::answer(rpc::PlacementRequest request, std::function<void(Answer, bool)> done) const
{
	auto* root = root_;
	switch (request.op) {
		case rpc::PlacementRequest::Op::record:
			// Unknown is no answer (the caller hears `unavailable`); absent names the root index it was read at.
			root->index_at(std::move(request.path), [root, done = std::move(done)](membership::RootRead r) {
				if (r.outcome == membership::RootRead::Outcome::unknown) {
					done(std::nullopt, false);
					return;
				}
				rpc::PlacementAnswer a{root->epoch(), std::nullopt, {}};
				a.root_index = r.index;
				if (r.record) {
					a.record = sp::encode(*r.record);
					a.version = r.version;
				}
				done(std::move(a), false);
			});
			break;
		case rpc::PlacementRequest::Op::attributes:
			root->replace_attributes(std::move(request.path), sp::namespace_stamp{request.group, request.version}, std::move(request.attributes),
				[root, done = std::move(done)](membership::AttributesAnswer r) {
					using Outcome = membership::AttributesAnswer::Outcome;
					if (r.outcome == Outcome::unknown || r.outcome == Outcome::unplaced) {
						done(std::nullopt, r.outcome == Outcome::unplaced);
						return;
					}
					rpc::PlacementAnswer a{root->epoch(), std::nullopt, {}};
					a.root_index = r.current.index;
					if (r.current.record) {
						a.record = sp::encode(*r.current.record);
						a.version = r.current.version;
					}
					a.conflict = r.outcome == Outcome::conflict;
					done(std::move(a), false);
				});
			break;
		case rpc::PlacementRequest::Op::create:
			// Not committed is an answer with no record; unplaced is no answer, asked again.
			root->create_index(std::move(request.path), std::size_t(request.shards), request.rf,
				[root, done = std::move(done)](membership::CreateAnswer r) {
					if (r.unplaced) {
						done(std::nullopt, true);
						return;
					}
					rpc::PlacementAnswer a{root->epoch(), std::nullopt, {}};
					if (r.record) {
						a.record = sp::encode(*r.record);
					}
					done(std::move(a), false);
				});
			break;
		case rpc::PlacementRequest::Op::paths:
			root->paths(std::move(request.path), std::size_t(request.limit), [root, done = std::move(done)](std::vector<std::string> paths) {
				done(rpc::PlacementAnswer{root->epoch(), std::nullopt, std::move(paths)}, false);
			});
			break;
		case rpc::PlacementRequest::Op::tombstones:
			root->tombstones(NodeId(request.node), [root, done = std::move(done)](std::optional<std::vector<std::string>> paths) {
				if (!paths) {
					done(std::nullopt, false);
					return;
				}
				done(rpc::PlacementAnswer{root->epoch(), std::nullopt, std::move(*paths)}, false);
			});
			break;
	}
}


namespace {

// One ask of the root leader: a lookup asks again after it, until its own bound.
constexpr auto ask_bound = std::chrono::seconds(2);

// Whether a failed ask of the root leader is asked again: a read always; a write (create, attributes) only when
// the root certainly did not take it (not sent, not started, refused by a node that does not lead), never after a
// timeout, whose outcome is unknown.
bool
again_after(rpc::PlacementRequest::Op op, const std::optional<rpc::Failure>& failure)
{
	using Op = rpc::PlacementRequest::Op;
	if (op == Op::record || op == Op::paths || op == Op::tombstones) {
		return true;
	}
	if (!failure) {
		return false;
	}
	switch (failure->fault) {
		case rpc::Fault::expired:
		case rpc::Fault::not_connected:
		case rpc::Fault::not_processed:
		case rpc::Fault::overloaded:
			return true;
		case rpc::Fault::status:
			return failure->status == rpc::Status::not_leader;
		default:
			return false;
	}
}

}  // namespace


namespace {

bool
traced(rpc::PlacementRequest::Op op)
{
	return op == rpc::PlacementRequest::Op::attributes || op == rpc::PlacementRequest::Op::create;
}

}  // namespace


void
ShardMap::lookup(rpc::PlacementRequest request, const WaitBound& bound, std::function<void(Answer)> done) const
{
	lookup_until(std::move(request), bound.deadline(), std::chrono::milliseconds(100), std::move(done));
}


void
ShardMap::lookup_until(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
					   std::function<void(Answer)> done) const
{
	using Op = rpc::PlacementRequest::Op;
	if (request.op == Op::create || request.op == Op::attributes) {
		// Writes erase, never insert: every fill begun before the answer is refused, one begun after reads past it.
		done = [view = view_, key = membership::ViewKey{request.path}, done = std::move(done)](Answer a) mutable {
			view->erase(key);
			done(std::move(a));
		};
	}
	asio::post(home_, [this, life = life_, request = std::move(request), until, backoff, done = std::move(done)]() mutable {
		const auto held = hold(*life);
		if (!held) {
			return;
		}
		if (quiesced_) {
			done(std::nullopt);   // the node stops: its root lookups answer unknown
			return;
		}
		// The caller is answered once: by the lookup's end, or by quiesce() while it is still in flight.
		const auto id = ++lookups_;
		inflight_.emplace(id, std::move(done));
		lookup_from(std::move(request), until, backoff, [this, id](Answer a) {
			auto it = inflight_.find(id);
			if (it == inflight_.end()) {
				return;   // answered unknown by the quiesce
			}
			auto caller = std::move(it->second);
			inflight_.erase(it);
			caller(std::move(a));
		});
	});
}


void
ShardMap::quiesce()
{
	quiesced_ = true;
	for (auto& lookup : std::exchange(inflight_, {})) {
		lookup.second(std::nullopt);
	}
}


void
ShardMap::lookup_from(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
					  std::function<void(Answer)> done) const
{
	if (quiesced_) {
		done(std::nullopt);   // a try after the quiesce asks nothing: its caller was answered there
		return;
	}
	if (leads()) {
		// The copy's leader lags the replica's role by up to a refresh: a refusal here is asked again as a failed ask
		// is, a write only when it was refused before it was proposed (unplaced).
		auto retry = request;
		answer(std::move(request), [this, life = life_, retry = std::move(retry), until, backoff, done = std::move(done)](Answer a, bool unplaced) mutable {
			const auto held = hold(*life);
			if (!held) {
				return;
			}
			if (traced(retry.op)) {
				trace::root_write("map node=", self_, " leader-branch op=", int(retry.op), " path=", retry.path, " answered=", bool(a),
					" unplaced=", unplaced, " retried=", !a && unplaced);
			}
			if (!a && (unplaced || again_after(retry.op, std::nullopt))) {
				again(std::move(retry), until, backoff, std::move(done));
				return;
			}
			done(std::move(a));
		});
		return;
	}
	if (!remote_.client) {
		done(std::nullopt);   // no transport: no root is asked from here
		return;
	}
	const NodeId to = remote_.leader ? remote_.leader() : 0;
	if (!to || to == self_) {
		again(std::move(request), until, backoff, std::move(done));   // an election: the next leader answers
		return;
	}
	ask(std::move(request), to, false, until, backoff, std::move(done));
}


void
ShardMap::again(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
				std::function<void(Answer)> done) const
{
	if (quiesced_ || rpc::Clock::now() + backoff >= until) {
		if (traced(request.op)) {
			trace::root_write("map node=", self_, " again gives up op=", int(request.op), " path=", request.path, " quiesced=", quiesced_,
				" left_ms=", std::chrono::duration_cast<std::chrono::milliseconds>(until - rpc::Clock::now()).count());
		}
		done(std::nullopt);
		return;
	}
	auto timer = std::make_shared<asio::steady_timer>(home_, backoff);
	timer->async_wait([this, life = life_, timer, request = std::move(request), until, backoff, done = std::move(done)](const std::error_code&) mutable {
		const auto held = hold(*life);
		if (!held) {
			return;
		}
		lookup_from(std::move(request), until, std::min(backoff * 2, std::chrono::milliseconds(1000)), std::move(done));
	});
}


void
ShardMap::ask(rpc::PlacementRequest request, NodeId to, bool redirected, rpc::Clock::time_point until,
			  std::chrono::milliseconds backoff, std::function<void(Answer)> done) const
{
	auto bytes = request.encode();
	asked_.fetch_add(1, std::memory_order_relaxed);
	const auto deadline = std::min(rpc::Clock::now() + ask_bound, until);
	const auto sent = rpc::Clock::now();
	remote_.client->unary(to, rpc::Method::placement, std::move(bytes), {}, deadline,
		[this, home = home_, life = life_, request = std::move(request), to, redirected, until, backoff, sent, done = std::move(done)](std::optional<rpc::Failure> failure, rpc::Reply reply) mutable {
			Answer a;
			if (!failure) {
				try {
					a = rpc::PlacementAnswer::decode(reply.envelope);
				} catch (const rpc::Malformed&) {
				}
			}
			asio::post(home, [this, life, request = std::move(request), to, redirected, until, backoff, sent, failure = std::move(failure), a = std::move(a), done = std::move(done)]() mutable {
				const auto held = hold(*life);
				if (!held) {
					return;
				}
				// One redirect, to the leader the asked node names (D8's bound on forwards).
				if (!quiesced_ && failure && failure->fault == rpc::Fault::status && failure->status == rpc::Status::not_leader &&
					!redirected && failure->leader && failure->leader != to && failure->leader != self_) {
					ask(std::move(request), failure->leader, true, until, backoff, std::move(done));
					return;
				}
				if (traced(request.op)) {
					trace::root_write("map node=", self_, " ask op=", int(request.op), " path=", request.path, " to=", to, " redirected=", redirected,
						" answered=", bool(a), " fault=", failure ? rpc::name(failure->fault) : std::string_view("none"),
						" status=", failure && failure->fault == rpc::Fault::status ? rpc::name(failure->status) : std::string_view("-"),
						" text=", failure ? failure->text : std::string(),
						" took_ms=", std::chrono::duration_cast<std::chrono::milliseconds>(rpc::Clock::now() - sent).count(),
						" retried=", !a && again_after(request.op, failure));
				}
				if (!a && again_after(request.op, failure)) {
					again(std::move(request), until, backoff, std::move(done));
					return;
				}
				done(std::move(a));
			});
		});
}


void
ShardMap::serve(rpc::Service& service)
{
	service.serve(rpc::Method::placement, [this, home = home_, life = life_](std::shared_ptr<rpc::ServerCall> call) {
		auto request = rpc::request<rpc::PlacementRequest>(*call);
		if (!request) {
			return;
		}
		asio::post(home, [this, life, call, request = std::move(*request)]() mutable {
			const auto held = hold(*life);
			if (!held) {
				return;   // its call ends with the transport
			}
			if (!leads()) {
				const NodeId hint = remote_.leader ? remote_.leader() : 0;
				call->post([call, hint] { call->fail(rpc::Status::not_leader, hint ? std::to_string(hint) : std::string()); });
				return;
			}
			answer(std::move(request), [this, life, call](Answer a, bool unplaced) {
				const auto held = hold(*life);
				if (!held) {
					return;
				}
				if (unplaced) {
					served_unplaced_.fetch_add(1, std::memory_order_relaxed);
					// Refused before it was proposed: this replica does not lead, whatever the copy says; the asker asks again.
					const NodeId hint = remote_.leader ? remote_.leader() : 0;
					call->post([call, hint = hint == self_ ? 0 : hint] { call->fail(rpc::Status::not_leader, hint ? std::to_string(hint) : std::string()); });
					return;
				}
				if (!a) {
					trace::root_write("map node=", self_, " serve unavailable (no answer)");
					call->post([call] { call->fail(rpc::Status::unavailable, "placement: the root did not answer"); });
					return;
				}
				call->post([call, bytes = a->encode()]() mutable { call->reply(std::move(bytes)); });
			});
		});
	});
}


namespace {

std::optional<sp::namespace_record>
decoded(const std::optional<rpc::PlacementAnswer>& a)
{
	if (!a || !a->record) {
		return std::nullopt;
	}
	try {
		return sp::decode_namespace(*a->record);
	} catch (const sp::corrupt_record&) {
		return std::nullopt;
	}
}

// A record op's answer as a root read: no answer, an answer with no root index, or corrupt bytes are unknown.
membership::RootRead
read_of(const std::optional<rpc::PlacementAnswer>& a)
{
	using Outcome = membership::RootRead::Outcome;
	if (!a || a->root_index == 0) {
		return {};
	}
	if (!a->record) {
		return {Outcome::absent, a->root_index, std::nullopt};
	}
	auto r = decoded(a);
	if (!r) {
		return {};
	}
	return {Outcome::present, a->root_index, std::move(r), a->version};
}

// Per shard of `record`, what `self` founds of it, and the shard's voters: group 0 where the record names it no voter.
std::vector<Founding>
foundings_of(const sp::namespace_record& record, NodeId self)
{
	std::vector<Founding> out;
	for (const auto& s : record.shards) {
		Founding f;
		for (const auto& m : s.members) {
			if (m.node == self && m.role == sp::role::voter) {
				f.group = s.group;
				f.incarnation = s.incarnation;
				f.member = self;
			}
			if (m.role == sp::role::voter) {
				f.voters.push_back(m.node);
			}
		}
		out.push_back(std::move(f));
	}
	return out;
}

}  // namespace


task::task<std::optional<sp::namespace_record>>
ShardMap::record(std::string index, WaitBound bound) const
{
	membership::ViewKey key{std::move(index)};
	auto held = view_->get_with_generation(key);
	if (held.value) {
		co_return (*held.value)->record;
	}
	const auto* self = this;
	co_return co_await task::await_asio<void(std::optional<sp::namespace_record>)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::record, key.path, 0, 0};
		self->lookup(std::move(request), bound, [self, key = std::move(key), at = held.generation, done = std::move(done)](Answer a) mutable {
			auto r = read_of(a);
			self->fill(key, r, at);
			done(std::move(r.record));
		});
	});
}


task::task<membership::RootRead>
ShardMap::stamped(std::string index, rpc::Clock::time_point deadline) const
{
	membership::ViewKey key{std::move(index)};
	auto held = view_->get_with_generation(key);
	if (held.value) {
		const auto& kept = **held.value;
		co_return membership::RootRead{membership::RootRead::Outcome::present, 0, kept.record, kept.version};
	}
	const auto* self = this;
	co_return co_await task::await_asio<void(membership::RootRead)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::record, key.path, 0, 0};
		self->lookup_until(std::move(request), deadline, std::chrono::milliseconds(100),
						   [self, key = std::move(key), at = held.generation, done = std::move(done)](Answer a) mutable {
							   auto r = read_of(a);
							   self->fill(key, r, at);
							   done(std::move(r));
						   });
	});
}


task::task<membership::AttributesAnswer>
ShardMap::replace_attributes(std::string index, sp::namespace_stamp read, std::string attributes, rpc::Clock::time_point deadline) const
{
	const auto* self = this;
	co_return co_await task::await_asio<void(membership::AttributesAnswer)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::attributes, std::move(index), 0, 0};
		request.version = read.version;
		request.group = read.group;
		request.attributes = std::move(attributes);
		self->lookup_until(std::move(request), deadline, std::chrono::milliseconds(100), [done = std::move(done)](Answer a) mutable {
			using Outcome = membership::AttributesAnswer::Outcome;
			membership::AttributesAnswer out;
			const auto current = read_of(a);
			if (current.outcome != membership::RootRead::Outcome::unknown) {
				out.outcome = a->conflict ? Outcome::conflict : Outcome::applied;
				out.current = current;
			}
			done(std::move(out));
		});
	});
}


task::task<membership::RootRead>
ShardMap::read(std::string index, WaitBound bound) const
{
	membership::ViewKey key{std::move(index)};
	const auto at = view_->generation();
	const auto* self = this;
	co_return co_await task::await_asio<void(membership::RootRead)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::record, key.path, 0, 0};
		self->lookup(std::move(request), bound, [self, key = std::move(key), at, done = std::move(done)](Answer a) mutable {
			auto r = read_of(a);
			self->fill(key, r, at);
			done(std::move(r));
		});
	});
}


task::task<std::optional<sp::namespace_record>>
ShardMap::create(std::string index, std::size_t shards, std::uint32_t rf, WaitBound bound) const
{
	const auto* self = this;
	co_return co_await task::await_asio<void(std::optional<sp::namespace_record>)>([&](auto done) {
		self->lookup({rpc::PlacementRequest::Op::create, std::move(index), shards, rf}, bound,
					 [done = std::move(done)](Answer a) mutable { done(decoded(a)); });
	});
}


task::task<std::optional<std::vector<std::string>>>
ShardMap::tombstones(NodeId node, WaitBound bound) const
{
	const auto* self = this;
	co_return co_await task::await_asio<void(std::optional<std::vector<std::string>>)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::tombstones, {}, 0, 0};
		request.node = node;
		self->lookup(std::move(request), bound, [done = std::move(done)](Answer a) mutable {
			std::optional<std::vector<std::string>> out;
			if (a) {
				out = std::move(a->paths);
			}
			done(std::move(out));
		});
	});
}


ShardMap::Answer
ShardMap::blocking(rpc::PlacementRequest request, rpc::Clock::time_point until) const
{
	auto answered = std::make_shared<std::promise<Answer>>();
	auto future = answered->get_future();
	lookup_until(std::move(request), until, std::chrono::milliseconds(100), [answered](Answer a) { answered->set_value(std::move(a)); });
	if (future.wait_until(until + late_answer) != std::future_status::ready) {
		return std::nullopt;
	}
	return future.get();
}


std::optional<std::vector<Founding>>
ShardMap::record_index(const std::string& index, const WaitBound& bound)
{
	const auto record = decoded(blocking({rpc::PlacementRequest::Op::create, index, 1, 1}, bound.deadline()));
	if (!record) {
		return std::nullopt;
	}
	return foundings_of(*record, self_);
}


RecordRead
ShardMap::read_index(const std::string& index, const WaitBound& bound)
{
	using Outcome = membership::RootRead::Outcome;
	const auto r = read_of(blocking({rpc::PlacementRequest::Op::record, index, 0, 0}, bound.deadline()));
	switch (r.outcome) {
		case Outcome::present:
			if (tombstoned(r.record->attributes)) {
				return {RecordRead::Outcome::deleted, r.index, {}};
			}
			return {RecordRead::Outcome::present, r.index, foundings_of(*r.record, self_)};
		case Outcome::absent:
			return {RecordRead::Outcome::absent, r.index, {}};
		case Outcome::unknown:
			break;
	}
	return {};
}


std::optional<std::vector<std::string>>
ShardMap::index_paths(const std::string& prefix, std::size_t limit, std::chrono::steady_clock::time_point deadline)
{
	auto a = blocking({rpc::PlacementRequest::Op::paths, prefix, 0, 0, limit}, deadline);
	if (!a) {
		return std::nullopt;
	}
	return std::move(a->paths);
}


task::task<IndexShards>
ShardMap::shards(std::string_view index, rpc::Clock::time_point deadline) const
{
	const auto of = [](const sp::namespace_record& r) {
		return tombstoned(r.attributes) ? IndexShards{IndexShards::Outcome::absent}
										: IndexShards{IndexShards::Outcome::present, replicas_of(r)};
	};
	membership::ViewKey key{std::string(index)};
	auto held = view_->get_with_generation(key);
	if (held.value) {
		co_return of((*held.value)->record);
	}
	const auto* self = this;
	co_return co_await task::await_asio<void(IndexShards)>([&](auto done) {
		rpc::PlacementRequest request{rpc::PlacementRequest::Op::record, key.path, 0, 0};
		self->lookup_until(std::move(request), deadline, std::chrono::milliseconds(100),
						   [self, of, key = std::move(key), at = held.generation, done = std::move(done)](Answer a) mutable {
							   const auto r = read_of(a);
							   self->fill(key, r, at);
							   using Outcome = membership::RootRead::Outcome;
							   if (r.outcome == Outcome::present) {
								   done(of(*r.record));
							   } else if (r.outcome == Outcome::absent) {
								   done(IndexShards{IndexShards::Outcome::absent});
							   } else {
								   done(IndexShards{});
							   }
						   });
	});
}


task::task<std::vector<std::string>>
ShardMap::indexes(std::string_view prefix, WaitBound bound) const
{
	co_return (co_await paths(std::string(prefix), 0, bound)).value_or(std::vector<std::string>{});
}


task::task<std::optional<std::vector<std::string>>>
ShardMap::paths(std::string prefix, std::size_t limit, WaitBound bound) const
{
	const auto* self = this;
	co_return co_await task::await_asio<void(std::optional<std::vector<std::string>>)>([&](auto done) {
		self->lookup({rpc::PlacementRequest::Op::paths, std::move(prefix), 0, 0, limit}, bound, [done = std::move(done)](Answer a) mutable {
			std::optional<std::vector<std::string>> out;
			if (a) {
				out = std::move(a->paths);
			}
			done(std::move(out));
		});
	});
}


void
ShardMap::place(std::string index, std::size_t shards, std::uint32_t rf, std::size_t nodes, ReplicaCalls* local,
				WaitBound bound, std::function<void(Placement)> done) const
{
	// One deadline for the whole placement, its retries included; a local found takes `bound` itself.
	const auto deadline = bound.deadline();
	asio::post(home_, [this, life = life_, index = std::move(index), shards, rf, nodes, local, bound, deadline, done = std::move(done)]() mutable {
		const auto held = hold(*life);
		if (!held) {
			return;
		}
		// placed_ is a follower's cache, kept by the root's changes; the leader hears none and reads its own records.
		if (!leads() && placed_.contains(index)) {
			done({Placement::Outcome::placed, {}});
			return;
		}
		// Step 1: the record, read first so an existing one answers itself whatever the settings.
		lookup_until({rpc::PlacementRequest::Op::record, index, 0, 0}, deadline, std::chrono::milliseconds(100),
			   [this, index, shards, rf, nodes, local, bound, deadline, done = std::move(done)](Answer a) mutable {
				   const auto read = read_of(a);
				   if (read.outcome == membership::RootRead::Outcome::present) {
					   if (tombstoned(read.record->attributes)) {
						   // A writer that skips the view's gate (a foreign schema's save, --restore) passes the tombstone here.
						   done({Placement::Outcome::deleted, "Index " + index + " is being deleted: its holders have not dropped their replicas yet"});
						   return;
					   }
					   if (owed_.contains(index)) {
						   found_all(std::move(index), *read.record, read.index, local, bound, deadline, std::move(done));
						   return;
					   }
					   // The record is the placement: placed_ caches it, and no write founds again (repair moves voters).
					   if (placed_.size() >= capacity_) {
						   placed_.clear();  // a miss reads the record again, one placement RPC
					   }
					   placed_.insert(index);
					   done({Placement::Outcome::placed, {}});
					   return;
				   }
				   if (read.outcome == membership::RootRead::Outcome::unknown) {
					   done({Placement::Outcome::unknown, "the root did not answer for index " + index});
					   return;
				   }
				   // Each shard's copies go on distinct nodes: more copies than nodes places one a node (v0.4.0's clamp).
				   if (rf > nodes) {
					   done = [clamped = "number_of_replicas: index " + index + " asks " + std::to_string(rf) + " copies; " +
										 std::to_string(nodes) + " placed, one on each of the cluster's nodes",
							   done = std::move(done)](Placement p) mutable {
						   p.clamped = std::move(clamped);
						   done(std::move(p));
					   };
					   rf = static_cast<std::uint32_t>(nodes);
				   }
				   lookup_until({rpc::PlacementRequest::Op::create, index, shards, rf}, deadline, std::chrono::milliseconds(100),
						  [this, index, local, bound, deadline, done = std::move(done)](Answer created) mutable {
							  if (!decoded(created)) {
								  done({Placement::Outcome::unknown, "the root did not record index " + index});
								  return;
							  }
							  // Read back for the root index a founder reads at or past (R1).
							  lookup_until({rpc::PlacementRequest::Op::record, index, 0, 0}, deadline, std::chrono::milliseconds(100),
									 [this, index, local, bound, deadline, done = std::move(done)](Answer a) mutable {
										 const auto read = read_of(a);
										 if (read.outcome != membership::RootRead::Outcome::present) {
											 done({Placement::Outcome::unknown, "the root did not answer for index " + index});
											 return;
										 }
										 found_all(std::move(index), *read.record, read.index, local, bound, deadline, std::move(done));
									 });
						  });
			   });
	});
}


void
ShardMap::found_all(std::string index, const sp::namespace_record& record, std::uint64_t root_index, ReplicaCalls* local,
					const WaitBound& bound, rpc::Clock::time_point deadline, std::function<void(Placement)> done) const
{
	struct Founds {
		std::string index;
		std::function<void(Placement)> done;
		std::vector<std::size_t> oks, voters;  // per shard
		std::size_t pending = 0;
		bool all = true;
		std::shared_ptr<bool> settled = std::make_shared<bool>(false);  // `done` ran
		bool quorum() const {
			for (std::size_t s = 0; s != oks.size(); ++s) {
				if (oks[s] * 2 <= voters[s]) {
					return false;
				}
			}
			return true;
		}
	};
	auto state = std::make_shared<Founds>();
	state->index = std::move(index);
	state->done = std::move(done);
	const auto n = record.shards.size();
	state->oks.assign(n, 0);
	state->voters.assign(n, 0);
	std::vector<std::tuple<std::size_t, NodeId, rpc::FoundRequest>> calls;
	for (std::size_t s = 0; s != n; ++s) {
		const auto& shard = record.shards[s];
		// A one-shard index is its plain path; shard s of more is `.__<s+1>`.
		auto path = n == 1 ? state->index : state->index + "/.__" + std::to_string(s + 1);
		for (const auto& m : shard.members) {
			if (m.role == sp::role::voter) {
				++state->voters[s];
				calls.emplace_back(s, m.node, rpc::FoundRequest{path, shard.group, shard.incarnation, root_index});
			}
		}
	}
	// Step 3: placed once every shard has a quorum of `ok`; the voters still owed are the next write's to call again.
	const auto settle = [state] {
		if (*state->settled) {
			return;
		}
		const bool quorum = state->quorum();
		if (!quorum && state->pending != 0) {
			return;
		}
		*state->settled = true;
		state->done(quorum ? Placement{Placement::Outcome::placed, {}}
						   : Placement{Placement::Outcome::unfounded, "index " + state->index + ": a shard's founders did not answer in time; the record stays and a retry founds the rest"});
	};
	const auto finish = [this, state, settle] {
		if (state->pending == 0) {
			if (state->all && state->quorum()) {
				owed_.erase(state->index);
				if (placed_.size() >= capacity_) {
					placed_.clear();  // a miss reads the record again, one placement RPC
				}
				placed_.insert(state->index);
			} else {
				owed_.insert(state->index);  // its next write here founds the voters still missing
			}
		}
		settle();
	};
	state->pending = calls.size();
	if (calls.empty()) {
		finish();
		return;
	}
	const std::function<void(std::size_t, bool)> answered = [state, finish](std::size_t s, bool ok) {
		if (ok) {
			++state->oks[s];
		} else {
			state->all = false;
		}
		--state->pending;
		finish();
	};
	auto locals = std::make_shared<std::vector<std::pair<std::size_t, rpc::FoundRequest>>>();
	for (auto& [s, node, request] : calls) {
		if (node == self_) {
			locals->emplace_back(s, std::move(request));
			continue;
		}
		found_at(node, std::move(request), local, bound, deadline, state->settled, std::chrono::milliseconds(100),
				 [answered, s = s](bool ok) { answered(s, ok); });
	}
	found_here(std::move(locals), 0, local, bound, deadline, state->settled, answered);
}


void
ShardMap::found_here(std::shared_ptr<std::vector<std::pair<std::size_t, rpc::FoundRequest>>> calls, std::size_t i,
					 ReplicaCalls* local, const WaitBound& bound, rpc::Clock::time_point deadline, std::shared_ptr<const bool> settled,
					 std::function<void(std::size_t, bool)> answered) const
{
	if (i == calls->size()) {
		return;
	}
	auto [s, request] = (*calls)[i];
	found_at(self_, std::move(request), local, bound, deadline, settled, std::chrono::milliseconds(100),
			 [this, calls, i, local, bound, deadline, settled, answered, s = s](bool ok) {
				 answered(s, ok);
				 found_here(calls, i + 1, local, bound, deadline, settled, answered);
			 });
}


void
ShardMap::found_at(NodeId node, rpc::FoundRequest request, ReplicaCalls* local, const WaitBound& bound, rpc::Clock::time_point deadline,
				   std::shared_ptr<const bool> settled, std::chrono::milliseconds backoff, std::function<void(bool)> answered) const
{
	// Every answer comes back to the home loop: ok ends it; anything else waits `backoff` and calls again, until the
	// deadline or until the write settled.
	++founds_;
	auto heard = [this, home = home_, life = life_, node, request, local, bound, deadline, settled, backoff, answered](std::optional<rpc::ReplicaAnswer::Outcome> outcome) {
		asio::post(home, [this, life, node, request, local, bound, deadline, settled, backoff, answered, outcome]() mutable {
			const auto held = hold(*life);
			if (!held) {
				return;
			}
			if (outcome == rpc::ReplicaAnswer::Outcome::ok) {
				answered(true);
				return;
			}
			if (*settled || rpc::Clock::now() + backoff >= deadline) {
				answered(false);
				return;
			}
			auto timer = std::make_shared<asio::steady_timer>(home_, backoff);
			timer->async_wait([this, life, timer, node, request = std::move(request), local, bound, deadline, settled, backoff, answered = std::move(answered)](const std::error_code&) mutable {
				const auto held = hold(*life);
				if (!held) {
					return;
				}
				if (*settled) {
					answered(false);
					return;
				}
				found_at(node, std::move(request), local, bound, deadline, settled, std::min(backoff * 2, std::chrono::milliseconds(1000)), std::move(answered));
			});
		});
	};
	if (node == self_) {
		if (local == nullptr) {
			heard(std::nullopt);
			return;
		}
		local->found(std::move(request), bound, [heard = std::move(heard)](ReplicaResult r) { heard(r.outcome); });
		return;
	}
	if (remote_.client == nullptr) {
		heard(std::nullopt);
		return;
	}
	remote_.client->unary(node, rpc::Method::found, request.encode(), {}, deadline,
						  [heard = std::move(heard)](std::optional<rpc::Failure> failure, rpc::Reply reply) {
							  std::optional<rpc::ReplicaAnswer::Outcome> outcome;
							  if (!failure) {
								  try {
									  outcome = rpc::ReplicaAnswer::decode(reply.envelope).outcome;
								  } catch (const rpc::Malformed&) {
								  }
							  }
							  heard(outcome);
						  });
}

}  // namespace cluster
