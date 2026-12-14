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

// The field plan (docs/design/indexing-pipeline.md, S2): a schema snapshot's typed fields, each specification
// completed once, read-only, and shared by every thread that indexes against the snapshot.

#pragma once

#include <atomic>                                 // for std::atomic
#include <cstddef>                                // for std::size_t
#include <cstdint>                                // for std::uint32_t
#include <string>                                 // for std::string
#include <string_view>                            // for std::string_view
#include <unordered_map>                          // for std::unordered_map
#include <unordered_set>                          // for std::unordered_set
#include <vector>                                 // for std::vector

#include "database/schema.h"                      // for specification_t, SchemaCache


// One field of the plan: the specification the general walk reaches at the field, completed.
struct FieldPlan {
	std::string name;
	specification_t spc;
	std::vector<specification_t> emit;   // index_item runs under each: one per partial index specification
	FieldType type = FieldType::empty;
	bool store = false;
};


// A snapshot's plan, cached in its root's data slot.
struct IndexPlan : SchemaCache {
	std::vector<FieldPlan> fields;
	std::unordered_map<std::string_view, const FieldPlan*> by_name;   // views into fields' names
	const FieldPlan* id = nullptr;
	const FieldPlan* version = nullptr;

	specification_t root;                        // the root's specification, fed, as the general walk starts
	std::unordered_set<std::string> root_ignored;
	required_spc_t spc_id;                        // get_data_id() on the snapshot
	bool usable = false;                          // the root is one the plan walk can take documents of
	mutable std::atomic<std::uint32_t> doc_fields{0};   // the most engine fields a planned document declared

	IndexPlan() : SchemaCache(Kind::plan) { }

	const FieldPlan* find(std::string_view name) const {
		auto it = by_name.find(name);
		return it == by_name.end() ? nullptr : it->second;
	}

	bool ignored(std::string_view name) const {
		return !root_ignored.empty() && root_ignored.count(std::string(name)) != 0;
	}
};
