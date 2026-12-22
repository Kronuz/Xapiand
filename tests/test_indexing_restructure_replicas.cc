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

// A settings record's version (index_resolver_lru.cc): its `_version`, else the version slot. A record without
// `_version` (D203 O1) must still give its shard the slot's version, or save_shards writes without its check.

#include "test_harness.h"

#include <string>
#include <vector>

#include "database/utils.h"        // for UNKNOWN_REVISION
#include "endpoint.h"
#include "index_resolver_lru.h"
#include "msgpack.h"
#include "reserved/fields.h"
#include "serialize.h"
#include "xapiand_exception.h"

namespace {

const Endpoint endpoint(".xapiand/indexes");

MsgPack shard_record(bool with_version) {
	MsgPack obj({{"shards", MsgPack({"node1", "node2"})}});
	if (with_version) {
		obj[VERSION_FIELD_NAME] = 3;
	}
	return obj;
}

void test_shard_version_from_record() {
	auto shard = load_replicas(endpoint, shard_record(true), Serialize::version(7));
	CHECK_EQ(shard.version, 3u);
	CHECK(shard.nodes == std::vector<std::string>({"node1", "node2"}));
}

void test_shard_version_from_slot() {
	auto shard = load_replicas(endpoint, shard_record(false), Serialize::version(7));
	CHECK_NE(shard.version, UNKNOWN_REVISION);
	CHECK_EQ(shard.version, 7u);
	CHECK(shard.nodes == std::vector<std::string>({"node1", "node2"}));
}

void test_no_version_is_an_inconsistency() {
	CHECK_THROW(load_replicas(endpoint, shard_record(false), ""), Error);
	CHECK_THROW(settings_version(endpoint, MsgPack({{VERSION_FIELD_NAME, "x"}}), Serialize::version(7)), Error);
	CHECK_EQ(settings_version(endpoint, MsgPack::MAP(), Serialize::version(9)), 9u);
}

}  // namespace

TEST_MAIN(test_shard_version_from_record, test_shard_version_from_slot, test_no_version_is_an_inconsistency)
