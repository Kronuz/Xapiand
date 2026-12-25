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

// Unit tests for the engine seam's Document: the calls build the terms, values and data they
// describe (checked against a model), and the serialized form reads back as the same document.

#include "test_harness.h"

#include <cstdint>
#include <map>
#include <memory_resource>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/document.h"
#include "engine/strata/document.h"

namespace {

using engine::strata::DocTerm;
using engine::strata::StrataDocument;

const StrataDocument& strata_of(const engine::Document& doc) {
	return static_cast<const StrataDocument&>(doc.native());
}

bool same(const engine::Document& a, const engine::Document& b) {
	return a.serialize() == b.serialize();
}

// The within-document frequency of a term of the field "f", 0 when the document has no such term.
engine::termcount wdf_of(const engine::Document& doc, const std::string& name) {
	const auto* term = strata_of(doc).find_term("f", name);
	return term ? term->wdf : 0;
}

std::size_t positions_of(const engine::Document& doc, const std::string& name) {
	const auto& native = strata_of(doc);
	const auto* term = native.find_term("f", name);
	return term ? native.positions_of(*term).size() : 0;
}

// A small deterministic generator, so a failure reproduces.
struct Lcg {
	std::uint64_t state;
	std::uint32_t next(std::uint32_t bound) {
		state = state * 6364136223846793005ULL + 1442695040888963407ULL;
		return static_cast<std::uint32_t>((state >> 33) % bound);
	}
};

}  // namespace

static void test_values() {
	engine::Document doc;
	CHECK_EQ(doc.get_value(5), "");
	doc.add_value(5, "x");
	CHECK_EQ(doc.get_value(5), "x");
	doc.add_value(5, "y");  // replaces
	CHECK_EQ(doc.get_value(5), "y");
	doc.add_value(5, "");  // removes
	CHECK_EQ(doc.get_value(5), "");
	CHECK_TRUE(doc.serialize() == engine::Document().serialize());
}

static void test_terms() {
	engine::Document doc;
	doc.add_term(doc.field("f"), "a", 2);
	doc.add_term(doc.field("f"), "a", 3);
	CHECK_EQ(wdf_of(doc, "a"), 5u);
	doc.add_boolean_term(doc.field("f"), "a");  // keeps the frequency
	CHECK_EQ(wdf_of(doc, "a"), 5u);
	doc.add_boolean_term(doc.field("f"), "b");
	CHECK_EQ(wdf_of(doc, "b"), 0u);
	CHECK_EQ(positions_of(doc, "b"), 0u);
	CHECK_TRUE(strata_of(doc).find_term("f", "b") != nullptr);
	CHECK_TRUE(strata_of(doc).find_term("f", "absent") == nullptr);
	doc.add_posting(doc.field("f"), "c", 7, 2);
	doc.add_posting(doc.field("f"), "c", 7, 1);  // the same position once, the frequency twice
	doc.add_posting(doc.field("f"), "c", 3, 0);
	CHECK_EQ(wdf_of(doc, "c"), 3u);
	CHECK_EQ(positions_of(doc, "c"), 2u);
	const auto positions = strata_of(doc).positions_of(*strata_of(doc).find_term("f", "c"));
	CHECK_TRUE((positions == std::vector<engine::termpos>{3, 7}));
}

// Document::terms: every term once, in arrival order, with its field, frequency and positions; the key is not a term.
static void test_terms_sink() {
	engine::Document doc;
	doc.set_key("Qk");
	doc.add_posting(doc.field("g", engine::FieldKind::text), "x", 9);
	doc.add_term(doc.field("f"), "a", 2);
	doc.add_posting(doc.field("g", engine::FieldKind::text), "x", 4, 2);
	doc.add_boolean_term(doc.field("f"), "b");
	doc.add_term(doc.field(engine::KEY_FIELD), "Qk", 1);
	struct Seen {
		std::string field, term;
		engine::termcount wdf;
		std::vector<engine::termpos> positions;
		bool operator==(const Seen&) const = default;
	};
	std::vector<Seen> seen;
	doc.terms([&](std::string_view field, std::string_view term, engine::termcount wdf, std::span<const engine::termpos> positions) {
		seen.push_back({std::string(field), std::string(term), wdf, {positions.begin(), positions.end()}});
	});
	const std::vector<Seen> expected = {
		{"g", "x", 3, {4, 9}},
		{"f", "a", 2, {}},
		{"f", "b", 0, {}},
	};
	CHECK_TRUE(seen == expected);
	CHECK_EQ(seen.size(), 3u);

	// A document read back from its serialized form gives the same terms.
	std::vector<Seen> again;
	engine::Document::unserialize(doc.serialize()).terms([&](std::string_view field, std::string_view term, engine::termcount wdf, std::span<const engine::termpos> positions) {
		again.push_back({std::string(field), std::string(term), wdf, {positions.begin(), positions.end()}});
	});
	CHECK_TRUE(again == expected);
}

// Random calls against a model of what they mean; then the serialized form reads back the same.
static void test_matches_model() {
	struct Term {
		engine::termcount wdf = 0;
		std::set<engine::termpos> positions;
	};
	for (std::uint64_t seed = 1; seed <= 200; ++seed) {
		Lcg rng{seed};
		engine::Document doc;
		std::map<std::string, Term> terms;
		std::map<engine::valueno, std::string> values;
		std::string data;
		const int ops = 1 + static_cast<int>(rng.next(40));
		for (int i = 0; i < ops; ++i) {
			const std::string term = "t" + std::to_string(rng.next(8));
			const auto n = rng.next(6);
			if (n == 0) {
				const auto wdf = rng.next(4);
				doc.add_term(doc.field("f"), term, wdf);
				terms[term].wdf += wdf;
			} else if (n == 1) {
				doc.add_boolean_term(doc.field("f"), term);
				terms[term];
			} else if (n == 2) {
				const auto pos = 1 + rng.next(6);
				const auto wdf = rng.next(3);
				doc.add_posting(doc.field("f"), term, pos, wdf);
				terms[term].wdf += wdf;
				terms[term].positions.insert(pos);
			} else if (n == 3) {
				const auto slot = rng.next(5);
				const std::string value = rng.next(3) == 0 ? std::string() : "v" + std::to_string(rng.next(100));
				doc.add_value(slot, value);
				if (value.empty()) {
					values.erase(slot);
				} else {
					values[slot] = value;
				}
			} else if (n == 4) {
				data = "d" + std::to_string(rng.next(100));
				doc.set_data(data);
			}
		}

		const auto check = [&](const engine::Document& d) {
			const auto& native = strata_of(d);
			CHECK_EQ(native.terms().size(), terms.size());
			for (const auto& [name, term] : terms) {
				CHECK_EQ(wdf_of(d, name), term.wdf);
				const auto* found = native.find_term("f", name);
				CHECK_TRUE(found != nullptr);
				if (found) {
					const auto positions = native.positions_of(*found);
					CHECK_TRUE((std::set<engine::termpos>(positions.begin(), positions.end()) == term.positions));
				}
			}
			std::map<engine::valueno, std::string> held;   // the flat values, sorted by slot, as the model's map
			for (const auto& value : native.values()) {
				held.emplace(value.slot, value.bytes);
			}
			CHECK_EQ(held.size(), native.values().size());
			CHECK_TRUE(held == values);
			CHECK_EQ(d.get_data(), data);
		};
		check(doc);

		// And back: the stored form reads as the same document.
		const auto bytes = doc.serialize();
		const auto back = engine::Document::unserialize(bytes);
		check(back);
		CHECK_EQ(back.serialize(), bytes);
		CHECK_TRUE(same(back, doc));
	}
}

// A resource that counts what it hands out, over the heap.
class CountingResource final : public std::pmr::memory_resource {
public:
	std::size_t allocations = 0;

private:
	void* do_allocate(std::size_t bytes, std::size_t align) override {
		++allocations;
		return std::pmr::new_delete_resource()->allocate(bytes, align);
	}
	void do_deallocate(void* p, std::size_t bytes, std::size_t align) override {
		std::pmr::new_delete_resource()->deallocate(p, bytes, align);
	}
	bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};

// Field names and value bytes past the short-string buffer live in the document's resource, built and copied
// (docs/design/indexing-allocations.md, S5): nothing of the document reaches the default resource.
static void test_names_and_values_in_the_resource() {
	const std::string name(40, 'n');
	const std::string value(40, 'v');
	CountingResource defaults, built, copied;
	auto* previous = std::pmr::set_default_resource(&defaults);
	{
		engine::Document doc(&built);
		doc.add_term(doc.field(name), "a", 1);
		doc.add_value(5, value);
		doc.add_value(3, value + "3");
		doc.add_value(4, value + "4");  // an insert in the middle moves values within the resource
		engine::Document copy(doc, &copied);
		const auto& native = strata_of(copy);
		CHECK_EQ(native.fields().size(), 1u);
		CHECK_EQ(std::string_view(native.fields()[0].name), std::string_view(name));
		CHECK_TRUE(native.fields()[0].name.get_allocator().resource() == &copied);
		CHECK_EQ(native.values().size(), 3u);
		for (const auto& v : native.values()) {
			CHECK_TRUE(v.bytes.get_allocator().resource() == &copied);
		}
		CHECK_TRUE(strata_of(doc).fields()[0].name.get_allocator().resource() == &built);
		CHECK_EQ(copy.get_value(4), value + "4");
		CHECK_TRUE(same(doc, copy));
	}
	std::pmr::set_default_resource(previous);
	CHECK_EQ(defaults.allocations, 0u);
	CHECK_TRUE(built.allocations > 0);
	CHECK_TRUE(copied.allocations > 0);
}

TEST_MAIN(test_values, test_terms, test_terms_sink, test_matches_model, test_names_and_values_in_the_resource)
