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

// Xapiand's records read across the major (docs/design/compatibility.md, T1 and T2): each record's fixture, written
// as today's build writes it, reads back whole; a newer version or kind is the named unsupported error (N5, a 501)
// with the bytes unchanged; damage is a named corrupt error. Neither ever reads as an empty record.

#include "test_harness.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

#include "database/data.h"
#include "engine/error.h"
#include "msgpack.h"
#include "server/http_utils.h"

namespace {

using namespace std::string_literals;
using namespace std::string_view_literals;
using engine::errc;

// The kind a parse of `bytes` raises, with its reason in `reason`; errc::internal when it raises none.
errc parse_error(std::string_view bytes, std::string* reason = nullptr) {
	try {
		const Data data{std::string(bytes)};
	} catch (const engine::Error& error) {
		if (reason != nullptr) {
			*reason = error.reason();
		}
		return error.kind;
	}
	return errc::internal;
}

// Version 1 fixtures, byte for byte: header 0x11, each locator's length then its content type's length and bytes,
// its type and place, a zero length, footer 0x15.
constexpr auto MAIN_INPLACE = "\x06\x00\x00\x81\xa1\x61\x01"sv;                    // {"a": 1}, raw msgpack in place
constexpr auto TEXT_STORED = "\x11\x0a" "text/plain" "\x01\x03\xff\x01\x9e\x0c"sv;  // volume 3, offset 4096, size 12

std::string record(std::initializer_list<std::string_view> locators, char header = '\x11') {
	std::string bytes(1, header);
	for (const auto locator : locators) {
		bytes.append(locator);
	}
	bytes.append("\x00\x15"sv);
	return bytes;
}

// The unsupported error is one kind with one status: 501, its reason in the body. A read ladder fails with it as
// is: the shard is sound, the bytes are newer.
void test_unsupported_is_one_named_error() {
	CHECK_EQ(std::string_view(engine::to_string(errc::unsupported)), "unsupported"sv);
	CHECK_TRUE(engine::read_fate(errc::unsupported) == engine::fate::fail);
	CHECK_FALSE(engine::is_missing(errc::unsupported));
	const auto answered = catch_http_errors([]() -> int {
		throw engine::Error(errc::unsupported, "Data record: header byte 0x12 is not a version this build reads", "the description");
	});
	CHECK_EQ(static_cast<int>(answered.error_code), static_cast<int>(HTTP_STATUS_NOT_IMPLEMENTED));
	CHECK_EQ(answered.error, "Not Implemented: Data record: header byte 0x12 is not a version this build reads"s);
}

// Today's writer writes the fixtures, and this build reads each one back whole.
void test_data_record_v1_reads() {
	const auto both = record({MAIN_INPLACE, TEXT_STORED});
	{
		Data data;
		MsgPack obj = MsgPack::MAP();
		obj["a"] = 1;
		data.set_obj(obj, false);
		data.update(ct_type_t("text/plain"), 3, 4096, 12);
		data.flush();
		CHECK_EQ(data.serialize(), both);
	}
	const Data data{std::string(both)};
	REQUIRE_EQ(data.size(), std::size_t{2});
	CHECK_TRUE(data[0].ct_type.empty());
	CHECK_TRUE(data[0].type == Locator::Type::inplace);
	CHECK_EQ(data[0].raw, "\x81\xa1\x61\x01"sv);
	CHECK_EQ(data.get_obj()["a"].u64(), std::uint64_t{1});
	CHECK_EQ(data[1].ct_type.to_string(), "text/plain"s);
	CHECK_TRUE(data[1].type == Locator::Type::stored);
	CHECK_EQ(data[1].volume, ssize_t{3});
	CHECK_EQ(data[1].offset, std::size_t{4096});
	CHECK_EQ(data[1].size, std::size_t{12});
	CHECK_EQ(data.serialize(), both);

	// The empty record, the empty map and undefined; an empty string is a document with no data.
	CHECK_EQ(Data{std::string(DATABASE_DATA_EMPTY)}.size(), std::size_t{0});
	CHECK_EQ(Data{std::string(DATABASE_DATA_MAP)}.size(), std::size_t{1});
	CHECK_EQ(Data{std::string(DATABASE_DATA_UNDEFINED)}.size(), std::size_t{1});
	CHECK_EQ(Data{std::string()}.size(), std::size_t{0});
	CHECK_EQ(parse_error(both), errc::internal);
}

// A header byte other than 0x11 and a locator type past the six are a newer record: unsupported, naming what it
// found and what this build reads.
void test_data_record_refuses_newer() {
	std::string reason;
	CHECK_EQ(parse_error(record({MAIN_INPLACE}, '\x12'), &reason), errc::unsupported);
	CHECK_EQ(reason, "Data record: header byte 0x12 is not a version this build reads (it reads version 1, header byte 0x11)"s);
	CHECK_EQ(parse_error("\x15"sv), errc::unsupported);
	CHECK_EQ(parse_error(record({"\x03\x00\x06\x80"sv}), &reason), errc::unsupported);
	CHECK_EQ(reason, "Data record: locator type 6 is not one this build reads (version 1 reads types 0 to 5)"s);
	CHECK_EQ(parse_error(record({MAIN_INPLACE, "\x03\x00\xff\x80"sv})), errc::unsupported);
}

// Damage under a known header is corrupt, never no locators.
void test_data_record_damage_is_corrupt() {
	std::string reason;
	const auto both = record({MAIN_INPLACE, TEXT_STORED});
	CHECK_EQ(parse_error(both.substr(0, both.size() - 1), &reason), errc::corrupt);   // no footer
	CHECK_EQ(reason, "Data record: corrupt: no footer"s);
	CHECK_EQ(parse_error(both + "\x00"s), errc::corrupt);                           // a byte past the footer
	CHECK_EQ(parse_error(both.substr(0, 5)), errc::corrupt);                          // a locator cut short
	CHECK_EQ(parse_error("\x11"sv), errc::corrupt);                                   // no end of locators
	CHECK_EQ(parse_error("\x11\x01\x00\x00\x15"sv), errc::corrupt);                  // a locator with no type
	CHECK_EQ(parse_error(record({"\x05\x00\x01\x03\xff\x01"sv})), errc::corrupt);    // a stored place cut short
}

}  // namespace

TEST_MAIN(test_unsupported_is_one_named_error, test_data_record_v1_reads, test_data_record_refuses_newer,
	test_data_record_damage_is_corrupt)
