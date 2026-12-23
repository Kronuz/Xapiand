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

// A RESTORE acknowledged without its checkpoint across a power loss (docs/design/indexing-pipeline.md, "A RESTORE
// ends without its checkpoint"). The index's files and the group's journal are on faultlab's faultfs; a checkpointed
// slice, then a slice of replaces and new keys acknowledged with no checkpoint, then the power goes and the crash
// keeps durable bytes only. Where the log's sync is durable (F_FULLFSYNC; Linux's fdatasync) every acknowledged
// document is there at its version after the reopen, at ack=quorum and ack=none. macOS's plain mode syncs the log
// with F_BARRIERFSYNC: what survives is the checkpoint and an ordered prefix of the acknowledged writes.

#include "test_harness.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "cluster/groups.h"             // for cluster::Groups
#include "database/flags.h"
#include "database/pool.h"
#include "database/shard.h"
#include "engine/chores.h"
#include "engine/document.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/sync.h"
#include "faultlab/faultfs.h"
#include "pool_support.h"

using namespace std::chrono_literals;

namespace {

namespace fl = kronuz::faultlab;

constexpr std::size_t CHECKPOINTED = 200;   // slice A: written, then checkpointed
constexpr std::size_t REPLACED = 50;        // slice B: A's first 50 again, at version 2
constexpr std::size_t ADDED = 200;          // slice B: new keys

std::string key_of(std::size_t i) { return "Kc" + std::to_string(i); }

engine::Document make(const std::string& key, const std::string& data) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data);
	return doc;
}

// One device: the index's files in "index", the journal in "journal", both directories durable.
std::unique_ptr<fl::filesystem> device(fl::flush_mode mode, fl::sync_platform platform) {
	auto fs = std::make_unique<fl::filesystem>();
	fs->set_flush_mode(mode, platform);
	fs->make_directory("index");
	fs->make_directory("journal");
	fl::io(*fs, "").sync_directory();
	return fs;
}

// A node's journal host and pool on `fs`.
struct Node {
	cluster::Groups groups;
	DatabasePool pool{control_loop(), 8};

	Node(fl::filesystem& fs, const std::string& journal) : groups(journal, 1, engine::strata::posix_io_options()) {
		groups.set_journal_io(std::make_shared<fl::io>(fs, "journal"));
		pool.set_groups(groups);
		pool.set_index_io([&fs](const std::string& path) -> std::unique_ptr<kronuz::journal::IO> {
			std::filesystem::create_directories(path);
			return std::make_unique<fl::io>(fs, "index");
		});
	}
	~Node() {
		pool.finish();
		(void)pool.join();
	}
};

// The writes of one RESTORE slice after another, in input order, until all are answered.
void restore(Shard& shard, std::vector<SliceWrite>& writes) {
	std::size_t at = 0;
	std::unordered_set<std::string> missed;
	while (at < writes.size()) {
		engine::sync_wait(shard.apply_slice(engine::inline_chores(), writes, at, std::chrono::seconds(10), missed));
	}
	for (const auto& w : writes) {
		CHECK_FALSE(w.error);
		CHECK_FALSE(w.missed);
	}
}

struct Expected {
	std::string data;
	unsigned version;
};

// Writes A, checkpoints it, writes B with no checkpoint, then cuts the power; reopens and reads every key. Returns
// how many of B's writes survived, and checks they are a prefix of B's input order, each at its version.
std::size_t power_cut(const char* name, fl::flush_mode mode, fl::sync_platform platform, bool ack_none) {
	std::fprintf(stderr, "%s, %s\n", name, ack_none ? "ack=none" : "ack=quorum");
	const std::string path = std::string("restructure_crash_") + name + (ack_none ? "_none" : "_quorum") + ".db";
	const std::string journal = path + ".journal";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	auto fs = device(mode, platform);
	// The RESTORE's own flags with the autocommit off: the window before the autocommit runs.
	const int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_RESTORE | DB_DISABLE_AUTOCOMMIT | (ack_none ? DB_ACK_NONE : 0);
	std::vector<Expected> expected(CHECKPOINTED + ADDED);
	std::vector<std::size_t> b_keys;   // B's writes' keys, in input order
	{
		Node node(*fs, journal);
		Shard shard(pin_index(node.pool, path, flags), flags);
		engine::sync_wait(shard.ready());
		std::vector<SliceWrite> a(CHECKPOINTED);
		for (std::size_t i = 0; i < CHECKPOINTED; ++i) {
			a[i].idx = i;
			a[i].term = key_of(i);
			a[i].doc = make(a[i].term, "a " + std::to_string(i));
			expected[i] = {"a " + std::to_string(i), 1};
		}
		restore(shard, a);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		std::vector<SliceWrite> b(REPLACED + ADDED);
		for (std::size_t j = 0; j < b.size(); ++j) {
			const auto i = j < REPLACED ? j : CHECKPOINTED + (j - REPLACED);
			b[j].idx = j;
			b[j].term = key_of(i);
			b[j].shard_did = j < REPLACED ? a[i].info.did : 0;
			b[j].doc = make(b[j].term, "b " + std::to_string(i));
			b_keys.push_back(i);
		}
		restore(shard, b);   // acknowledged: placed (ack=none) or applied (ack=quorum), never checkpointed
		fs->power_off_after(0);   // the power goes: the close's checkpoint and syncs fail
	}
	fs->crash(1, {fl::epoch_pick::none, fl::name_pick::durable, fl::size_pick::durable, fl::sector_pick::old});
	fs->power_on();
	std::size_t survived = 0;
	bool cut = false;   // a B write was lost: none after it may survive
	{
		Node node(*fs, journal);
		Shard shard(pin_index(node.pool, path, DB_OPEN), DB_OPEN);
		const auto read = [&](std::size_t i) -> std::optional<Expected> {
			const auto did = engine::sync_wait(shard.written_key(key_of(i)));
			if (did == 0) {
				return std::nullopt;
			}
			const auto view = engine::sync_wait(shard.get_view(did));
			return Expected{std::string(view->data()), static_cast<unsigned>(view->version())};
		};
		for (std::size_t i = 0; i < CHECKPOINTED; ++i) {   // the checkpoint survives whole
			const auto got = read(i);
			CHECK_TRUE(got.has_value());
			if (got && i >= REPLACED) {
				CHECK_EQ(got->data, expected[i].data);
				CHECK_EQ(got->version, 1u);
			}
		}
		for (const auto i : b_keys) {
			const auto got = read(i);
			const bool there = got && got->data == "b " + std::to_string(i);
			if (there) {
				CHECK_FALSE(cut);   // an ordered prefix
				CHECK_EQ(got->version, i < REPLACED ? 2u : 1u);
				++survived;
			} else {
				cut = true;
				if (got) {   // a lost replace leaves the checkpointed version
					CHECK_EQ(got->data, "a " + std::to_string(i));
					CHECK_EQ(got->version, 1u);
				}
			}
		}
	}
	std::fprintf(stderr, "  %zu of %zu acknowledged writes past the checkpoint survived\n", survived, b_keys.size());
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	return survived;
}

// Where the log's sync is durable, a RESTORE's acknowledged writes need no checkpoint: all survive.
void test_acknowledged_writes_survive_a_power_loss() {
	const std::size_t all = REPLACED + ADDED;
	for (const bool none : {false, true}) {
		CHECK_EQ(power_cut("full", fl::flush_mode::full, fl::sync_platform::macos, none), all);
		CHECK_EQ(power_cut("linux", fl::flush_mode::plain, fl::sync_platform::linux_kernel, none), all);
	}
}

// macOS plain: the log's F_BARRIERFSYNC orders but does not flush, so a power loss keeps a prefix (checked inside);
// the count is reported, not required.
void test_plain_macos_keeps_an_ordered_prefix() {
	for (const bool none : {false, true}) {
		(void)power_cut("plain_macos", fl::flush_mode::plain, fl::sync_platform::macos, none);
	}
}

}  // namespace

int main(int argc, char** argv) {
	const std::string filter = argc > 1 ? argv[1] : "";
	if (std::string("survive").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "survive\n");
		test_acknowledged_writes_survive_a_power_loss();
	}
	if (std::string("prefix").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "prefix\n");
		test_plain_macos_keeps_an_ordered_prefix();
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
