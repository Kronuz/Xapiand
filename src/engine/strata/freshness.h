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

#include <atomic>                  // for std::atomic
#include <cstdint>                 // for std::uint64_t


namespace engine::strata {

// What reads owe a shard (docs/mechanisms/journal-durability.md, "A read's refresh"): the visible applies, and those
// the published view holds. A refresh lowers nothing before its view is published, so a read that finds the shard
// clean reads a view holding every apply counted before it looked.
class Freshness {
	std::atomic<std::uint64_t> applied_{0};
	std::atomic<std::uint64_t> published_{0};

public:
	// A visible apply, counted once the index holds it.
	void applied() noexcept { applied_.fetch_add(1); }

	// Read before a refresh: the applies its view holds once published.
	std::uint64_t target() const noexcept { return applied_.load(); }

	bool owes(std::uint64_t target) const noexcept { return published_.load() < target; }

	// The refresh that read `target` published its view; of overlapping refreshes the larger target stands.
	void published(std::uint64_t target) noexcept {
		auto at = published_.load();
		while (at < target && !published_.compare_exchange_weak(at, target)) { }
	}

	// Reads need a refresh first.
	bool dirty() const noexcept { return owes(target()); }
};

}  // namespace engine::strata
