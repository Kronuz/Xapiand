/*
 * Copyright © 2027 Germán Méndez Bravo (Kronuz)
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

// Id routing is frozen for the major (docs/design/compatibility.md, F9): each raw id names a key, each key a
// bucket, each bucket a shard. The literals come from an independent FNV-1a and the Python client's sortable
// codec, never from this code, so a change to the hash, the prefix, the modulo, numeric_id or a pin fails here.

#include "test_harness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "cast.h"
#include "database/handler.h"
#include "database/schema.h"
#include "database/utils.h"
#include "msgpack.h"
#include "serialize.h"
#include "xapiand_exception.h"

namespace {

constexpr std::array<std::size_t, 5> SHARD_COUNTS = { 1, 2, 3, 5, 1024 };

struct Vector {
	std::string_view raw;      // the id as a client names it
	std::string_view key;      // its serialized key: the type character, then the id's bytes
	std::uint64_t numeric;     // numeric_id(key)
	std::size_t bucket;        // id_bucket(key)
	std::array<std::size_t, SHARD_COUNTS.size()> shard;  // bucket_shard(bucket, n) for each of SHARD_COUNTS
};

using namespace std::string_view_literals;

// Numeric keys are 'N' and Kronuz/sortable's bytes; keyword keys are 'K' and the id's bytes.
constexpr Vector VECTORS[] = {
	{ "1", "\x4e\xbe"sv, 1, 0, { 0, 0, 0, 0, 0 } },
	{ "2", "\x4e\xbf"sv, 2, 1, { 0, 1, 1, 1, 1 } },
	{ "7", "\x4e\xc0\xc0"sv, 7, 6, { 0, 0, 0, 1, 6 } },
	{ "1024", "\x4e\xc8"sv, 1024, 1023, { 0, 1, 0, 3, 1023 } },
	{ "1025", "\x4e\xc8\x00\x40"sv, 1025, 0, { 0, 0, 0, 0, 0 } },
	{ "123456789", "\x4e\xd8\xd6\xf3\x45\x40"sv, 123456789, 276, { 0, 0, 0, 1, 276 } },
	{ "4294967296", "\x4e\xde"sv, 4294967296, 1023, { 0, 1, 0, 3, 1023 } },
	{ "9223372036854775807", "\x4e\xfc\xff\xff\xff\xff\xff\xff\xff\xfc"sv, 9223372036854775807ULL, 1022, { 0, 0, 2, 2, 1022 } },
	// Past MAX_NUMERIC_ID, zero, negatives and fractions are placed by hash.
	{ "9223372036854775808", "\x4e\xfd"sv, 0, 401, { 0, 1, 2, 1, 401 } },
	{ "0", "\x4e\x80"sv, 0, 674, { 0, 0, 2, 4, 674 } },
	{ "-1", "\x4e\x41"sv, 0, 533, { 0, 1, 2, 3, 533 } },
	{ "1.5", "\x4e\xbe\x80"sv, 0, 936, { 0, 0, 0, 1, 936 } },
	{ "", "\x4e"sv, 0, 342, { 0, 0, 0, 2, 342 } },   // NEW_NUMERIC_KEY: no bytes after its 'N'
	{ "abc", "\x4b\x61\x62\x63"sv, 0, 91, { 0, 1, 1, 1, 91 } },
	{ "0", "\x4b\x30"sv, 0, 31, { 0, 1, 1, 1, 31 } },
	{ "007", "\x4b\x30\x30\x37"sv, 0, 670, { 0, 0, 1, 0, 670 } },
	{ "user/42", "\x4b\x75\x73\x65\x72\x2f\x34\x32"sv, 0, 145, { 0, 1, 1, 0, 145 } },
	{ "", "\x4b"sv, 0, 469, { 0, 1, 1, 4, 469 } },
};

required_spc_t spc(FieldType type) {
	required_spc_t s;
	s.set_type(type);
	return s;
}

// The key get_prefixed_term_id names for an id in an index whose id type is not set yet.
std::string guessed_key(const MsgPack& id) {
	auto [type, bytes] = Serialize::guess_id(id);
	if (type == FieldType::text) {
		type = FieldType::keyword;
	}
	return document_key(bytes, required_spc_t::get_ctype(type));
}

// The key get_prefixed_term_id names for an id in an index whose id type is `type`: the id cast to it first.
std::string lookup_key(FieldType type, const MsgPack& id) {
	return document_key(Serialize::id(spc(type), Cast::cast(type, id)), required_spc_t::get_ctype(type));
}

// The constants the routing names.
void test_frozen_constants() {
	CHECK_EQ(ID_BUCKETS, std::size_t{1024});
	CHECK_EQ(MAX_NUMERIC_ID, std::uint64_t{9223372036854775807ULL});
	CHECK_EQ(std::string_view(DOCUMENT_ID_TERM_PREFIX), "Q"sv);
	CHECK_EQ(NEW_NUMERIC_KEY, "N"sv);
}

// Raw ids name these keys through each path that builds one.
void test_raw_ids_name_their_keys() {
	CHECK_EQ(numeric_key(1), VECTORS[0].key);
	CHECK_EQ(numeric_key(7), VECTORS[2].key);
	CHECK_EQ(numeric_key(9223372036854775807ULL), VECTORS[7].key);
	CHECK_EQ(numeric_key(9223372036854775808ULL), VECTORS[8].key);
	CHECK_EQ(numeric_key(0), VECTORS[9].key);
	// An integer or positive id field reads text as the JSON number it spells: "7" is 7, and "007", which spells
	// none (JSON has no leading zeros), is refused as the client's error, never read as 7 or as text.
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::positive), MsgPack("7")), 'N'), VECTORS[2].key);
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::integer), MsgPack("7")), 'N'), VECTORS[2].key);
	CHECK_THROW(Serialize::id(spc(FieldType::positive), MsgPack("007")), ClientError);
	CHECK_THROW(Serialize::id(spc(FieldType::integer), MsgPack("007")), ClientError);
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::integer), MsgPack(-1)), 'N'), VECTORS[10].key);
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::floating), MsgPack(1.5)), 'N'), VECTORS[11].key);
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::floating), MsgPack(1.0)), 'N'), VECTORS[0].key);
	// A keyword id field keeps the text: "007" stays three characters.
	CHECK_EQ(document_key(Serialize::id(spc(FieldType::keyword), MsgPack("007")), 'K'), VECTORS[15].key);
	// An index with no id type yet guesses "007" an integer, which spells no JSON number: refused too.
	CHECK_THROW(guessed_key(MsgPack("007")), ClientError);
	// A lookup casts the id first, and a cast reads "007" as 7: the key of 7, though a write of "007" is refused.
	CHECK_EQ(lookup_key(FieldType::positive, MsgPack("007")), VECTORS[2].key);
	CHECK_EQ(lookup_key(FieldType::integer, MsgPack("007")), VECTORS[2].key);
	CHECK_EQ(lookup_key(FieldType::positive, MsgPack("7")), VECTORS[2].key);
	CHECK_EQ(lookup_key(FieldType::keyword, MsgPack("007")), VECTORS[15].key);
	// An index with no id type yet guesses it.
	CHECK_EQ(guessed_key(MsgPack(7)), VECTORS[2].key);
	CHECK_EQ(guessed_key(MsgPack(1024)), VECTORS[3].key);
	CHECK_EQ(guessed_key(MsgPack(-1)), VECTORS[10].key);
	CHECK_EQ(guessed_key(MsgPack("abc")), VECTORS[13].key);
	CHECK_EQ(guessed_key(MsgPack("user/42")), VECTORS[16].key);
}

// The placement hash is FNV-1a 64 of the id term: DOCUMENT_ID_TERM_PREFIX, then the key.
void test_placement_hash() {
	CHECK_EQ(key_placement_hash("\x4b\x61\x62\x63"sv), std::uint64_t{0x8f3b1fe10cd1885bULL});
	CHECK_EQ(key_placement_hash("\x4e\x80"sv), std::uint64_t{0x86520b19f0438aa2ULL});
	CHECK_EQ(key_placement_hash("\x4b"sv), std::uint64_t{0x093f3d07b5cfedd5ULL});
}

// Each key's numeric id, bucket and shard for 1, 2, 3, 5 and 1024 shards.
void test_keys_route_to_their_buckets_and_shards() {
	for (const auto& v : VECTORS) {
		CHECK_EQ(numeric_id(v.key), v.numeric);
		const auto bucket = id_bucket(v.key);
		CHECK_EQ(bucket, v.bucket);
		for (std::size_t i = 0; i < SHARD_COUNTS.size(); ++i) {
			CHECK_EQ(bucket_shard(v.bucket, SHARD_COUNTS[i]), v.shard[i]);
			CHECK_EQ(id_shard(v.key, SHARD_COUNTS[i]), v.shard[i]);
		}
		if (testh::failures != 0) {
			std::fprintf(stderr, "  at raw id \"%.*s\"\n", static_cast<int>(v.raw.size()), v.raw.data());
			return;
		}
	}
}

// A shard issues the smallest id above its counter in a bucket it owns.
void test_automatic_ids_follow_the_buckets() {
	CHECK_EQ(next_auto_id(0, 0, 1), std::uint64_t{1});
	CHECK_EQ(next_auto_id(0, 1, 3), std::uint64_t{2});
	CHECK_EQ(next_auto_id(1023, 2, 5), std::uint64_t{1027});
	CHECK_EQ(next_auto_id(1024, 0, 1024), std::uint64_t{1025});
	CHECK_EQ(next_auto_id(1024, 1023, 1024), std::uint64_t{2048});
	CHECK_EQ(next_auto_id(9223372036854775806ULL, 1022, 1024), std::uint64_t{9223372036854775807ULL});
	CHECK_EQ(next_auto_id(9223372036854775807ULL, 0, 1), std::uint64_t{0});
}


}  // namespace

TEST_MAIN(test_frozen_constants, test_raw_ids_name_their_keys, test_placement_hash, test_keys_route_to_their_buckets_and_shards,
	test_automatic_ids_follow_the_buckets)
