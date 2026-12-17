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

#include <cstddef>                                // for std::size_t
#include <cstdint>                                // for std::uint32_t
#include <deque>                                  // for std::deque
#include <string>                                 // for std::string
#include <string_view>                            // for std::string_view
#include <unordered_map>                          // for std::unordered_map
#include <vector>                                 // for std::vector

#include "database/schema.h"                      // for specification_t, SchemaCache


// One field of the plan: the specification the general walk reaches at the field. A typed scalar's is completed and
// emits under `emit`; an object's is as fed, the start of its children's.
struct FieldPlan {
	std::string name;
	specification_t spc;
	std::vector<specification_t> emit;   // index_item runs under each: one per partial index specification
	std::unordered_map<std::string_view, const FieldPlan*> children;   // an object's fields, views into their names
	FieldType type = FieldType::empty;
	bool store = false;
	bool array = false;                  // the schema marks it an array: an array value's items are walked in place

	bool object() const noexcept {
		return type == FieldType::object;
	}

	const FieldPlan* find(std::string_view child) const {
		auto it = children.find(child);
		return it == children.end() ? nullptr : it->second;
	}
};


// A snapshot's plan, cached in its root's data slot.
struct IndexPlan : SchemaCache {
	std::deque<FieldPlan> nodes;                  // every field at any depth; a deque keeps their addresses
	FieldPlan root;                               // the root object: its children are the root's fields
	const FieldPlan* id = nullptr;
	const FieldPlan* version = nullptr;

	required_spc_t spc_id;                        // get_data_id() on the snapshot
	bool usable = false;                          // the root is one the plan walk can take documents of

	IndexPlan() : SchemaCache(Kind::plan) { }
};
