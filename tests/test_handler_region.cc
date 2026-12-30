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

// The Region's spares (docs/perf/footprint-regression.md, "The Region"): a released region's 64 KiB blocks are taken
// by the next regions before the heap, and the spares never pass the live regions' bytes, so none stay at idle.

#include "test_harness.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "database/handler.h"


namespace {

constexpr std::size_t PIECE = 40 * 1024;   // one block each: a block's tail after one is too small for the next

// `n` pieces of the region, each in a block of its own; their blocks' starts.
std::set<void*> fill(Region& region, std::size_t n, std::size_t bytes = PIECE) {
	std::set<void*> at;
	for (std::size_t i = 0; i < n; ++i) {
		at.insert(region.allocate(bytes, 16));
	}
	return at;
}

bool idle() {
	return Region::live_bytes.load() == 0 && Region::spare_bytes() == 0;
}

}  // namespace


// The next region takes a released region's blocks, the same ones, before the heap; a lease's allocations too.
void test_released_blocks_are_reused() {
	CHECK_TRUE(idle());
	auto holder = std::make_unique<Region>();
	fill(*holder, 8);
	auto first = std::make_unique<Region>();
	const auto released = fill(*first, 4);
	CHECK_EQ(first->taken(), 4 * Region::BLOCK);
	first->release();
	CHECK_EQ(Region::spare_bytes(), 4 * Region::BLOCK);

	const auto heap = Region::heap_blocks.load();
	Region next;
	std::set<void*> taken;
	{
		Region::Lease lease(next);
		taken.insert(next.allocate(PIECE, 16));
		taken.insert(next.allocate(PIECE, 16));
	}
	const auto shared = fill(next, 2);
	taken.insert(shared.begin(), shared.end());
	CHECK_EQ(Region::heap_blocks.load(), heap);
	CHECK_EQ(Region::spare_bytes(), std::size_t{0});
	CHECK_TRUE(taken == released);
	if (taken != released) {
		std::fprintf(stderr, "FAIL test_released_blocks_are_reused: %zu new heap blocks, %zu of 4 reused\n",
			Region::heap_blocks.load() - heap, static_cast<std::size_t>(std::count_if(taken.begin(), taken.end(), [&](void* p) { return released.count(p) != 0; })));
	}
	next.release();
	holder.reset();
	CHECK_TRUE(idle());
}


// The bound: after a release the spares are at most the live regions' bytes, trimmed when fewer stay live; the last
// release leaves none.
void test_spares_bounded_by_live_regions() {
	CHECK_TRUE(idle());
	auto holder = std::make_unique<Region>();
	fill(*holder, 3);
	auto other = std::make_unique<Region>();
	fill(*other, 1);
	auto first = std::make_unique<Region>();
	fill(*first, 5);
	first.reset();
	std::printf("spares: %zu KiB beside %zu KiB live\n", Region::spare_bytes() / 1024, Region::live_bytes.load() / 1024);
	CHECK_EQ(Region::live_bytes.load(), 4 * Region::BLOCK);
	CHECK_EQ(Region::spare_bytes(), 4 * Region::BLOCK);

	holder.reset();
	CHECK_EQ(Region::live_bytes.load(), Region::BLOCK);
	CHECK_EQ(Region::spare_bytes(), Region::BLOCK);
	if (Region::spare_bytes() != Region::BLOCK) {
		std::fprintf(stderr, "FAIL test_spares_bounded_by_live_regions: %zu KiB spare beside %zu KiB live\n", Region::spare_bytes() / 1024, Region::live_bytes.load() / 1024);
	}
	other.reset();
	CHECK_TRUE(idle());
}


// A block of its own (an allocation past BLOCK) goes back to the heap; spares are BLOCK bytes each.
void test_oversized_blocks_are_not_kept() {
	CHECK_TRUE(idle());
	auto holder = std::make_unique<Region>();
	fill(*holder, 8);
	auto first = std::make_unique<Region>();
	fill(*first, 1, 3 * Region::BLOCK);
	CHECK_EQ(first->taken(), 3 * Region::BLOCK);
	first.reset();
	CHECK_EQ(Region::spare_bytes(), std::size_t{0});
	holder.reset();
	CHECK_TRUE(idle());
}


// HR_REGION_ONLY names the tests to run (a comma list of their names; all without it).
int main() {
	const std::pair<std::string_view, void (*)()> tests[] = {
		{"test_released_blocks_are_reused", test_released_blocks_are_reused},
		{"test_spares_bounded_by_live_regions", test_spares_bounded_by_live_regions},
		{"test_oversized_blocks_are_not_kept", test_oversized_blocks_are_not_kept},
	};
	const std::string only = std::getenv("HR_REGION_ONLY") != nullptr ? std::getenv("HR_REGION_ONLY") : "";
	for (const auto& [name, test] : tests) {
		if (only.empty() || ("," + only + ",").find("," + std::string(name) + ",") != std::string::npos) {
			test();
		}
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
