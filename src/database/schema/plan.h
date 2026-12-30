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

// The field plan (docs/design/indexing-pipeline.md, S2): a schema snapshot's typed root fields, each specification
// completed once, read-only, and shared by every thread that indexes against the snapshot. The walk reads it as its
// per-field memo (Schema::index_memo).

#pragma once

#include <string>                                 // for std::string
#include <string_view>                            // for std::string_view
#include <unordered_map>                          // for std::unordered_map
#include <vector>                                 // for std::vector

#include "database/schema.h"                      // for specification_t, SchemaCache


// One root field of the plan: what the walk reaches at the field, completed.
struct FieldPlan {
	std::string name;
	std::vector<specification_t> emit;   // index_item runs under each: one per partial index specification
	FieldType type = FieldType::empty;
	bool store = false;
};


// A snapshot's plan, cached in its root's data slot.
struct IndexPlan : SchemaCache {
	std::vector<FieldPlan> fields;
	std::unordered_map<std::string_view, const FieldPlan*> by_name;   // views into fields' names

	specification_t root_spc;                     // the root's specification, fed from the snapshot
	required_spc_t spc_id;                        // get_data_id() on the snapshot
	bool usable = false;                          // the root is one whose fields the memo can take

	IndexPlan() : SchemaCache(Kind::plan) { }

	const FieldPlan* find(std::string_view name) const {
		auto it = by_name.find(name);
		return it == by_name.end() ? nullptr : it->second;
	}
};
