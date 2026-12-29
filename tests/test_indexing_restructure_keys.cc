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


// The walk relies on MsgPack never showing a key twice (its duplicate checks, index.cc): its fill keeps a repeated key
// once, at its first position with its last value, before any iteration reads the map. Checked for a body parsed
// from JSON and one unpacked from MessagePack bytes, iterated fresh and after a lookup.

#include "test_harness.h"

#include <string>
#include <string_view>
#include <vector>

#include "database/utils.h"
#include "msgpack.h"
#include "rapidjson/document.h"

namespace {

std::vector<std::string> keys_of(const MsgPack& object) {
	std::vector<std::string> keys;
	for (auto it = object.begin(); it != object.end(); ++it) {
		keys.push_back(it->str());
	}
	return keys;
}

void check(const MsgPack& object) {
	CHECK(keys_of(object) == std::vector<std::string>({"_id", "pk", "n"}));
	CHECK_EQ(object.at("pk").str(), std::string("b"));
	CHECK_EQ(object.size(), 3u);
}

MsgPack from_json() {
	rapidjson::Document rdoc;
	json_load(rdoc, R"({"_id": 35, "pk": "a", "n": 1, "pk": "b"})");
	return MsgPack(rdoc);
}

// {"_id": 35, "pk": "a", "n": 1, "pk": "b"} as MessagePack bytes.
MsgPack from_bytes() {
	static constexpr char bytes[] = "\x84\xa3_id\x23\xa2pk\xa1" "a\xa1n\x01\xa2pk\xa1" "b";
	return MsgPack::unserialize(std::string_view(bytes, sizeof bytes - 1));
}

void test_fresh_iteration() {
	check(from_json());
	check(from_bytes());
}

void test_after_lookup() {
	auto json = from_json();
	CHECK(json.find("_id") != json.end());
	check(json);
	auto bytes = from_bytes();
	CHECK(bytes.find("_id") != bytes.end());
	check(bytes);
}

}  // namespace

TEST_MAIN(test_fresh_iteration, test_after_lookup)
