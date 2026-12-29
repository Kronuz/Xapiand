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
#include <utility>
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

// The heap bytes a StrataDocument holds for one log line built through its own calls, as Document hands them.
std::size_t
native_log_line_bytes()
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
	return live_bytes.load() - before - fields.capacity() * sizeof(Field);
}

// The heap bytes a StrataDocument holds for one log line. The fixed first reservations (192 terms, 1 KiB of term
// bytes, 64 fields, 128 positions) held 11 KiB here; sized by growth it holds about 2.
void
test_log_line_strata_bytes()
{
	const auto held = native_log_line_bytes();
	std::printf("  a log line's StrataDocument holds %zu bytes\n", held);
	CHECK_LE(held, std::size_t{4096});

	// held_bytes() counts what the document holds, byte for byte (with live bytes counted: not under TSan).
	{
		std::vector<Field> named;
		named.reserve(16);
		const auto before = live_bytes.load();
		auto counted = engine::strata::new_native();
		build_log_line(
			[&](const char* name, FieldKind kind, const char* term, engine::termpos position) {
				std::size_t id = 0;
				while (id < named.size() && named[id].name != name) {
					++id;
				}
				if (id == named.size()) {
					named.push_back(Field{name, kind, static_cast<std::uint32_t>(id)});
				}
				if (position != 0) {
					counted->add_posting(named[id], term, position, 1);
				} else {
					counted->add_term(named[id], term, 1);
				}
			},
			*counted);
		const auto live = live_bytes.load() - before;
		std::printf("  its held_bytes() %zu, live %zu\n", counted->held_bytes(), live);
		CHECK_TRUE(live == 0 || counted->held_bytes() == live);
		CHECK_GE(counted->held_bytes(), sizeof(StrataDocument) + 135);
	}

	// The document reads back as built.
	auto native = engine::strata::new_native();
	std::vector<Field> fields;
	build_log_line(
		[&](const char* name, FieldKind kind, const char* term, engine::termpos position) {
			fields.push_back(Field{name, kind, static_cast<std::uint32_t>(fields.size())});
			if (position != 0) {
				native->add_posting(fields.back(), term, position, 1);
			} else {
				native->add_term(fields.back(), term, 1);
			}
		},
		*native);
	const auto& doc = static_cast<const StrataDocument&>(*native);
	CHECK_EQ(doc.fields().size(), 7u);
	CHECK_EQ(doc.terms().size(), 16u);
	CHECK_EQ(doc.positions_of(*doc.find_term("Smessage", "shard")).size(), 1u);
	CHECK_EQ(doc.find_term("Kstatus", "200")->wdf, 1u);
	CHECK_EQ(doc.get_value(1), "200");
	CHECK_EQ(doc.data().size(), 135u);
}


// The heap bytes Document's own field table holds for one log line: the document less its native. A deque's first
// block and a hash map's buckets and nodes held about 4.5 KiB here; a flat vector holds the seven fields.
void
test_log_line_field_table_bytes()
{
	const auto before = live_bytes.load();
	engine::Document doc;
	build_log_line(
		[&](const char* name, FieldKind kind, const char* term, engine::termpos position) {
			if (position != 0) {
				doc.add_posting(doc.field(name, kind), term, position, 1);
			} else {
				doc.add_term(doc.field(name, kind), term, 1);
			}
		},
		doc.native());
	const auto whole = live_bytes.load() - before;
	const auto native = native_log_line_bytes();
	std::printf("  a log line's Document holds %zu bytes, %zu of them its native's\n", whole, native);
	CHECK_LE(whole - native, std::size_t{512});
	CHECK_TRUE(whole == 0 || doc.held_bytes() == whole);   // byte for byte, with live bytes counted
	CHECK_GE(doc.held_bytes(), doc.native().held_bytes() + 7 * sizeof(Field));
}

// Field ids are stable and names match exactly, below and past the count where lookups take a table; a later call
// with a wider kind widens the field.
void
test_field_lookup()
{
	engine::Document doc;
	std::vector<engine::FieldRef> refs;
	for (int i = 0; i < 200; ++i) {
		refs.push_back(doc.field("f" + std::to_string(i)));
		for (int j = 0; j <= i; j += 7) {
			CHECK_EQ(doc.field("f" + std::to_string(j)).id, refs[static_cast<std::size_t>(j)].id);
		}
	}
	for (int i = 0; i < 200; ++i) {
		CHECK_EQ(refs[static_cast<std::size_t>(i)].id, static_cast<std::uint32_t>(i));
		CHECK_EQ(doc.field("f" + std::to_string(i)).id, static_cast<std::uint32_t>(i));
	}
	CHECK_EQ(doc.field("f").id, 200u);  // a prefix of every name is a name of its own
	CHECK_EQ(doc.field("f1 ").id, 201u);
	doc.add_term(doc.field("f150", FieldKind::text), "t", 1);
	doc.add_posting(doc.field("f150"), "t", 3, 1);  // a narrower call keeps the wider kind
	doc.add_term(doc.field("f3"), "u", 2);
	const auto& native = static_cast<const StrataDocument&>(doc.native());
	CHECK_TRUE(native.field("f150")->kind == FieldKind::text);
	CHECK_TRUE(native.field("f3")->kind == FieldKind::terms);
	CHECK_EQ(native.positions_of(*native.find_term("f150", "t")).size(), 1u);
	CHECK_EQ(native.find_term("f3", "u")->wdf, 2u);
	auto moved = std::move(doc);
	CHECK_EQ(moved.field("f199").id, 199u);
	CHECK_EQ(moved.field("f202").id, 202u);
}

}  // namespace

TEST_MAIN(test_log_line_strata_bytes, test_log_line_field_table_bytes, test_field_lookup)
