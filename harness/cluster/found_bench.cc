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

// C1 (D192): founds per second through the pool's real create (the found, the index, its lone-voter group), one at
// a time and CONCURRENCY at once, under one flush mode. It uses only what master's pool has too, so the same source
// measures master and the replica list's build: a job copies it to tests/test_found_bench.cc and builds that target.
//
//   test_found_bench plain|full N CONCURRENCY RUNS
//
// Prints `key value` lines: per run, the founds per second and the p50/p99 of one found.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "cluster/groups.h"
#include "database/flags.h"
#include "database/pool.h"
#include "engine/host_asio.h"
#include "engine/strata/io_options.h"
#include "engine/sync.h"
#include "opts.h"
#include "reactor.h"

namespace {

namespace fs = std::filesystem;
using clk = std::chrono::steady_clock;

struct ControlLoop {
	reactor::Reactor reactor;
	engine::AsioHost host{reactor.scheduler()};
	asio::executor_work_guard<asio::io_context::executor_type> guard{reactor.io().get_executor()};
	std::thread thread{[this] {
		host.bind_loop_thread();
		reactor.run();
	}};
	~ControlLoop() {
		guard.reset();
		reactor.io().stop();
		thread.join();
	}
};

constexpr int CREATE = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;

double seconds(clk::duration d) { return std::chrono::duration<double>(d).count(); }

int run(const std::string& mode, std::size_t n, std::size_t concurrency, int r) {
	const auto root = "found_bench_" + mode + "_" + std::to_string(concurrency) + "_" + std::to_string(r);
	fs::remove_all(root);
	fs::create_directories(root);
	std::vector<double> each(n, 0.0);
	double total = 0.0;
	{
		ControlLoop loop;
		cluster::Groups groups(root + "/groups", 1, engine::strata::posix_io_options());
		DatabasePool pool(loop.host, n + 64);
		pool.set_groups(groups);
		std::atomic<std::size_t> next{0}, failed{0};
		const auto t0 = clk::now();
		std::vector<std::thread> workers;
		for (std::size_t w = 0; w < concurrency; ++w) {
			workers.emplace_back([&] {
				for (std::size_t i; (i = next.fetch_add(1)) < n;) {
					const auto path = root + "/tenant" + std::to_string(i / 100) + "/index" + std::to_string(i % 100);
					const auto t = clk::now();
					try {
						auto pinned = engine::sync_wait(pool.pin(Endpoint(path), CREATE));
					} catch (const std::exception& exc) {
						if (failed.fetch_add(1) == 0) {
							std::fprintf(stderr, "found %s failed: %s\n", path.c_str(), exc.what());
						}
					}
					each[i] = seconds(clk::now() - t);
				}
			});
		}
		for (auto& t : workers) {
			t.join();
		}
		total = seconds(clk::now() - t0);
		if (failed.load() != 0) {
			std::fprintf(stderr, "%zu founds failed\n", failed.load());
			return 1;
		}
		pool.finish();
		pool.join();
	}
	fs::remove_all(root);
	std::sort(each.begin(), each.end());
	std::printf("run %d mode %s concurrency %zu n %zu\n", r, mode.c_str(), concurrency, n);
	std::printf("founds_per_s %.3f\n", double(n) / total);
	std::printf("found_p50_ms %.3f\n", each[n / 2] * 1e3);
	std::printf("found_p99_ms %.3f\n", each[n * 99 / 100] * 1e3);
	std::fflush(stdout);
	return 0;
}

}  // namespace

int main(int argc, char** argv) {
	if (argc != 5) {
		std::fprintf(stderr, "usage: test_found_bench plain|full N CONCURRENCY RUNS\n");
		return 2;
	}
	const std::string mode = argv[1];
	if (mode != "plain" && mode != "full") {
		return 2;
	}
	opts.full_flush_ordering = mode == "full";
	const auto n = static_cast<std::size_t>(std::stoull(argv[2]));
	const auto concurrency = static_cast<std::size_t>(std::stoull(argv[3]));
	const int runs = std::stoi(argv[4]);
	for (int r = 0; r < runs; ++r) {
		if (run(mode, n, concurrency, r) != 0) {
			return 1;
		}
	}
	return 0;
}
