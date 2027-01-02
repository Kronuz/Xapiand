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

// A deposed leader's held write whose placement an install covers answers the unknown outcome (propose_entry,
// src/database/shard_group.cc; docs/mechanisms/pool-shutdown.md "A deposed turn holder"): a 504, which carries no
// Retry-After, "The write's outcome is unknown: an install covered its placement". Three shard groups, one journal
// host each, in one process over a test network that can cut one member off (as strata's adopt_waiters_test does):
// the leader, cut off, places a quorum write; the others elect, commit past it and checkpoint past it; healed, the
// cut-off replica installs their image and its waiter answers strata's `compacted`. Every step waits for the state
// the next one needs, up to a bound: no step depends on a duration.

#include "test_harness.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>

#include <asio/post.hpp>
#include <strata/group/group.hh>

#include "cluster/groups.h"             // for cluster::Groups
#include "completion/posix.h"           // for kronuz::journal::PosixIO
#include "database/command.h"           // for Command, CommandWrite, encode_entry
#include "database/shard_group.h"       // for ShardGroup, propose_entry, checkpoint
#include "engine/document.h"
#include "engine/error.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/strata/shard.h"        // for engine::strata::index_options, new_uuid
#include "engine/sync.h"                // for engine::sync_wait
#include "server/http_utils.h"          // for catch_http_errors

using namespace std::chrono_literals;

namespace {

namespace cs = kronuz::consensus;

constexpr std::uint64_t GROUP = 901;
constexpr std::size_t MEMBERS = 3;
constexpr auto BOUND = 60s;   // each step's wait for its state; none ends by it when the step works

// One voter: its journal host, its index and file set's directory, and its shard group.
struct Member {
	std::uint64_t id = 0;
	std::filesystem::path dir;
	std::optional<cluster::Groups> groups;
	std::optional<kronuz::journal::PosixIO> io;
	std::optional<prospect::index> index;
	strata::group::loop* loop = nullptr;
	std::unique_ptr<ShardGroup> sg;
};

// The members' frames, transfers and fetches, each delivered on the receiver's loop. `cut` names the member whose
// traffic is dropped both ways (0: none); `down` ends every delivery before the hosts stop.
struct Net {
	std::array<Member*, MEMBERS + 1> by_id{};
	std::atomic<std::uint64_t> cut{0};
	std::shared_mutex mu;
	bool down = false;

	bool passes(std::uint64_t from, std::uint64_t to) const {
		const auto c = cut.load();
		return c == 0 || (from != c && to != c);
	}
	template <typename F>
	bool post(std::uint64_t to, F&& fn) {
		std::shared_lock lock(mu);
		if (down || to == 0 || to > MEMBERS) {
			return false;
		}
		asio::post(by_id[to]->groups->io(0), std::forward<F>(fn));
		return true;
	}
	void wire(Member& m) {
		const auto from = m.id;
		m.loop->send = [this, from](cs::GroupId group, cs::Send s) {
			const auto to = s.peer;
			if (!passes(from, to)) {
				return;
			}
			post(to, [this, from, to, group, message = std::move(s.message)]() mutable {
				if (passes(from, to)) {
					by_id[to]->loop->driver().receive(group, cs::Receive{from, std::move(message)});
				}
			});
		};
		m.loop->send_transfer = [this, from](cs::GroupId group, cs::SendTransfer t) {
			const auto to = t.peer;
			if (!passes(from, to)) {
				return;
			}
			post(to, [this, from, to, group, frame = std::move(t.frame)]() mutable {
				if (passes(from, to)) {
					by_id[to]->loop->driver().transfer(group, from, std::move(frame));
				}
			});
		};
		m.loop->fetch = [this, from](cs::GroupId, cs::NodeId peer, std::string name, strata::group::fetch_done done) {
			const auto lost = [](const strata::group::fetch_done& d) { d(std::make_error_code(std::errc::connection_aborted), std::nullopt); };
			if (!passes(from, peer)) {
				lost(done);
				return;
			}
			auto shared = std::make_shared<strata::group::fetch_done>(std::move(done));
			if (!post(peer, [this, from, peer, name = std::move(name), shared, lost] {
					if (!passes(from, peer)) {
						lost(*shared);
						return;
					}
					(*shared)(std::error_code{}, by_id[peer]->sg->group.serve(name));
				})) {
				lost(*shared);
			}
		};
	}
};

// Runs `fn` on the member's group loop and answers its result on the calling thread.
template <typename F>
auto on_loop(Member& m, F&& fn) -> decltype(fn()) {
	using R = decltype(fn());
	std::promise<R> p;
	auto f = p.get_future();
	asio::post(m.groups->io(0), [&] {
		if constexpr (std::is_void_v<R>) {
			fn();
			p.set_value();
		} else {
			p.set_value(fn());
		}
	});
	return f.get();
}

auto state(Member& m) {
	return on_loop(m, [&] { return m.loop->driver().state(GROUP); });
}

// Waits until `cond` holds, up to BOUND.
template <typename F>
bool eventually(F&& cond) {
	const auto until = std::chrono::steady_clock::now() + BOUND;
	while (!cond()) {
		if (std::chrono::steady_clock::now() >= until) {
			return false;
		}
		std::this_thread::sleep_for(2ms);
	}
	return true;
}

// A write of one document, no blob: its command's single entry.
std::string write(const std::string& key) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), key);
	CommandWrite w;
	w.op = CommandOp::replace_key;
	w.key = key;
	w.expected = 0;
	w.document.bytes = doc.serialize();
	Command command;
	command.writes.push_back(std::move(w));
	return encode_entry(command);
}

strata::group::answer propose(Member& m, const std::string& key) {
	return engine::sync_wait(propose_entry(*m.sg, write(key), strata::group::ack::quorum, Proposer::in_turn, {}));
}

// Three founders of GROUP, opened and wired; torn down in reverse.
struct Cluster {
	std::array<Member, MEMBERS> members;
	Net net;

	Cluster() {
		for (std::size_t i = 0; i != MEMBERS; ++i) {
			auto& m = members[i];
			m.id = i + 1;
			m.dir = std::filesystem::current_path() / ("deposed_turn_install." + std::to_string(m.id));
			std::filesystem::remove_all(m.dir);
			std::filesystem::create_directories(m.dir / "index");
			m.groups.emplace(m.dir / "journal", 1, engine::strata::posix_io_options(), 1);
			m.groups->open();
			m.io.emplace((m.dir / "index").string(), kronuz::journal::PosixIOOptions{kronuz::journal::FlushMode::plain});
			m.index.emplace(prospect::index::create(*m.io, engine::strata::index_options({}), engine::strata::new_uuid()));
			m.loop = &m.groups->loop_of(GROUP);
			net.by_id[m.id] = &m;
		}
		for (auto& m : members) {
			on_loop(m, [&] { net.wire(m); });
		}
		for (auto& m : members) {
			GroupMarker marker;
			marker.cluster = {'D', 'T', 'I', 'N', 'S', 'T'};
			marker.group = GROUP;
			marker.incarnation = 1;
			marker.member = m.id;
			marker.voters = {1, 2, 3};
			m.sg = std::make_unique<ShardGroup>(*m.groups, marker, std::nullopt, *m.io, *m.index, std::size_t(64) << 20);
		}
		// The three open at once: a founder's open may wait on its peers.
		std::vector<std::future<void>> opens;
		for (auto& m : members) {
			opens.push_back(std::async(std::launch::async, [&m] { m.sg->group.open_blocking(); }));
		}
		for (auto& o : opens) {
			o.get();
		}
	}
	~Cluster() {
		net.cut.store(0);
		for (auto& m : members) {
			try {
				m.sg->group.close_blocking();
			} catch (const std::exception& e) {
				std::fprintf(stderr, "  member %llu's close: %s\n", static_cast<unsigned long long>(m.id), e.what());
			}
		}
		{
			std::unique_lock lock(net.mu);
			net.down = true;
		}
		for (auto& m : members) {
			on_loop(m, [] {});   // the deliveries posted before `down` ran: none reaches a group once it goes
		}
		for (auto& m : members) {
			m.sg.reset();
		}
		for (auto& m : members) {
			m.groups->stop();
			m.index.reset();
			m.io.reset();
			m.groups.reset();
			std::filesystem::remove_all(m.dir);
		}
	}

	// The one member that leads in a term above `above`, not `except`; null when none does.
	Member* leader(cs::Term above = 0, const Member* except = nullptr) {
		Member* found = nullptr;
		for (auto& m : members) {
			if (&m == except) {
				continue;
			}
			const auto s = state(m);
			if (s && s->role == cs::Role::Leader && s->term > above) {
				found = &m;
			}
		}
		return found;
	}
	void wake_all() {
		for (auto& m : members) {
			on_loop(m, [&] { m.loop->driver().wake(GROUP); });
		}
	}
};

void test_an_install_over_a_held_write_answers_its_outcome_unknown() {
	Cluster c;
	Member* l = nullptr;
	REQUIRE(eventually([&] { return (l = c.leader()) != nullptr; }));
	// A write through the leader, every member up: its voters answered it just now (CheckQuorum keeps it leading).
	(void)propose(*l, "Kfirst");
	const auto led = state(*l);
	REQUIRE(led && led->role == cs::Role::Leader);
	const auto term = led->term;
	const auto before = led->last;

	// Cut off, the leader places the held write at `placed`; no quorum answers it.
	c.net.cut.store(l->id);
	auto held = std::async(std::launch::async, [l] { return propose(*l, "Kheld"); });
	struct Heal {
		Cluster& c;
		~Heal() {
			c.net.cut.store(0);   // a failed step's held write answers once healed, before its future goes
			c.wake_all();
		}
	} heal{c};
	const cs::Index placed = before + 1;
	REQUIRE(eventually([&] {
		const auto s = state(*l);
		return s && s->last >= placed;
	}));
	CHECK_EQ(state(*l)->last, placed);
	CHECK(held.wait_for(0s) == std::future_status::timeout);

	// The others elect, commit two writes past the placement and checkpoint past it: the new leader has no log for
	// the cut-off replica, whose next entry is at the placement.
	c.wake_all();
	Member* next = nullptr;
	REQUIRE(eventually([&] { return (next = c.leader(term, l)) != nullptr; }));
	(void)propose(*next, "Ka");
	(void)propose(*next, "Kb");
	const auto committed = state(*next)->committed;
	cs::Index base = ~cs::Index(0);
	for (auto& m : c.members) {
		if (&m == l) {
			continue;
		}
		REQUIRE(eventually([&] { return m.sg->group.applied() >= committed; }));
		engine::sync_wait(checkpoint(*m.sg));
		base = std::min<cs::Index>(base, m.sg->checkpointed.load());
	}
	std::fprintf(stderr, "  placed %llu, cut-off applied %llu, checkpoints' base %llu\n", static_cast<unsigned long long>(placed),
		static_cast<unsigned long long>(l->sg->group.applied()), static_cast<unsigned long long>(base));
	REQUIRE(l->sg->group.applied() < placed);
	REQUIRE(placed <= base);
	CHECK(held.wait_for(0s) == std::future_status::timeout);
	CHECK_EQ(l->sg->group.installs(), 0u);

	// Healed: the cut-off replica installs the image, which covers the placement, and the held write answers.
	c.net.cut.store(0);
	c.wake_all();
	REQUIRE(held.wait_for(BOUND) == std::future_status::ready);
	std::exception_ptr answer;
	try {
		(void)held.get();
	} catch (...) {
		answer = std::current_exception();
	}
	REQUIRE(answer != nullptr);
	CHECK_EQ(l->sg->group.installs(), 1u);
	CHECK_GE(l->sg->group.installed_at(), placed);
	bool engine_error = false;
	engine::errc kind = engine::errc::internal;
	std::string reason;
	try {
		std::rethrow_exception(answer);
	} catch (const engine::Error& e) {
		engine_error = true;
		kind = e.kind;
		reason = e.reason();
	} catch (const std::exception& e) {
		reason = e.what();
	}
	const auto http = catch_http_errors([&] { std::rethrow_exception(answer); return 0; });
	std::fprintf(stderr, "  the held write answers %d: %s\n", int(http.error_code), reason.c_str());
	CHECK_TRUE(engine_error);
	CHECK(kind == engine::errc::timeout);
	CHECK(reason == "The write's outcome is unknown: an install covered its placement, and the write may have applied");
	CHECK_EQ(int(http.error_code), int(HTTP_STATUS_GATEWAY_TIMEOUT));
	// SearchService::on_error gives a Retry-After to a 503 alone.
	CHECK_NE(int(http.error_code), int(HTTP_STATUS_SERVICE_UNAVAILABLE));
}

}  // namespace

TEST_MAIN(test_an_install_over_a_held_write_answers_its_outcome_unknown)
