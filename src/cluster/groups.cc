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
#include <future>     // for std::promise
#include <random>     // for std::random_device
#include <stdexcept>  // for std::logic_error
#include <unordered_map>  // for std::unordered_map

#include <asio/executor_work_guard.hpp>
#include <asio/post.hpp>

#include "completion/asio_completion.h"   // for kronuz::journal::AsioCompletionDriver
#include "completion/native_completion.h" // for kronuz::journal::NativeCompletionQueue
#include "completion/posix.h"             // for kronuz::journal::PosixIO
#include "journal/host.h"                 // for kronuz::journal::Host
#include "strata/group/group.hh"          // for strata::group::loop

namespace cluster {

namespace cs = kronuz::consensus;
namespace ct = kronuz::consensus::transport;
namespace jn = kronuz::journal;
namespace sg = strata::group;

using Completion = jn::AsioCompletionDriver<jn::NativeCompletionQueue>;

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
	std::map<GroupId, Hosted> hosted;  // the loop's own
	// Senders the membership does not name yet (a joiner's leader), by the frames they sent.
	std::map<std::pair<GroupId, NodeId>, NodeId> heard;
	// Gated groups' senders let through (gate, pass); a group absent here takes every sender.
	std::map<GroupId, std::set<NodeId>> gates;
};

// A task scheduler driven by a thread of its own until end().
struct Groups::Chore {
	task::blocking_scheduler scheduler;
	std::atomic<bool> quit{false};
	std::thread thread{[this] { scheduler.drive([this] { return quit.load(); }, [] { return true; }); }};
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

Groups::Groups(std::filesystem::path journal, std::uint32_t loops) : journal_(std::move(journal)) {
	for (std::uint32_t k = 0; k != std::max<std::uint32_t>(1, loops); ++k) {
		auto l = std::make_unique<Loop>();
		l->index = k;
		l->thread = std::thread([l = l.get()] { l->io.run(); });
		loops_.push_back(std::move(l));
	}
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
	host_ = std::make_unique<jn::Host>(std::make_shared<jn::PosixIO>(journal_.string(), jn::PosixIOOptions{jn::FlushMode::full}),
									   jn::Identity{'X', 'J'}, jn::HostOptions{std::uint32_t(loops_.size()), jn::TurnLogOptions{}});
	chore_ = std::make_unique<Chore>();
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [this, l] {
			l->io_driver = std::make_shared<Completion>(l->scheduler, std::make_shared<jn::NativeCompletionQueue>());
			l->strata = std::make_unique<sg::loop>(task::scheduler_ref::of(l->scheduler), jn::completion_ref::of(*l->io_driver), *host_, l->index,
												   std::random_device{}());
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
	return loops_.at(loop)->io;
}

task::asio_scheduler& Groups::scheduler(std::uint32_t loop) {
	return loops_.at(loop)->scheduler;
}

bool Groups::holds(GroupId group) {
	std::lock_guard hold(open_mutex_);
	if (!host_) {
		return false;
	}
	bool held = false;
	on_loop(loops_[index_of(group)]->scheduler, [&] { held = host_->status(group) != jn::GroupStatus::none; });
	return held;
}

Groups::~Groups() {
	stop();
}

std::uint32_t Groups::index_of(GroupId group) const {
	return jn::host_detail::loop(jn::host_detail::slot(group), std::uint32_t(loops_.size()));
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

Groups::NodeId Groups::node_of(Loop& l, GroupId group, NodeId incarnation) const {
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
		const auto& hosted = loops_[index_of(group)]->hosted;
		const auto it = hosted.find(group);
		return it == hosted.end() ? ct::GroupOpen{} : it->second.open;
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
	t.rpc.reader = [this](std::string_view name) -> std::optional<std::string> {
		const auto colon = name.find(':');
		GroupId group = 0;
		if (colon == std::string_view::npos || std::from_chars(name.data(), name.data() + colon, group).ptr != name.data() + colon) {
			return std::nullopt;
		}
		// Held through the read, so forget() waits for it before the group can close.
		std::lock_guard hold(serves_mutex_);
		const auto it = serves_.find(group);
		return it == serves_.end() ? std::nullopt : it->second(name.substr(colon + 1));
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
	// The lane's fetch runs on the peer node's loop; strata's `done` takes any thread.
	l->strata->fetch = [this, l](GroupId group, NodeId peer, std::string name, sg::fetch_done done) {
		const auto node = l->transport ? node_of(*l, group, peer) : 0;
		if (!node) {
			done(std::make_error_code(std::errc::not_connected), std::nullopt);
			return;
		}
		auto* to = loops_[l->transport->loop_of_node(node)].get();
		asio::post(to->io, [to, node, name = fetch_name(group, name), done = std::move(done)]() mutable {
			if (!to->transport) {
				done(std::make_error_code(std::errc::not_connected), std::nullopt);
				return;
			}
			to->transport->fetch(node, std::move(name), std::move(done));
		});
	};
}

void Groups::bind(ct::HostTransport& t) {
	std::lock_guard hold(open_mutex_);
	for (auto& lp : loops_) {
		auto* l = lp.get();
		on_loop(l->scheduler, [this, l, &t] {
			l->transport = &t;
			// Every loop's: a group is hosted only once the host opened.
			t.on_deliver(l->index, [this, l](const ct::Received& r) {
				const auto group = r.route.group;
				if (!l->hosted.count(group)) {
					unhosted_ += ct::is_transfer(r);
					return false;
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
			if (!l->strata) {
				return;
			}
			wire(*l);
			for (const auto& [group, h] : l->hosted) {
				t.store(group, h.incarnation);  // the groups that stayed open through the last transport
			}
		});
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
}

void Groups::stop() {
	std::lock_guard hold(open_mutex_);
	if (stopped_) {
		return;
	}
	stopped_ = true;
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
		// The completion drivers' descriptors and timers are their loops'.
		for (auto& lp : loops_) {
			auto* l = lp.get();
			on_loop(l->scheduler, [l] {
				l->strata.reset();
				l->io_driver.reset();
			});
		}
		chore_.reset();
		host_.reset();
	}
	for (auto& l : loops_) {
		l->work.reset();
		l->io.stop();
		if (l->thread.joinable()) {
			l->thread.join();
		}
	}
}

void Groups::store(GroupId group, NodeId incarnation, ct::GroupOpen open, Serve serve) {
	auto& l = *loops_[index_of(group)];
	l.hosted[group] = {incarnation, open};
	{
		std::lock_guard hold(serves_mutex_);
		serves_[group] = std::move(serve);
	}
	if (l.transport) {
		l.transport->store(group, incarnation);
	}
}

void Groups::forget(GroupId group) {
	auto& l = *loops_[index_of(group)];
	{
		std::lock_guard hold(serves_mutex_);
		serves_.erase(group);
	}
	if (l.transport && l.hosted.count(group)) {
		l.transport->forget(group);
	}
	l.hosted.erase(group);
	std::erase_if(l.heard, [group](const auto& h) { return h.first.first == group; });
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
