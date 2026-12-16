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

// A new id is placed among the walk's shards (schema/index.cc): with none, the walk refuses the document rather than
// dividing by zero shards (uuid ids, and text or keyword ids, with or without a sequence number).

#include "test_harness.h"

#include <memory>

#include "database/data.h"
#include "database/handler.h"
#include "database/schema.h"
#include "engine/sync.h"
#include "msgpack.h"
#include "reserved/fields.h"
#include "xapiand_exception.h"

namespace {

// Indexes one object with no shards; a schema change becomes the snapshot.
void index(std::shared_ptr<const MsgPack>& snapshot, const MsgPack& body, size_t seq) {
	Schema schema(snapshot, nullptr, "");
	DatabaseHandler no_shards{Endpoints{}, cluster::unrequested};
	Data data;
	const auto id = body.find(ID_FIELD_NAME) != body.end() ? body.at(ID_FIELD_NAME) : MsgPack();
	(void)engine::sync_wait(schema.index(body, id, no_shards, data, seq));
	if (auto changed = schema.get_modified_schema()) {
		snapshot = changed;
	}
}

void test_uuid_id_needs_a_shard() {
	for (size_t seq : {size_t{1}, size_t{0}}) {
		auto snapshot = Schema::get_initial_schema();
		CHECK_THROW(index(snapshot, MsgPack({{"k", "x"}}), seq), Error);
	}
}

void test_keyword_id_needs_a_shard() {
	auto snapshot = Schema::get_initial_schema();
	index(snapshot, MsgPack({{ID_FIELD_NAME, "a"}, {"k", "x"}}), 1);   // `_id` becomes a keyword
	CHECK_THROW(index(snapshot, MsgPack({{"k", "noid"}}), 1), Error);
	CHECK_THROW(index(snapshot, MsgPack({{"k", "noid"}}), 0), Error);
}

}  // namespace

TEST_MAIN(test_uuid_id_needs_a_shard, test_keyword_id_needs_a_shard)
