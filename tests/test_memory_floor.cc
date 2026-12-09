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

// The heap a prepared document holds (docs/perf/memory-floor.md): a load holds thousands at once, so a small
// document's bytes stay near its content's, whatever a long article needs.

#include "test_harness.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "engine/document.h"
#include "engine/strata/document.h"

namespace {

// Live heap bytes, as requested from this binary's global allocation functions. Under a sanitizer whose
// runtime keeps its own operator new (TSan) these stay 0, and the bounds below hold trivially.
std::atomic<std::size_t> live_bytes{0};

constexpr std::size_t header = 16;

}  // namespace

void*
operator new(std::size_t size)
{
	auto* raw = static_cast<unsigned char*>(std::malloc(size + header));
	if (raw == nullptr) {
		throw std::bad_alloc();
	}
	std::memcpy(raw, &size, sizeof(size));
	live_bytes.fetch_add(size, std::memory_order_relaxed);
	return raw + header;
}

void
operator delete(void* ptr) noexcept
{
	if (ptr == nullptr) {
		return;
	}
	auto* raw = static_cast<unsigned char*>(ptr) - header;
	std::size_t size;
	std::memcpy(&size, raw, sizeof(size));
	live_bytes.fetch_sub(size, std::memory_order_relaxed);
	std::free(raw);
}

void
operator delete(void* ptr, std::size_t) noexcept
{
	operator delete(ptr);
}

namespace {

using engine::Field;
using engine::FieldKind;
using engine::strata::StrataDocument;

// A C-logs line as the schema indexes it: six short keyword fields, a ten-word message with positions, a key,
// three values and 135 bytes of stored data.
template <typename Add>
void
build_log_line(Add&& add, engine::Document::Native& native)
{
	static const char* const keywords[][2] = {
		{"Khost", "web-07"}, {"Klevel", "info"}, {"Kmethod", "GET"}, {"Kstatus", "200"}, {"Kservice", "api"},
		{"Kregion", "us-east"},
	};
	for (const auto& [field, term] : keywords) {
		add(field, FieldKind::terms, term, 0);
	}
	static const char* const words[] = {"request", "served", "from", "cache", "after", "upstream", "timeout", "on", "shard", "nine"};
	engine::termpos position = 1;
	for (const auto* word : words) {
		add("Smessage", FieldKind::text, word, position++);
	}
	native.set_key("Qline-000042");
	native.add_value(0, "1733700000");
	native.add_value(1, "200");
	native.add_value(2, "web-07");
	native.set_data(std::string(135, 'd'));
}

// The heap bytes a StrataDocument holds for one log line. The fixed first reservations (192 terms, 1 KiB of term
// bytes, 64 fields, 128 positions) held 11 KiB here; sized by growth it holds about 2.
void
test_log_line_strata_bytes()
{
	const auto before = live_bytes.load();
	auto native = engine::strata::new_native();
	std::vector<Field> fields;
	build_log_line(
		[&](const char* name, FieldKind kind, const char* term, engine::termpos position) {
			std::size_t id = 0;
			while (id < fields.size() && fields[id].name != name) {
				++id;
			}
			if (id == fields.size()) {
				fields.push_back(Field{name, kind, static_cast<std::uint32_t>(id)});
			}
			if (position != 0) {
				native->add_posting(fields[id], term, position, 1);
			} else {
				native->add_term(fields[id], term, 1);
			}
		},
		*native);
	const auto held = live_bytes.load() - before - fields.capacity() * sizeof(Field);
	std::printf("  a log line's StrataDocument holds %zu bytes\n", held);
	CHECK_LE(held, std::size_t{4096});

	// The bytes bound nothing away: the document reads back as built.
	const auto& doc = static_cast<const StrataDocument&>(*native);
	CHECK_EQ(doc.fields().size(), 7u);
	CHECK_EQ(doc.terms().size(), 16u);
	CHECK_EQ(doc.positions_of(*doc.find_term("Smessage", "shard")).size(), 1u);
	CHECK_EQ(doc.find_term("Kstatus", "200")->wdf, 1u);
	CHECK_EQ(doc.get_value(1), "200");
	CHECK_EQ(doc.data().size(), 135u);
}

}  // namespace

TEST_MAIN(test_log_line_strata_bytes)
