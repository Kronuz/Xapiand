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

// One request deadline (docs/mechanisms/request-deadline.md): every deadline-taking API takes its caller's bound with
// no default (A6), and every wait a request reaches ends by its bound or its token (A8).

#include "test_harness.h"

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include "cluster/deadline.h"
#include "database/wide_search.h"
#include "endpoint.h"
#include "engine/error.h"
#include "engine/sync.h"
#include "manager.h"
#include "task.hh"

namespace {

// A6: resolve_index_endpoints has no defaulted bound, so a call that names none does not compile.
template <typename... Args>
concept resolves = requires(Args&&... args) { XapiandManager::resolve_index_endpoints(std::forward<Args>(args)...); };
static_assert(resolves<const Endpoint&, cluster::WaitBound>, "FAIL: resolve_index_endpoints takes the caller's bound");
static_assert(!resolves<const Endpoint&>, "FAIL: resolve_index_endpoints makes its own bound when the caller names none");
static_assert(!resolves<const Endpoint&, bool>, "FAIL: resolve_index_endpoints makes its own bound when the caller names none");

template <typename... Args>
concept settles = requires(Args&&... args) { XapiandManager::resolve_index_settings(std::forward<Args>(args)...); };
static_assert(settles<std::string_view, cluster::WaitBound>, "FAIL: resolve_index_settings takes the caller's bound");
static_assert(!settles<std::string_view>, "FAIL: resolve_index_settings waits on its read and save with no bound");
static_assert(!settles<std::string_view, bool>, "FAIL: resolve_index_settings waits on its read and save with no bound");

task::scheduler_ref on(task::inline_scheduler& scheduler) { return task::scheduler_ref::of(scheduler); }

task::task<void> take_one(wide_search::Pins& pins, task::cancel_token token, bool& took, bool& cancelled) {
	try {
		auto one = co_await pins.take(1, std::move(token));
		took = true;
	} catch (const task::cancelled&) {
		cancelled = true;
	}
}

// A8 W3: the batch at the head of the line, waiting for room, leaves when its token is requested (the request's
// deadline), while the batches that hold the room go on holding it.
void test_the_head_of_the_pins_line_leaves_at_its_token() {
	wide_search::Pins pins(1);
	auto held = engine::sync_wait(pins.take(1, {}));
	task::cancel_source source;
	bool took = false;
	bool cancelled = false;
	task::inline_scheduler scheduler;
	task::spawn(on(scheduler), take_one(pins, source.token(), took, cancelled));
	scheduler.run();   // the head waits for room
	CHECK_FALSE(took);
	CHECK_FALSE(cancelled);
	source.request();  // its deadline: it answers now, with the room still held
	scheduler.run();
	CHECK_TRUE(cancelled);
	CHECK_FALSE(took);
	CHECK_EQ(pins.held(), std::size_t{1});
	held = {};
	scheduler.run();
	CHECK_EQ(pins.held(), std::size_t{0});
	// The line is free again: the next batch takes its room at once.
	auto next = engine::sync_wait(pins.take(1, {}));
	CHECK_EQ(pins.held(), std::size_t{1});
}

}  // namespace

int main(int argc, char** argv) {
	struct TestCase { const char* name; void (*fn)(); };
	const TestCase cases[] = {
		{"test_the_head_of_the_pins_line_leaves_at_its_token", test_the_head_of_the_pins_line_leaves_at_its_token},
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;
		}
		const int before = testh::failures;
		try {
			c.fn();
		} catch (const engine::Error& error) {
			std::fprintf(stderr, "  FAIL %s: threw engine::Error %s: %s\n", c.name, engine::to_string(error.kind), error.description().c_str());
			++testh::failures;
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
