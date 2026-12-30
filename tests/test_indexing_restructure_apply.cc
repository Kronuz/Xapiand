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

// The group's apply from the log form in place (docs/design/indexing-allocations.md, D4 and S5): a shard group's
// transaction refilled for N entries allocates nothing after its first; the transaction it builds equals the one
// built from the document itself (fill), for small documents and one whose arrays outgrow the storage's first block,
// which the apply then reads (run under ASan for the views' lifetime).

#include "test_harness.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <vector>

#include "completion/posix.h"        // for kronuz::journal::PosixIO
#include "database/command.h"
#include "database/shard_group.h"
#include "database/utils.h"          // for DB_SLOT_VERSION
#include "engine/document.h"
#include "engine/strata/document.h"  // for engine::strata::strata_document
#include "engine/strata/shard.h"     // for engine::strata::append_write, index_options, new_uuid
#include "serialize.h"               // for Serialize::version

// ---- The count: operator new on the counting thread, while `counting` is set.

namespace {

std::atomic<bool> counting{false};
std::atomic<pthread_t> counting_thread{};
std::atomic<std::uint64_t> news{0};

void
count_one() noexcept
{
	if (counting.load(std::memory_order_relaxed) && pthread_equal(pthread_self(), counting_thread.load(std::memory_order_relaxed))) {
		news.fetch_add(1, std::memory_order_relaxed);
	}
}

void*
allocate(std::size_t n)
{
	count_one();
	if (void* p = std::malloc(n == 0 ? 1 : n)) {
		return p;
	}
	throw std::bad_alloc();
}

void*
allocate_aligned(std::size_t n, std::align_val_t align)
{
	count_one();
	void* p = nullptr;
	if (posix_memalign(&p, std::max(sizeof(void*), static_cast<std::size_t>(align)), n == 0 ? 1 : n) != 0) {
		throw std::bad_alloc();
	}
	return p;
}

}  // namespace

void* operator new(std::size_t n) { return allocate(n); }
void* operator new[](std::size_t n) { return allocate(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { try { return allocate(n); } catch (...) { return nullptr; } }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { try { return allocate(n); } catch (...) { return nullptr; } }
void* operator new(std::size_t n, std::align_val_t a) { return allocate_aligned(n, a); }
void* operator new[](std::size_t n, std::align_val_t a) { return allocate_aligned(n, a); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

namespace {

namespace cs = kronuz::consensus;

// An index, its file set and the application over them, in a fresh directory.
struct Replica {
	std::filesystem::path dir;
	std::optional<kronuz::journal::PosixIO> io;
	std::optional<prospect::index> index;
	std::optional<strata::group::file_set> files;
	std::optional<ShardApplication> app;
	ShardGroupState state;
	std::uint64_t at = 0;

	explicit Replica(const char* name) : dir(std::filesystem::current_path() / name) {
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		io.emplace(dir, kronuz::journal::PosixIOOptions{kronuz::journal::FlushMode::plain});
		index.emplace(prospect::index::create(*io, engine::strata::index_options({}), engine::strata::new_uuid()));
		files.emplace(*io);
		app.emplace(*index);
	}
	~Replica() {
		files.reset();
		index.reset();
		io.reset();
		std::filesystem::remove_all(dir);
	}
};

// A document of `terms` terms in a positional field, each at `positions` positions, plus a boolean field and a
// value, stamped at `version` as prepare leaves it.
engine::Document
document(const std::string& key, std::size_t terms, std::size_t positions, engine::rev version)
{
	engine::Document doc;
	doc.set_key(key);
	const auto text = doc.field("text", engine::FieldKind::text);
	const auto tags = doc.field("tags", engine::FieldKind::boolean);
	engine::termpos position = 1;
	for (std::size_t p = 0; p < positions; ++p) {
		for (std::size_t t = 0; t < terms; ++t) {
			doc.add_posting(text, "w" + std::to_string(t), position++);
		}
	}
	doc.add_boolean_term(tags, "K" + key);
	doc.add_value(11, "value of " + key);
	doc.set_data("record of " + key);
	engine::strata::strata_document(doc).stamp(version);
	doc.add_value(DB_SLOT_VERSION, Serialize::version(version));
	return doc;
}

CommandWrite
put(const std::string& key, const engine::Document& doc)
{
	CommandWrite w;
	w.op = CommandOp::replace_key;
	w.key = key;
	w.document.bytes = doc.serialize();
	return w;
}

// The two builders agree on everything but `checked`, which only fill can promise.
void
check_same(const prospect::transaction& logged, const prospect::transaction& filled)
{
	REQUIRE_EQ(logged.ops.size(), filled.ops.size());
	REQUIRE_EQ(logged.fields.size(), filled.fields.size());
	for (std::size_t f = 0; f < logged.fields.size(); ++f) {
		CHECK(logged.fields[f] == filled.fields[f]);
	}
	for (std::size_t i = 0; i < logged.ops.size(); ++i) {
		const auto& a = logged.ops[i];
		const auto& b = filled.ops[i];
		CHECK(a.type == b.type);
		CHECK(a.key == b.key);
		CHECK(a.expected_version == b.expected_version);
		CHECK(a.doc.key == b.doc.key);
		CHECK(a.doc.stored == b.doc.stored);
		CHECK(a.doc.length == b.doc.length);
		REQUIRE_EQ(a.doc.values.size(), b.doc.values.size());
		for (std::size_t v = 0; v < a.doc.values.size(); ++v) {
			CHECK_EQ(a.doc.values[v].slot, b.doc.values[v].slot);
			CHECK(a.doc.values[v].bytes == b.doc.values[v].bytes);
		}
		REQUIRE_EQ(a.doc.fields.size(), b.doc.fields.size());
		for (std::size_t f = 0; f < a.doc.fields.size(); ++f) {
			const auto& x = a.doc.fields[f];
			const auto& y = b.doc.fields[f];
			CHECK(x.field == y.field);
			CHECK_EQ(x.length, y.length);
			REQUIRE_EQ(x.terms.size(), y.terms.size());
			for (std::size_t t = 0; t < x.terms.size(); ++t) {
				CHECK(x.terms[t].term == y.terms[t].term);
				CHECK_EQ(x.terms[t].wdf, y.terms[t].wdf);
				REQUIRE_EQ(x.terms[t].positions.size(), y.terms[t].positions.size());
				for (std::size_t p = 0; p < x.terms[t].positions.size(); ++p) {
					CHECK_EQ(x.terms[t].positions[p], y.terms[t].positions[p]);
				}
			}
		}
	}
}

// A command's transaction from its log form equals fill's from the documents, a small one before and after one whose
// arrays outgrow the storage's first block (4 KiB: 3,000 positions of 4 bytes); the apply then reads it.
void
test_the_log_form_builds_what_fill_builds()
{
	Replica r("indexing_restructure_apply_same");
	std::vector<std::pair<std::string, engine::Document>> docs;
	docs.emplace_back("Ka", document("Ka", 3, 2, 1));
	docs.emplace_back("Kbig", document("Kbig", 300, 10, 1));
	docs.emplace_back("Kb", document("Kb", 2, 3, 1));
	Command command;
	for (const auto& [key, doc] : docs) {
		command.writes.push_back(put(key, doc));
	}
	const auto bytes = encode_entry(command, std::numeric_limits<std::size_t>::max());
	const strata::group::entry e{++r.at, 1, cs::EntryKind::Command, bytes};
	r.app->effects(r.state, e, *r.files);
	prospect::transaction logged;
	REQUIRE(r.app->transaction(r.state, e, logged));
	prospect::transaction filled;
	std::vector<engine::PreparedWrite> prepared(docs.size());
	for (std::size_t i = 0; i < docs.size(); ++i) {
		prepared[i].op = engine::WriteOp::replace_key;
		prepared[i].key = docs[i].first;
		engine::strata::append_write(filled, prepared[i], &engine::strata::strata_document(docs[i].second), r.index->fields());
	}
	check_same(logged, filled);
	CHECK(r.index->apply(logged, {}).result == ::strata::verdict::accepted);
	r.app->advance(r.state, e);
	for (const auto& [key, doc] : docs) {
		const auto stored = r.index->get(key);
		CHECK(stored && *stored == doc.get_data());
	}
}

// N entries of W documents each refill one transaction, as the group's chore does: after the first entry, a fill
// allocates nothing (counted, this thread, Release or not).
void
test_a_refilled_transaction_allocates_nothing()
{
	constexpr std::size_t N = 64, W = 8;
	Replica r("indexing_restructure_apply_count");
	std::vector<std::string> entries;
	for (std::size_t n = 0; n < N; ++n) {
		Command command;
		for (std::size_t w = 0; w < W; ++w) {
			const auto key = "K" + std::to_string(n) + "." + std::to_string(w);
			command.writes.push_back(put(key, document(key, 4 + w, 2, 1)));
		}
		entries.push_back(encode_entry(command, std::numeric_limits<std::size_t>::max()));
	}
	counting_thread.store(pthread_self());
	prospect::transaction t;
	std::uint64_t first = 0, rest = 0;
	for (std::size_t n = 0; n < N; ++n) {
		const strata::group::entry e{++r.at, 1, cs::EntryKind::Command, entries[n]};
		r.app->effects(r.state, e, *r.files);
		t.clear();
		news.store(0);
		counting.store(true);
		const bool wrote = r.app->transaction(r.state, e, t);
		counting.store(false);
		(n == 0 ? first : rest) += news.load();
		REQUIRE(wrote);
		REQUIRE(r.index->apply(t, {}).result == ::strata::verdict::accepted);
		r.app->advance(r.state, e);
	}
	std::printf("  a refilled transaction: %llu allocations at its first entry, %llu over the %zu after (%.3f per document)\n",
		static_cast<unsigned long long>(first), static_cast<unsigned long long>(rest), N - 1, double(rest) / double((N - 1) * W));
	CHECK_EQ(rest, 0u);
	CHECK(r.index->find_key("K63.7").has_value());
}

}  // namespace

TEST_MAIN(test_the_log_form_builds_what_fill_builds, test_a_refilled_transaction_allocates_nothing)
