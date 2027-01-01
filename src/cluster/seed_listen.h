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

// A token join's multicast seeds (docs/mechanisms/cluster-discovery.md): consensus's Seeds, listening only, on a loop
// of its own that runs only inside listen(), on the joining thread. It announces nothing and opens no TCP port.

#pragma once

#include <chrono>   // for std::chrono::steady_clock
#include <cstdint>  // for std::uint64_t
#include <set>      // for std::set
#include <string>   // for std::string
#include <utility>  // for std::exchange
#include <vector>   // for std::vector

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <consensus/transport/seeds.h>  // for Seeds, Seed, SeedOptions

namespace cluster {

class SeedListener {
  public:
	using Clock = std::chrono::steady_clock;
	using Seed = kronuz::consensus::transport::Seed;

	// Listens for `service` announcements of `cluster`; a failed setup is reported by unavailable() and retried by
	// Seeds' backoff while listen() runs.
	SeedListener(kronuz::consensus::Identity cluster, std::string service, kronuz::consensus::transport::SeedOptions options)
		: service_(std::move(service)), work_(io_.get_executor()),
		  seeds_(io_.get_executor(), cluster, {}, std::set<std::string>{service_}, std::move(options)) {
		seeds_.on_dial = [this](const Seed& seed) { offered_.push_back(seed); };
		seeds_.start();
	}
	SeedListener(const SeedListener&) = delete;
	SeedListener& operator=(const SeedListener&) = delete;
	// Closes the sockets and runs the loop until Seeds holds no operation: each ends at once, aborted.
	~SeedListener() {
		seeds_.stop();
		work_.reset();
		io_.restart();
		io_.run();
	}

	// Runs the loop until a seed is offered or `until` passes: the seeds offered, in the order heard, none twice
	// until failed() names it. A seed is offered when first heard, and again once failed() and its backoff passed.
	std::vector<Seed> listen(Clock::time_point until) {
		while (offered_.empty() && Clock::now() < until)
			io_.run_one_until(until);
		return std::exchange(offered_, {});
	}
	// The dial of an offered seed authenticated no member: it is offered again after Seeds' backoff, if still heard.
	void failed(std::uint64_t id) { seeds_.failed(id); }

	std::uint16_t port(const Seed& seed) const noexcept { return seed.port(service_); }
	// Why multicast is unusable here (empty while it works), and the datagrams dropped or kept.
	const std::string& unavailable() const noexcept { return seeds_.unavailable(); }
	const kronuz::consensus::transport::SeedStats& stats() const noexcept { return seeds_.stats(); }

  private:
	std::string service_;
	asio::io_context io_;
	asio::executor_work_guard<asio::io_context::executor_type> work_;  // listen() waits out `until` with no event
	kronuz::consensus::transport::Seeds seeds_;
	std::vector<Seed> offered_;
};

} // namespace cluster
