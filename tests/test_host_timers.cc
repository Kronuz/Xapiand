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

// The host's timers (docs/mechanisms/host-timers.md):
//
// - An AsioHost timer armed and dropped from threads other than the loop's, while the loop arms, fires and drops its
//   own (a drop inside a fire included): each kept timer fires once, at or after its deadline; a dropped one never
//   fires after its drop returns, and its node is destroyed.
// - A BlockingScheduler's timer dropped by another thread while it fires: the drop returns once the fire ended.
// - A request's task (engine::counted, a debug build's Counted) sleeps with task::sleep_for and wakes, or ends its
//   sleep by its token from another thread; one torn down asleep unfiles its entry before its Counted goes.

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <future>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "engine/host_asio.h"
#include "reactor.h"
#include "task.hh"

using namespace std::chrono_literals;

namespace {

using clock_type = std::chrono::steady_clock;

// A loop of its own thread with its host, bound there as the manager binds its reactors.
struct Loop {
	reactor::Reactor reactor;
	engine::AsioHost host{reactor.scheduler()};
	asio::executor_work_guard<asio::io_context::executor_type> guard{reactor.io().get_executor()};
	std::thread thread{[this] {
		host.bind_loop_thread();
		reactor.run();
	}};
	~Loop() { stop(); }

	void stop() {
		if (thread.joinable()) {
			guard.reset();
			reactor.io().stop();
			thread.join();
		}
	}

	// Returns once the loop ran what was posted before the call, and what that posted in turn.
	void settle() {
		for (int i = 0; i < 2; ++i) {
			std::promise<void> ran;
			auto done = ran.get_future();
			asio::post(reactor.io(), [&ran] { ran.set_value(); });
			done.wait();
		}
	}
};

// One timer a test thread arms: what its node saw, and what the thread saw at its drop.
struct Probe {
	clock_type::time_point at;
	std::atomic<bool> dropped{false};   // set once the drop returned
	std::atomic<int> fires{0};          // counted as a fire ends
	std::atomic<bool> late{false};      // a fire began after the drop returned
	std::atomic<bool> early{false};     // a fire before `at`
	int fires_at_drop = -1;
};

// What a test thread does with its timer: waits for the fire then drops it, drops it at once, or drops it about when
// it fires (the node then spins a while, so a drop lands inside the fire too).
enum class Drop { kept, early, racing };

// The loop's own timers, the loop's thread only: each fire drops one of them at random (itself at times) and arms
// another, so the loop arms, fires and drops while the test threads do.
struct Churn {
	explicit Churn(engine::AsioHost& host_) : host(host_) { }

	engine::AsioHost& host;
	std::vector<std::unique_ptr<engine::Host::Timer>> timers;
	std::mt19937 rng{7};
	bool stopping = false;
	std::atomic<int> fires{0};

	void arm_one() {
		const auto at = clock_type::now() + std::chrono::microseconds(rng() % 400);
		timers.push_back(host.start_timer(at, [this] {
			fires.fetch_add(1, std::memory_order_relaxed);
			if (!timers.empty()) {
				timers.erase(timers.begin() + static_cast<std::ptrdiff_t>(rng() % timers.size()));
			}
			if (!stopping) {
				arm_one();
				if (timers.size() < 16) {
					arm_one();
				}
			}
		}));
		if (timers.size() > 32) {
			timers.erase(timers.begin());   // a drop on the loop before its fire
		}
	}
};

void test_timers_armed_and_dropped_off_the_loop_fire_once_and_never_after_their_drop() {
	Loop loop;
	Churn churn{loop.host};
	asio::post(loop.reactor.io(), [&churn] {
		for (int i = 0; i < 16; ++i) {
			churn.arm_one();
		}
	});

	constexpr int threads = 4;
	constexpr int rounds = 600;
	std::vector<std::vector<std::shared_ptr<Probe>>> probes(threads);
	std::vector<std::vector<Drop>> modes(threads);
	std::vector<std::thread> workers;
	for (int t = 0; t < threads; ++t) {
		workers.emplace_back([&loop, &probes, &modes, t] {
			std::mt19937 rng(static_cast<unsigned>(100 + t));
			for (int i = 0; i < rounds; ++i) {
				const auto mode = static_cast<Drop>((i + t) % 3);
				auto probe = std::make_shared<Probe>();
				probe->at = clock_type::now() + std::chrono::microseconds(rng() % 1500);
				const bool slow = mode == Drop::racing;
				auto timer = loop.host.start_timer(probe->at, [probe, slow] {
					if (probe->dropped.load(std::memory_order_acquire)) {
						probe->late.store(true);
					}
					if (clock_type::now() < probe->at) {
						probe->early.store(true);
					}
					if (slow) {
						const auto until = clock_type::now() + 50us;
						while (clock_type::now() < until) { }
					}
					probe->fires.fetch_add(1, std::memory_order_release);
				});
				if (mode == Drop::kept) {
					const auto give_up = clock_type::now() + 10s;
					while (probe->fires.load(std::memory_order_acquire) == 0 && clock_type::now() < give_up) {
						std::this_thread::sleep_for(50us);
					}
				} else if (mode == Drop::racing) {
					const auto near = probe->at - std::chrono::microseconds(rng() % 200) + std::chrono::microseconds(rng() % 200);
					while (clock_type::now() < near) { }
				}
				timer.reset();
				probe->fires_at_drop = probe->fires.load(std::memory_order_acquire);
				probe->dropped.store(true, std::memory_order_release);
				probes[t].push_back(std::move(probe));
				modes[t].push_back(mode);
			}
		});
	}
	for (auto& worker : workers) {
		worker.join();
	}
	std::this_thread::sleep_for(20ms);   // past every deadline: a fire that was still to come has come
	asio::post(loop.reactor.io(), [&churn] {
		churn.stopping = true;
		churn.timers.clear();
	});
	loop.settle();

	int kept_unfired = 0, twice = 0, early = 0, late = 0, after_drop = 0, nodes_alive = 0;
	int raced_fired = 0, raced_unfired = 0, early_fired = 0;
	for (int t = 0; t < threads; ++t) {
		for (std::size_t i = 0; i < probes[t].size(); ++i) {
			const auto& probe = *probes[t][i];
			const int fires = probe.fires.load();
			twice += fires > 1;
			early += probe.early.load();
			late += probe.late.load();
			after_drop += fires != probe.fires_at_drop;
			nodes_alive += probes[t][i].use_count() != 1;
			switch (modes[t][i]) {
				case Drop::kept: kept_unfired += fires != 1; break;
				case Drop::racing: (fires != 0 ? raced_fired : raced_unfired) += 1; break;
				case Drop::early: early_fired += fires != 0; break;
			}
		}
	}
	std::fprintf(stderr, "  timers: %d per thread x %d; racing drops %d after the fire, %d before; early drops fired %d; loop fires %d\n",
		rounds, threads, raced_fired, raced_unfired, early_fired, churn.fires.load());
	CHECK_EQ(kept_unfired, 0);   // each kept timer fired once
	CHECK_EQ(twice, 0);
	CHECK_EQ(early, 0);          // at or after its deadline
	CHECK_EQ(late, 0);           // no fire began after its drop returned
	CHECK_EQ(after_drop, 0);     // nor ended after it
	CHECK_EQ(nodes_alive, 0);    // every node was destroyed, fired or not
	CHECK_GT(churn.fires.load(), 0);
}

// A timer armed off the loop and dropped before the loop ran its arming is never set, and its node is destroyed at the
// drop; one armed there with a deadline already passed fires at once.
void test_a_timer_dropped_before_the_loop_arms_it_never_fires() {
	Loop loop;
	std::promise<void> release;
	auto held = release.get_future().share();
	asio::post(loop.reactor.io(), [held] { held.wait(); });   // the loop is busy: the arming waits behind this
	auto probe = std::make_shared<Probe>();
	auto timer = loop.host.start_timer(clock_type::now(), [probe] { probe->fires.fetch_add(1); });
	timer.reset();
	CHECK_EQ(probe.use_count(), 1);   // destroyed unrun by the drop
	auto passed = std::make_shared<Probe>();
	auto due = loop.host.start_timer(clock_type::now() - 1s, [passed] { passed->fires.fetch_add(1); });
	release.set_value();
	loop.settle();
	const auto give_up = clock_type::now() + 5s;
	while (passed->fires.load() == 0 && clock_type::now() < give_up) {
		std::this_thread::sleep_for(1ms);
	}
	CHECK_EQ(probe->fires.load(), 0);
	CHECK_EQ(passed->fires.load(), 1);
	due.reset();
	loop.settle();
	CHECK_EQ(passed.use_count(), 1);
}

// A BlockingScheduler's timer dropped by another thread while its fire runs on the driving thread: the drop returns
// once that fire ended, as an AsioHost's does.
void test_a_blocking_timer_dropped_while_it_fires_waits_for_the_fire() {
	engine::BlockingScheduler scheduler;
	task::event release;
	std::atomic<bool> began{false};
	std::atomic<int> fires{0};
	std::thread driver([&scheduler, &release] {
		scheduler.run([](task::event& release) -> task::task<void> { co_await release; }(release));
	});
	auto timer = scheduler.start_timer(clock_type::now() + 1ms, [&began, &fires] {
		began.store(true);
		const auto until = clock_type::now() + 30ms;
		while (clock_type::now() < until) { }
		fires.fetch_add(1);
	});
	while (!began.load()) {
		std::this_thread::sleep_for(100us);
	}
	timer.reset();
	CHECK_EQ(fires.load(), 1);   // the drop waited for the fire in progress
	release.set();
	driver.join();
}

#ifndef NDEBUG
// Runs `body` as a request's task on the loop (engine::counted) and waits for its end; rethrows what it threw.
template <typename F>
void run_counted(Loop& loop, F body) {
	std::promise<void> ended;
	auto done = ended.get_future();
	loop.host.spawn([](Loop& loop, F body, std::promise<void>& ended) -> task::task<void> {
		try {
			co_await engine::counted(loop.host, body());
			ended.set_value();
		} catch (...) {
			ended.set_exception(std::current_exception());
		}
	}(loop, std::move(body), ended));
	if (done.wait_for(30s) != std::future_status::ready) {
		std::fprintf(stderr, "  FAIL %s:%d: the request's task did not end\n", __FILE__, __LINE__);
		++testh::failures;
		std::abort();   // the frame still references this stack
	}
	done.get();
}

// A3: a request's task sleeps on the loop's timers under Counted and wakes at or after its time; a sleep cancelled
// from another thread ends at once (its hop unfiles through Counted on the loop).
void test_a_request_sleeps_under_counted_and_wakes() {
	Loop loop;
	bool woke = false;
	clock_type::duration slept{};
	run_counted(loop, [&]() -> task::task<void> {
		const auto start = clock_type::now();
		woke = co_await task::sleep_for(5ms);
		slept = clock_type::now() - start;
	});
	CHECK_TRUE(woke);
	CHECK_GE(slept, 5ms);

	task::cancel_source stop;
	bool timed_out = true;
	std::thread canceller([&stop] {
		std::this_thread::sleep_for(20ms);
		stop.request();
	});
	const auto start = clock_type::now();
	run_counted(loop, [&]() -> task::task<void> { timed_out = co_await task::sleep_for(30s, stop.token()); });
	canceller.join();
	CHECK_FALSE(timed_out);
	CHECK_LT(clock_type::now() - start, 10s);
}

// A request's task torn down asleep (the loop stopped, its scheduler closed and its roots destroyed) unfiles its
// sleep's entry through its Counted, which is still alive then.
void test_a_request_torn_down_asleep_unfiles_before_its_counted_goes() {
	auto loop = std::make_unique<Loop>();
	std::atomic<bool> asleep{false};
	loop->host.spawn([](Loop& loop, std::atomic<bool>& asleep) -> task::task<void> {
		co_await engine::counted(loop.host, [](std::atomic<bool>& asleep) -> task::task<void> {
			asleep.store(true);
			co_await task::sleep_for(1h);
		}(asleep));
	}(*loop, asleep));
	const auto give_up = clock_type::now() + 10s;
	while (!asleep.load() && clock_type::now() < give_up) {
		std::this_thread::sleep_for(1ms);
	}
	REQUIRE(asleep.load());
	loop->settle();
	loop->stop();
	loop->reactor.scheduler().close();
	loop->reactor.scheduler().destroy_roots();
	CHECK_EQ(loop->reactor.scheduler().armed_timers(), 0u);
	loop.reset();
}
#endif

}  // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*fn)();
	};
	const Case cases[] = {
		{"test_timers_armed_and_dropped_off_the_loop_fire_once_and_never_after_their_drop", test_timers_armed_and_dropped_off_the_loop_fire_once_and_never_after_their_drop},
		{"test_a_timer_dropped_before_the_loop_arms_it_never_fires", test_a_timer_dropped_before_the_loop_arms_it_never_fires},
		{"test_a_blocking_timer_dropped_while_it_fires_waits_for_the_fire", test_a_blocking_timer_dropped_while_it_fires_waits_for_the_fire},
#ifndef NDEBUG
		{"test_a_request_sleeps_under_counted_and_wakes", test_a_request_sleeps_under_counted_and_wakes},
		{"test_a_request_torn_down_asleep_unfiles_before_its_counted_goes", test_a_request_torn_down_asleep_unfiles_before_its_counted_goes},
#endif
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;  // a name filter, for running one test
		}
		const int before = testh::failures;
		try {
			c.fn();
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  FAIL %s: threw %s\n", c.name, exc.what());
			++testh::failures;
		}
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
