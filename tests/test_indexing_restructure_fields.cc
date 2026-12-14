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


// engine::Document's field table with reserved room: each name declared once keeps its FieldRef, below and above
// the linear-search limit, with and without reserve_fields.

#include "test_harness.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/document.h"

namespace {

void declare_and_find(std::size_t reserve, std::size_t n) {
	engine::Document doc;
	if (reserve != 0) {
		doc.reserve_fields(reserve);
	}
	std::vector<std::uint32_t> ids;
	for (std::size_t i = 0; i < n; ++i) {
		ids.push_back(doc.field("f" + std::to_string(i)).id);
	}
	for (std::size_t i = 0; i < n; ++i) {
		CHECK_EQ(doc.field("f" + std::to_string(i)).id, ids[i]);
		CHECK_EQ(ids[i], static_cast<std::uint32_t>(i));
	}
	CHECK_EQ(doc.field_count(), n);
}

void test_reserved_fields_are_found() {
	for (const std::size_t reserve : {0, 8, 40, 200}) {
		for (const std::size_t n : {1, 10, 16, 17, 40, 100}) {
			declare_and_find(reserve, n);
		}
	}
}

}  // namespace

TEST_MAIN(test_reserved_fields_are_found)
