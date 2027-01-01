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

// A stored blob's read while an install's activation renames a staged volume over the replica's own (strata
// install.hh `activate`, docs/mechanisms/blob-volume-replaced.md): the read answers the record's bytes, never
// completion's "singly linked regular inode" refusal of the inode the rename took the name from.

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <string>
#include <thread>

#include "completion/posix.h"           // for kronuz::journal::PosixIO
#include "database/data.h"              // for Locator
#include "database/shard_group.h"       // for read_stored, volume_name
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options

namespace {

constexpr std::size_t RECORD = 4096;

std::string record() {
	std::string out(RECORD, '\0');
	for (std::size_t i = 0; i < out.size(); ++i) {
		out[i] = static_cast<char>((i * 131 + i / 7) & 0xff);
	}
	return out;
}

void put(kronuz::journal::IO& io, const std::string& name, const std::string& bytes) {
	auto file = io.create_exclusive(name);
	for (std::size_t at = 0; at < bytes.size();) {
		at += file->write_at(at, std::string_view(bytes).substr(at));
	}
}

// The activation's step, repeated: a staged copy (`ia.` and the set's name) holding the replica's bytes replaces
// `app.vol-1` by rename, the old inode losing its only name, while reads by name run beside it.
void test_read_while_activation_replaces_the_volume() {
	const std::filesystem::path dir = "blob_replaced.db";
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
	const auto bytes = record();
	const auto live = "app." + volume_name(1);
	const auto staged = "ia." + volume_name(1);
	put(io, live, bytes);

	std::atomic<bool> stop{false};
	std::atomic<std::uint64_t> replaced{0};
	std::thread activation([&] {
		while (!stop.load(std::memory_order_relaxed)) {
			put(io, staged, bytes);
			io.replace(staged, live);
			replaced.fetch_add(1, std::memory_order_relaxed);
		}
	});

	// Reads until 200 replacements ran under them and at least 20000 reads did, or 5 s pass.
	std::uint64_t reads = 0, wrong = 0;
	std::map<std::string, std::uint64_t> refused;
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while ((reads < 20000 || replaced.load() < 200) && std::chrono::steady_clock::now() < until) {
		++reads;
		try {
			if (read_stored(io, static_cast<std::uint8_t>(Locator::Type::stored), 1, 0, RECORD) != bytes) {
				++wrong;
			}
		} catch (const std::exception& exc) {
			++refused[exc.what()];
		}
	}
	stop.store(true);
	activation.join();

	std::uint64_t refusals = 0;
	for (const auto& [what, n] : refused) {
		std::fprintf(stderr, "  %llu reads refused: %s\n", static_cast<unsigned long long>(n), what.c_str());
		refusals += n;
	}
	std::printf("%llu reads under %llu replacements: %llu refused, %llu wrong\n", static_cast<unsigned long long>(reads),
		static_cast<unsigned long long>(replaced.load()), static_cast<unsigned long long>(refusals),
		static_cast<unsigned long long>(wrong));
	CHECK_GE(replaced.load(), 200u);
	CHECK_EQ(refusals, 0u);
	CHECK_EQ(wrong, 0u);
	std::filesystem::remove_all(dir);
}

}  // namespace

TEST_MAIN(test_read_while_activation_replaces_the_volume)
