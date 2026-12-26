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

#pragma once

// Exploration probe (explore/xapiand/open-tail): with XAPIAND_OPEN_TRACE set, each mark prints
// `OT <steady us> <thread> <stage> <path>` to stderr, one write per line.

#include <chrono>      // for std::chrono::steady_clock
#include <cstdio>      // for std::fprintf
#include <cstdlib>     // for std::getenv
#include <functional>  // for std::hash
#include <string_view> // for std::string_view
#include <thread>      // for std::this_thread

namespace open_trace {

inline bool
on() noexcept
{
	static const bool enabled = std::getenv("XAPIAND_OPEN_TRACE") != nullptr;
	return enabled;
}

inline void
mark(std::string_view stage, std::string_view path = {}) noexcept
{
	if (!on()) {
		return;
	}
	const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	const auto thread = std::hash<std::thread::id>{}(std::this_thread::get_id()) % 100000;
	std::fprintf(stderr, "OT %lld %05zu %.*s %.*s\n", static_cast<long long>(us), static_cast<std::size_t>(thread),
				 static_cast<int>(stage.size()), stage.data(), static_cast<int>(path.size()), path.data());
}

}  // namespace open_trace
