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

#include "cluster/groups.h"

#include <algorithm>  // for std::max
#include <charconv>   // for std::from_chars
#include <chrono>     // for std::chrono::steady_clock
#include <cstdlib>    // for std::getenv, std::strtoull
#include <exception>  // for std::exception_ptr
#include <format>     // for std::format
#include <future>     // for std::promise
#include <random>     // for std::random_device
#include <stdexcept>  // for std::logic_error
#include <unordered_map>  // for std::unordered_map

#include <asio/dispatch.hpp>
#include <asio/executor_work_guard.hpp>
#include <asio/post.hpp>
#include <asio/steady_timer.hpp>

#include "cluster/stored_groups.h"        // for cluster::StoredGroups
#include "completion/asio_completion.h"   // for kronuz::journal::AsioCompletionDriver
#include "completion/native_completion.h" // for kronuz::journal::NativeCompletionQueue
#include "completion/posix.h"             // for kronuz::journal::PosixIO
#include "engine/sync.h"                  // for engine::BlockingAllowed
#include "journal/host.h"                 // for kronuz::journal::Host
#include "strata/group/group.hh"          // for strata::group::loop
#include "thread.hh"                      // for set_thread_name

namespace cluster {

namespace cs = kronuz::consensus;
namespace ct = kronuz::consensus::transport;
namespace jn = kronuz::journal;
namespace sg = strata::group;

using Completion = jn::AsioCompletionDriver<jn::NativeCompletionQueue>;

namespace {

// Test builds' switch (XAPIAND_CLUSTER_TEST_SWITCHES; tests/test_replica_prefix.py): XAPIAND_INSTALL_FETCH_DELAY_MS
// holds every install fetch until the process has run that long, so a restarted replica awaits its install as long
// as the test asks. Release builds read none.
const auto install_fetch_hold = []() -> std::optional<std::chrono::steady_clock::time_point> {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (const char* text = std::getenv("XAPIAND_INSTALL_FETCH_DELAY_MS"); text != nullptr) {
		if (const auto ms = std::chrono::milliseconds(std::strtoull(text, nullptr, 10)); ms.count() > 0) {
			return std::chrono::steady_clock::now() + ms;
		}
	}
#endif
	return std::nullopt;
}();

}  // namespace

struct Groups::Loop {
	asio::io_context io;
	task::asio_scheduler scheduler{io.get_executor()};
	asio::executor_work_guard<asio::io_context::executor_type> work = asio::make_work_guard(io);
	std::thread thread;
	std::uint32_t index = 0;
	kronuz::consensus::transport::HostTransport* transport = nullptr;  // the bound one, on the loop
	std::shared_ptr<Completion> io_driver;
	std::unique_ptr<sg::loop> strata;
	task::cancel_source stop;
	std::atomic<bool> turns_done{false}, driver_done{false};
	std::map<GroupId, Hosted> hosted;  // the loop's own: the open groups
	StoredGroups stored;               // every stored group, open or closed, by its incarnation here (D6)
	// Senders the membership does not name yet (a joiner's leader), by the frames they sent.
	std::map<std::pair<GroupId, NodeId>, NodeId> heard;
	// Gated groups' senders let through (gate, pass); a group absent here takes every sender.
	std::map<GroupId, std::set<NodeId>> gates;
};

// A task scheduler driven by a thread of its own, named `name`, until it goes. It is a device lane, as the work
// pool's workers are: strata applies, syncs, checkpoints and installs its groups' indexes there, and an install's
// abandon_merges waits there for the merges in flight (WorkGroup::wait), so its waits are no engine violation.
struct Groups::Chore {
	task::blocking_scheduler scheduler;
	std::atomic<bool> quit{false};
	std::thread thread;
	// Returns once the thread drives: until then the scheduler's runs_here() names the constructing
	// thread, whose next blocking open of a group on this chore would refuse as waiting on itself.
	explicit Chore(std::string name)
		: thread([this, name = std::move(name)] {
			  set_thread_name(name);
			  const engine::BlockingAllowed lane("a group's chore is a device lane");
			  scheduler.drive([this] { return quit.load(); }, [] { return true; });
		  }) {
		std::promise<void> driving;
		auto driven = driving.get_future();
		scheduler.post_call([](void* p) { static_cast<std::promise<void>*>(p)->set_value(); }, &driving);
		driven.get();
	}
	~Chore() {
		quit.store(true);
		scheduler.post_call([](void*) {}, nullptr);
		thread.join();
	}
};

namespace {

// Runs `f` on `scheduler`'s loop and waits for it.
template <class F> void on_loop(task::asio_scheduler& scheduler, F f) {
	std::promise<void> p;
	auto done = p.get_future();
	asio::post(scheduler.executor(), [&] {
		f();
		p.set_value();
	});
	done.get();
}

// A fetch name carries its group: `<group>:<name below the group's routing>`.
std::string fetch_name(cs::GroupId group, std::string_view name) {
	return std::to_string(group) + ":" + std::string(name);
}

}  // namespace

Groups::Groups(std::filesystem::path journal, std::uint32_t loops, jn::PosixIOOptions io, std::uint32_t chores)
	: journal_(std::move(journal)), io_options_(io), shard_chores_(std::max<std::uint32_t>(1, chores)) {
	for (std::uint32_t k = 0; k != std::max<std::uint32_t>(1, loops); ++k) {
		auto l = std::make_unique<Loop>();
		l->index = k;
		l->thread = std::thread([l = l.get()] {
			set_thread_name(l->index == 0 ? std::string("JL") : "JL" + std::to_string(l->index));
			l->io.run();
		});
		loops_.push_back(std::move(l));
	}
	auto b = std::make_unique<Loop>();
	b->index = std::uint32_t(loops_.size());
	b->thread = std::thread([b = b.get()] {
		set_thread_name("JB");
		b->io.run();
	});
	bulk_.push_back(std::move(b));
}

// The host's open recovers its turn logs and preallocates their segments (64 MiB of zeros each,
// flushed: seconds on a loaded disk). It runs once this boot is a member (open()), or at the first
// hosted group: an admission never waits on it, and a refused copy opens nothing (M7).
void Groups::open_locked() {
	if (host_) {
		return;
	}
	if (journal_.empty()) {
		throw std::logic_error("cluster groups: this node has no journal to host a group in");
	}
	if (stopped_) {
		throw std::logic_error("cluster groups: stopped");
	}
	std::filesystem::create_directories(journal_);
	auto io = journal_io_ ? journal_io_ : std::make_shared<jn::PosixIO>(journal_.string(), io_options_);
	host_ = std::make_unique<jn::Host>(std::move(io), jn::Identity{'X', 'J'},
									   jn::HostOptions{std::uint32_t(loops_.size()), jn::TurnLogOptions{}});
	chore_ = std::make_unique<Chore>("JC00");
	for (std::uint32_t i = 0; i != shard_chores_; ++i) {
		chores_.push_back(std::make_unique<Chore>(std::format("JC{:02}", i + 1)));
	}
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [this, l] {
			l->io_driver = std::make_shared<Completion>(l->scheduler, std::make_shared<jn::NativeCompletionQueue>());
			l->strata = std::make_unique<sg::loop>(task::scheduler_ref::of(l->scheduler), jn::completion_ref::of(*l->io_driver), *host_, l->index,
												   std::random_device{}());
			wire(*l);  // its sends go through whichever transport is bound when they run
			const auto at = task::scheduler_ref::of(l->scheduler);
			task::spawn(at, host_->driver(l->index).run(jn::completion_ref::of(*l->io_driver), l->stop.token()),
						[l](std::exception_ptr) { l->turns_done.store(true); });
			task::spawn(at, l->strata->run(l->stop.token()), [l](std::exception_ptr) { l->driver_done.store(true); });
		});
	}
}

void Groups::open() {
	std::lock_guard hold(open_mutex_);
	if (hosting() && !stopped_) {
		open_locked();
	}
}

bool Groups::opened() const {
	std::lock_guard hold(open_mutex_);
	return host_ != nullptr;
}

asio::io_context& Groups::io(std::uint32_t loop) {
	return loop < loops_.size() ? loops_[loop]->io : bulk_.at(loop - loops_.size())->io;
}

task::asio_scheduler& Groups::scheduler(std::uint32_t loop) {
	return loop < loops_.size() ? loops_[loop]->scheduler : bulk_.at(loop - loops_.size())->scheduler;
}

bool Groups::holds(GroupId group) {
	std::lock_guard hold(open_mutex_);
	if (!host_) {
		if (!hosting() || stopped_) {
			return false;
		}
		open_locked();  // only the open host's table answers: a closed one would deny every group
	}
	bool held = false;
	on_loop(loops_[index_of(group)]->scheduler, [&] { held = host_->status(group) != jn::GroupStatus::none; });
	return held;
}

Groups::~Groups() {
	stop(false);
}

std::uint32_t Groups::index_of(GroupId group) const {
	return jn::host_detail::loop(jn::host_detail::slot(group), std::uint32_t(loops_.size()));
}

task::cancel_token Groups::stopping(GroupId group) const {
	return loops_.at(index_of(group))->stop.token();
}

sg::loop& Groups::loop_of(GroupId group) {
	std::lock_guard hold(open_mutex_);
	open_locked();
	return *loops_[index_of(group)]->strata;
}

task::scheduler_ref Groups::chore() {
	std::lock_guard hold(open_mutex_);
	open_locked();
	return task::scheduler_ref::of(chore_->scheduler);
}

task::scheduler_ref Groups::chore(GroupId group) {
	std::lock_guard hold(open_mutex_);
	open_locked();
	return task::scheduler_ref::of(chores_[group % chores_.size()]->scheduler);
}

ct::GroupOpen Groups::shard_open(const cs::Identity& cluster, GroupId group) {
	ct::GroupOpen o;
	o.cluster = cluster;
	o.group[0] = 'G';
	for (int i = 0; i != 8; ++i) {
		o.group[std::size_t(1 + i)] = static_cast<char>((group >> (8 * (7 - i))) & 0xff);
	}
	o.epoch.fill('E');
	return o;
}

Groups::NodeId Groups::node_of(Loop& l, GroupId group, NodeId incarnation) const {
	if (!l.io.get_executor().running_in_this_thread()) {
		throw std::logic_error("cluster groups: a group's membership read off its loop");
	}
	if (const auto s = l.strata->driver().state(group)) {
		for (const auto& m : s->membership.members) {
			if (m.incarnation == incarnation) {
				return m.node;
			}
		}
	}
	const auto it = l.heard.find({group, incarnation});
	return it == l.heard.end() ? 0 : it->second;
}

void Groups::options(ct::HostTransportOptions& t) {
	t.open_of = [this](GroupId group) {
		auto& l = *loops_[index_of(group)];
		if (const auto it = l.hosted.find(group); it != l.hosted.end()) {
			return it->second.open;
		}
		return l.stored.contains(group) ? shard_open(cluster_, group) : ct::GroupOpen{};
	};
	// The member a group's membership names; one it names none for is Core's to judge.
	t.member_of = [this](GroupId group, NodeId incarnation) -> std::optional<cs::Member> {
		auto& l = *loops_[index_of(group)];
		if (!l.strata) {
			return std::nullopt;
		}
		if (const auto s = l.strata->driver().state(group)) {
			for (const auto& m : s->membership.members) {
				if (m.incarnation == incarnation) {
					return m;
				}
			}
		}
		return std::nullopt;
	};
	t.rpc.reader = [this](std::string_view name) -> std::optional<ct::FetchFile> {
		const auto colon = name.find(':');
		GroupId group = 0;
		if (colon == std::string_view::npos || std::from_chars(name.data(), name.data() + colon, group).ptr != name.data() + colon) {
			return std::nullopt;
		}
		// Held through the read, so forget() (after the group's close) waits for it before the serve goes; a read
		// during the close is answered by strata's serve, which answers nothing once closed.
		std::lock_guard hold(serves_mutex_);
		const auto it = serves_.find(group);
		auto bytes = it == serves_.end() ? std::nullopt : it->second(name.substr(colon + 1));
		return bytes ? std::optional(ct::in_memory(std::move(*bytes))) : std::nullopt;
	};
}

void Groups::wire(Loop& lr) {
	auto* l = &lr;
	l->strata->send = [this, l](GroupId group, cs::Send s) {
		const auto it = l->hosted.find(group);
		if (!l->transport || it == l->hosted.end()) {
			return;
		}
		if (const auto node = node_of(*l, group, s.peer)) {
			ct::send_message(*l->transport, l->index, group, it->second.incarnation, node, s);
		}
	};
	l->strata->send_transfer = [this, l](GroupId group, cs::SendTransfer s) {
		const auto it = l->hosted.find(group);
		if (!l->transport || it == l->hosted.end()) {
			return;
		}
		if (const auto node = node_of(*l, group, s.peer)) {
			++sent_;
			ct::send_transfer(*l->transport, l->index, group, it->second.incarnation, node, s.peer, s.frame);
		}
	};
	// strata fetches from the loop (the pin) or the chore (the stage): the peer's node is read on the
	// group's loop, the lane's fetch runs on the peer node's bulk loop; strata's `done` takes any thread.
	l->strata->fetch = [this, l](GroupId group, NodeId peer, std::string name, sg::fetch_done done) {
		asio::dispatch(l->io, [this, l, group, peer, name = std::move(name), done = std::move(done)]() mutable {
			const auto node = l->transport ? node_of(*l, group, peer) : 0;
			if (!node) {
				done(std::make_error_code(std::errc::not_connected), std::nullopt);
				return;
			}
			auto* to = bulk_.at(l->transport->bulk_loop_of_node(node) - loops_.size()).get();
			auto fetch = [to, node, name = fetch_name(group, name), done = std::move(done)]() mutable {
				if (!to->transport) {
					done(std::make_error_code(std::errc::not_connected), std::nullopt);
					return;
				}
				to->transport->fetch(node, std::move(name), std::move(done));
			};
			if (install_fetch_hold && std::chrono::steady_clock::now() < *install_fetch_hold) {
				auto timer = std::make_shared<asio::steady_timer>(to->io, *install_fetch_hold);
				timer->async_wait([timer, fetch = std::move(fetch)](const std::error_code&) mutable { fetch(); });
				return;
			}
			asio::post(to->io, std::move(fetch));
		});
	};
}

void Groups::bind(ct::HostTransport& t, const cs::Identity& cluster) {
	std::lock_guard hold(open_mutex_);
	cluster_ = cluster;
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [this, l, &t] {
			l->transport = &t;
			// Every loop's: a group is hosted only once the host opened.
			t.on_deliver(l->index, [this, l](const ct::Received& r) {
				const auto group = r.route.group;
				if (!l->hosted.count(group)) {
					if (!l->stored.contains(group)) {
						unhosted_ += ct::is_transfer(r);
						return false;
					}
					// Stored and closed (D6): it reopens, and Raft sends the frame again.
					++woken_;
					if (wake_) {
						wake_(group);
					}
					return true;
				}
				if (const auto g = l->gates.find(group); g != l->gates.end() && !g->second.count(r.node)) {
					gated_ += ct::is_transfer(r);
					return true;  // dropped: its sender is not let through yet
				}
				l->heard[{group, r.route.source}] = r.node;
				if (ct::is_transfer(r)) {
					++taken_;
					l->strata->driver().transfer(group, r.route.source, r.payload);
				} else if (auto m = ct::receive_message(r)) {
					l->strata->driver().receive(group, std::move(*m));
				}
				return true;
			});
			// The node-pair detector (quiescence.md): a follower at rest under a leader on a gone node elects, and the
			// router stops picking that node (loop 0's report, once per node).
			t.on_node_gone(l->index, [this, l](NodeId node) {
				if (l->strata) {
					l->strata->driver().leader_gone(node);
				}
				if (l->index == 0 && gone_) {
					gone_(node);
				}
			});
			l->stored.each([&t](GroupId group, NodeId incarnation) {
				t.store(group, incarnation);  // the groups stored through the last transport, open or closed
			});
		});
	}
	for (auto& bp : bulk_) {
		auto* b = bp.get();
		on_loop(b->scheduler, [b, &t] { b->transport = &t; });  // its fetches
	}
}

void Groups::unbind() {
	std::lock_guard hold(open_mutex_);
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [l] {
			l->transport = nullptr;
			l->heard.clear();
			l->gates.clear();
		});
	}
	for (auto& bp : bulk_) {
		auto* b = bp.get();
		on_loop(b->scheduler, [b] { b->transport = nullptr; });
	}
}

std::size_t Groups::stop() {
	return stop(true);
}

std::size_t Groups::stop(bool rethrow) {
	std::lock_guard hold(open_mutex_);
	if (stopped_) {
		return 0;
	}
	stopped_ = true;
	std::size_t committed = 0;
	std::exception_ptr failed;
	if (host_) {
		for (auto& lp : loops_) {
			auto* l = lp.get();
			on_loop(l->scheduler, [l] { l->stop.request(task::cancel_reason::shutdown); });
		}
		for (auto& l : loops_) {
			for (int i = 0; !(l->turns_done.load() && l->driver_done.load()); ++i) {
				if (i > 10000) {
					throw std::runtime_error("cluster groups: a loop's Driver did not stop");
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}
		// No loop runs its turns: this thread owns every loop's table, as commit_closes requires.
		for (std::uint32_t at = 0; at < loops_.size(); ++at) {
			host_->adopt_loop(at);
		}
		try {
			committed = host_->commit_closes();
		} catch (...) {
			failed = std::current_exception();
		}
		// The completion drivers' descriptors and timers are their loops'.
		for (auto& lp : loops_) {
			auto* l = lp.get();
			on_loop(l->scheduler, [l] {
				l->strata.reset();
				l->io_driver.reset();
			});
		}
		chore_.reset();
		chores_.clear();
		host_.reset();
	}
	for (auto* set : {&loops_, &bulk_}) {
		for (auto& l : *set) {
			l->work.reset();
			l->io.stop();
			if (l->thread.joinable()) {
				l->thread.join();
			}
		}
	}
	if (failed && rethrow) {
		std::rethrow_exception(failed);
	}
	return committed;
}

void Groups::store(GroupId group, NodeId incarnation, ct::GroupOpen open, Serve serve) {
	auto& l = *loops_[index_of(group)];
	l.hosted[group] = {incarnation, open};
	l.stored.set(group, incarnation);
	{
		std::lock_guard hold(serves_mutex_);
		serves_[group] = std::move(serve);
	}
	if (l.transport) {
		l.transport->store(group, incarnation);
	}
}

void Groups::keep(const std::vector<std::pair<GroupId, NodeId>>& groups) {
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [this, l, &groups] {
			std::size_t mine = 0;
			for (const auto& entry : groups) {
				mine += index_of(entry.first) == l->index;
			}
			l->stored.reserve(l->stored.size() + mine);
			for (const auto& [group, incarnation] : groups) {
				if (index_of(group) == l->index) {
					l->stored.set(group, incarnation);
					if (l->transport) {
						l->transport->store(group, incarnation);
					}
				}
			}
		});
	}
}

void Groups::unkeep(GroupId group) {
	auto* l = loops_[index_of(group)].get();
	on_loop(l->scheduler, [this, l, group] {
		if (!l->hosted.contains(group) && l->stored.erase(group) && l->transport) {
			l->transport->forget(group);
		}
	});
}

void Groups::closing(GroupId group) {
	auto& l = *loops_[index_of(group)];
	{
		std::lock_guard hold(serves_mutex_);
		serves_.erase(group);
	}
	l.hosted.erase(group);
	std::erase_if(l.heard, [group](const auto& h) { return h.first.first == group; });
}

void Groups::forget(GroupId group) {
	auto& l = *loops_[index_of(group)];
	closing(group);
	if (l.stored.erase(group) && l.transport) {
		l.transport->forget(group);
	}
}

bool Groups::stored(GroupId group) {
	auto* l = loops_[index_of(group)].get();
	bool held = false;
	on_loop(l->scheduler, [&] { held = l->stored.contains(group); });
	return held;
}

std::size_t Groups::stored_count() {
	std::size_t n = 0;
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [&] { n += l->stored.size(); });
	}
	return n;
}

void Groups::gate(GroupId group) {
	auto* l = loops_[index_of(group)].get();
	on_loop(l->scheduler, [l, group] { l->gates[group]; });
}

void Groups::pass(GroupId group, NodeId node, bool open) {
	auto* l = loops_[index_of(group)].get();
	asio::post(l->io, [l, group, node, open] {
		const auto g = l->gates.find(group);
		if (g == l->gates.end()) {
			return;
		}
		if (open) {
			g->second.insert(node);
		} else {
			g->second.erase(node);
		}
	});
}

bool Groups::delete_group(GroupId group) {
	std::lock_guard hold(open_mutex_);
	if (!host_ && hosting() && !stopped_) {
		open_locked();  // a crash's pending drop finishes at the start, before any group opened the host
	}
	auto* l = loops_[index_of(group)].get();
	bool deleted = false;
	std::exception_ptr failed;
	on_loop(l->scheduler, [&] {
		try {
			if (host_ && host_->status(group) == jn::GroupStatus::closed) {
				host_->delete_group(group);
				deleted = true;
				if (l->stored.erase(group) && l->transport) {
					l->transport->forget(group);
				}
			}
		} catch (...) {
			failed = std::current_exception();
		}
	});
	if (failed) {
		std::rethrow_exception(failed);
	}
	return deleted;
}

void Groups::erase(GroupId group) {
	if (!host_) {
		return;
	}
	try {
		host_->delete_group(group);
	} catch (const std::exception&) {
		// not closed, or held: its rows stay, and a later open of the id recovers them
	}
}

} // namespace cluster
