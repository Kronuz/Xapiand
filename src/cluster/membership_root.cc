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

#include "cluster/membership_root.h"

#include <algorithm>  // for std::max
#include <future>     // for std::promise
#include <random>     // for std::random_device
#include <type_traits>  // for std::is_void_v
#include <utility>    // for std::move

#include <asio/post.hpp>

#include "completion/posix.h"         // for kronuz::journal::PosixIO
#include "completion/seam.h"          // for kronuz::journal::InlineCompletion
#include "journal/host.h"             // for kronuz::journal::Host
#include "strata/group/group.hh"      // for strata::group::group, strata::group::loop
#include "strata/group/submit.hh"     // for strata::group::writer
#include "strata/placement/root.hh"   // for strata::placement::root, view
#include "task.hh"                    // for task::blocking_scheduler

namespace cluster::membership {

namespace cs = kronuz::consensus;
namespace jn = kronuz::journal;
namespace sg = strata::group;
namespace sp = strata::placement;

namespace {

constexpr cs::GroupId root_group = 1;

// A task scheduler driven by a thread of its own until end().
struct Driven {
	task::blocking_scheduler scheduler;
	std::atomic<bool> quit{false};
	std::thread thread;
	void begin() {
		thread = std::thread([this] { scheduler.drive([this] { return quit.load(); }, [] { return true; }); });
	}
	void wake() { scheduler.post_call([](void*) {}, nullptr); }
	void end() {
		quit.store(true);
		wake();
		if (thread.joinable()) {
			thread.join();
		}
	}
	task::scheduler_ref ref() { return task::scheduler_ref::of(scheduler); }
};

// Runs `work` on `on` and blocks the calling thread until it ends, rethrowing its error.
template <class T> T blocking(task::scheduler_ref on, task::task<T> work) {
	std::promise<T> p;
	auto f = p.get_future();
	if constexpr (std::is_void_v<T>) {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e) { e ? p.set_exception(e) : p.set_value(); });
	} else {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e, std::optional<T> v) {
			e ? p.set_exception(e) : p.set_value(std::move(*v));
		});
	}
	return f.get();
}

std::string bytes(const Fingerprint& f) { return std::string(reinterpret_cast<const char*>(f.data()), f.size()); }

RootSnapshot collect(const sp::view& v) {
	RootSnapshot s;
	if (const auto d = v.directory()) {
		s.version = d->version;
	}
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto n = sp::decode_node(value);
		if (n.state == sp::node_state::retired) {
			return;
		}
		s.members.push_back({*sp::node_of(key), n.addresses.empty() ? std::string() : n.addresses[0], n.pin});
	});
	return s;
}

// The command recording `node` (M1's Node record): a new id at its own number, the directory's
// counter moved past it; a known one updated in place. A retired node is refused, an unchanged one
// skipped.
sg::prepared prepare(const sp::view& v, NodeId node, const Root::Record& r) {
	sp::node_record n;
	n.name = r.name;
	n.addresses = {r.peer, r.http};
	n.pin = bytes(r.pin);
	const auto refuse = [](strata::verdict::outcome why) {
		strata::verdict verdict;
		verdict.result = why;
		return sg::prepared{{}, false, verdict};
	};
	if (const auto cur = v.node(node)) {
		if (cur->record.state == sp::node_state::retired) {
			return refuse(strata::verdict::version_conflict);
		}
		n.state = cur->record.state;
		n.attributes = cur->record.attributes;
		n.directory_version = cur->record.directory_version;
		if (n == cur->record) {
			return refuse(strata::verdict::skipped);
		}
		return sp::update_node(v, node, std::move(n));
	}
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	dr.next_node = std::max<sp::node_id>(dr.next_node, node + 1);
	n.directory_version = (d ? d->version : 0) + 1;
	sp::command c;
	c.writes.push_back({sp::write::put, sp::directory_key(), d ? d->version : 0, sp::encode(dr)});
	c.writes.push_back({sp::write::put, sp::node_key(node), 0, sp::encode(n)});
	c.writes.push_back({sp::write::put, sp::load_key(node), 0, sp::encode(sp::load_record{})});
	return {sp::encode(c), true, std::nullopt};
}

}  // namespace

struct RootRecords::Group {
	using group_type = sg::group<sp::root>;
	using index_type = group_type::index_type;

	Driven loop_thread, chore;
	jn::InlineCompletion io;
	std::unique_ptr<jn::Host> host;
	std::unique_ptr<sg::loop> loop;
	strata::byte_budget storage{std::uint64_t(1) << 30};
	std::unique_ptr<jn::IO> directory;
	std::optional<index_type> index;
	sp::root app;
	std::unique_ptr<group_type> group;
	std::unique_ptr<sg::writer<group_type>> writer;
	task::cancel_source stop;
	std::atomic<bool> turns_done{false}, driver_done{false}, closed{false};
	std::atomic<int> inflight{0};
	NodeId self;

	Group(const std::filesystem::path& root, NodeId self_, cs::Identity cluster) : self(self_) {
		std::filesystem::create_directories(root / "journal");
		std::filesystem::create_directories(root / "records");
		host = std::make_unique<jn::Host>(std::make_shared<jn::PosixIO>((root / "journal").string(), jn::PosixIOOptions{jn::FlushMode::full}),
										  jn::Identity{'X', 'R'}, jn::HostOptions{1, jn::TurnLogOptions{}});
		loop = std::make_unique<sg::loop>(loop_thread.ref(), jn::completion_ref::of(io), *host, 0, std::random_device{}());
		task::spawn(loop_thread.ref(), host->driver(0).run(jn::completion_ref::of(io), stop.token()), [this](std::exception_ptr) { turns_done.store(true); });
		task::spawn(loop_thread.ref(), loop->run(stop.token()), [this](std::exception_ptr) { driver_done.store(true); });
		loop_thread.begin();
		chore.begin();
		group_type::config c;
		c.id = root_group;
		c.options.configuration.local = self;
		c.options.configuration.voters = {self};
		c.options.configuration.cluster = cluster;
		c.options.configuration.configuration[0] = 'R';
		c.options.admission = jn::AdmissionLimits{{1ull << 30, 1u << 20}, {1u << 20, 16}, {96ull << 20, 64}, 64, 3};
		c.options.limits.command_bytes = 64 * 1024;
		c.options.limits.rpc_bytes = 128 * 1024;
		c.options.limits.log_bytes = 16u << 20;
		c.options.limits.log_entries = 4096;
		c.options.timing = cs::Timing{20, 40, 100, 200, 60000};
		c.identity = jn::Identity{'X', 'R', 'O', 'O', 'T'};
		directory = std::make_unique<jn::PosixIO>((root / "records").string(), jn::PosixIOOptions{jn::FlushMode::full});
		index_type::options o;
		o.keyed = true;
		o.storage = &storage;
		index.emplace(group_type::open_index(*directory, o, c.identity));
		group = std::make_unique<group_type>(*loop, std::move(c), *directory, *index, app, chore.ref());
		writer = std::make_unique<sg::writer<group_type>>(*group);
	}

	~Group() {
		stop.request(task::cancel_reason::shutdown);
		loop_thread.wake();
		while (!(turns_done.load() && driver_done.load())) {
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		chore.end();
		loop_thread.end();
		writer.reset();
		group.reset();
		index.reset();
		directory.reset();
		loop.reset();
		host.reset();
	}

	// The leader the root's Driver knows, and at the leader its records once applied.
	task::task<RootSnapshot> read() {
		co_await task::schedule_on{loop->scheduler()};
		RootSnapshot s;
		const auto state = loop->driver().state(root_group);
		if (!state) {
			co_return s;
		}
		s.leader = state->role == cs::Role::Leader ? self : state->leader;
		if (s.leader != self) {
			co_return s;
		}
		try {
			auto records = co_await group->read_applied([](index_type& ix) { return collect(sp::view(ix)); });
			records.leader = s.leader;
			s = std::move(records);
		} catch (const std::exception&) {
			s.leader = 0;  // not ready to answer from its records yet
		}
		co_return s;
	}

	// Records `node` at this leader: the directory's version once applied, or nullopt.
	task::task<std::optional<std::uint64_t>> record(NodeId node, Root::Record r) {
		co_await task::schedule_on{loop->scheduler()};
		for (int attempt = 0;; ++attempt) {
			try {
				const auto sub = co_await writer->submit(
					[&](index_type& ix, const std::vector<std::string>& pending) { return prepare(sp::view(ix, pending), node, r); },
					[](unsigned placements) -> task::task<sg::submitted> {
						co_return sg::submitted{sg::next_step::unavailable, std::nullopt, std::nullopt, placements, false};
					});
				const bool skipped = sub.refused && sub.refused->result == strata::verdict::skipped;
				const bool applied = sub.reply && sub.reply->applied && sub.reply->applied->result == strata::verdict::accepted;
				if (!skipped && !applied) {
					co_return std::nullopt;
				}
				break;
			} catch (const cs::rejected& e) {
				if (e.reason != cs::RejectReason::LogFull || attempt != 0) {
					co_return std::nullopt;
				}
			}
			co_await group->checkpoint();  // the log is full: a checkpoint cuts it
		}
		co_return (co_await read()).version;
	}
};

RootRecords::RootRecords(std::filesystem::path directory, NodeId self, cs::Identity cluster, asio::any_io_executor home,
						 std::chrono::milliseconds refresh)
	: group_(std::make_unique<Group>(directory, self, cluster)), self_(self), home_(std::move(home)), every_(refresh),
	  timer_(home_) {}

RootRecords::~RootRecords() {
	try {
		close();
	} catch (const std::exception&) {
	}
}

void RootRecords::open() {
	blocking(group_->loop->scheduler(), group_->group->open());
	// The lone voter elects itself within its election timeout; its records answer from then.
	for (int i = 0; i != 200; ++i) {
		auto s = blocking(group_->loop->scheduler(), group_->read());
		if (s.leader) {
			snapshot_ = std::move(s);  // before start(): the home loop runs no membership step yet
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
}

void RootRecords::start() {
	asio::post(home_, [this, alive = alive_] {
		if (*alive) {
			arm();
		}
	});
}

void RootRecords::arm() {
	timer_.expires_after(every_);
	timer_.async_wait([this, alive = alive_](asio::error_code e) {
		if (!e && *alive) {
			refresh();
			arm();
		}
	});
}

void RootRecords::take(RootSnapshot s) {
	// Records only from this leader's reads, never older than the copy.
	if (s.leader == self_ && s.version >= snapshot_.version) {
		snapshot_ = std::move(s);
	} else {
		snapshot_.leader = s.leader;
	}
}

void RootRecords::refresh() {
	if (refreshing_ || group_->closed.load()) {
		return;
	}
	refreshing_ = true;
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), g->read(), [this, g, alive = alive_](std::exception_ptr, std::optional<RootSnapshot> s) {
		asio::post(home_, [this, alive, s = std::move(s)]() mutable {
			if (!*alive) {
				return;
			}
			refreshing_ = false;
			if (s) {
				take(std::move(*s));
			}
		});
		--g->inflight;
	});
}

void RootRecords::record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) {
	if (group_->closed.load()) {
		asio::post(home_, [done = std::move(done)] { done(std::nullopt); });
		return;
	}
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), g->record(node, std::move(r)),
				[this, g, alive = alive_, done = std::move(done)](std::exception_ptr e, std::optional<std::optional<std::uint64_t>> v) {
					std::optional<std::uint64_t> version = e || !v ? std::nullopt : *v;
					asio::post(home_, [this, alive, version, done = std::move(done)] {
						if (!*alive) {
							return;
						}
						if (version) {
							refresh();
						}
						done(version);
					});
					--g->inflight;
				});
}

void RootRecords::close() {
	if (!group_ || group_->closed.exchange(true)) {
		return;
	}
	*alive_ = false;
	try {
		blocking(group_->loop->scheduler(), group_->group->close());
	} catch (const std::exception&) {
	}
	while (group_->inflight.load()) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	group_->index->close();
	group_.reset();
}

} // namespace cluster::membership
