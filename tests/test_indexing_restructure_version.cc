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

// D203 O1: the stored record never carries `_version`; reads, dumps and exports inject it from DB_SLOT_VERSION. Each
// walk is checked by value: the general walk (a document that changes the schema, and one naming `_version` among its
// keys) and the plan walk. The record's keys are the document's, in its order.

#include "test_harness.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "database/data.h"
#include "database/handler.h"
#include "database/schema.h"
#include "engine/sync.h"
#include "msgpack.h"
#include "reserved/fields.h"

namespace {

std::vector<std::string> keys_of(const MsgPack& record) {
	std::vector<std::string> keys;
	if (record.is_map()) {
		for (const auto& key : record) {
			keys.push_back(key.str());
		}
	}
	return keys;
}

struct Walked {
	std::vector<std::string> keys;
	bool planned = false;
	bool changed = false;
};

// Indexes one object on the snapshot, which takes the schema its walk leaves.
Walked index(std::shared_ptr<const MsgPack>& snapshot, const MsgPack& body) {
	Schema schema(snapshot, nullptr, "");
	DatabaseHandler placement;
	Data data;
	const auto id = body.find(ID_FIELD_NAME) != body.end() ? body.at(ID_FIELD_NAME) : MsgPack();
	const auto planned_before = Schema::walk_counts().plan;
	auto prepared = engine::sync_wait(schema.index(body, id, placement, data, 1));
	Walked walked;
	walked.keys = keys_of(std::get<2>(prepared));
	walked.planned = Schema::walk_counts().plan != planned_before;
	if (auto changed = schema.get_modified_schema()) {
		snapshot = changed;
		walked.changed = true;
	}
	return walked;
}

using Keys = std::vector<std::string>;

void test_record_has_no_version() {
	auto snapshot = Schema::get_initial_schema();
	{
		Schema writer(snapshot, nullptr, "");
		writer.write(MsgPack({
			{"name", MsgPack({{"_type", "keyword"}})},
			{"age", MsgPack({{"_type", "integer"}})},
		}));
		if (auto changed = writer.get_modified_schema()) {
			snapshot = changed;
		}
	}

	// The first document adds `_id` and `_version` to the schema: the general walk.
	auto first = index(snapshot, MsgPack({{"name", "a"}, {"age", 1}, {ID_FIELD_NAME, 1}}));
	CHECK(first.changed);
	CHECK(!first.planned);
	CHECK(first.keys == Keys({"name", "age", ID_FIELD_NAME}));

	// The same fields again, in another order: the plan walk.
	auto planned = index(snapshot, MsgPack({{ID_FIELD_NAME, 2}, {"age", 2}, {"name", "b"}}));
	CHECK(planned.planned);
	CHECK(!planned.changed);
	CHECK(planned.keys == Keys({ID_FIELD_NAME, "age", "name"}));

	// `_version` among the keys: a reserved key sends the document down the general walk, which drops it.
	auto named = index(snapshot, MsgPack({{ID_FIELD_NAME, 4}, {VERSION_FIELD_NAME, 7}, {"name", "d"}}));
	CHECK(!named.planned);
	CHECK(named.keys == Keys({ID_FIELD_NAME, "name"}));
	auto named_map = index(snapshot, MsgPack({{VERSION_FIELD_NAME, MsgPack({{"_value", 7}})}, {"name", "e"}, {ID_FIELD_NAME, 5}}));
	CHECK(named_map.keys == Keys({"name", ID_FIELD_NAME}));
}

}  // namespace

TEST_MAIN(test_record_has_no_version)
