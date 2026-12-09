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

// Identity of the range value sources (src/multivalue/range.cc) with the StringList decoding they replace: for every
// range query of speed-floor's C-logs harness, and for lists and bytes of any shape, MultipleValueRange, GE and LE
// accept exactly the values the whole-list decoding accepted (docs/perf/query-floor.md).

#include "test_harness.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "database/schema.h"
#include "datetime.h"
#include "datetime_msgpack.h"
#include "engine/query.h"
#include "exception_engine.h"
#include "length.h"
#include "msgpack.h"
#include "multivalue/range.h"
#include "reserved/query_dsl.h"
#include "serialize.h"
#include "serialize_list.h"

namespace {

// The accept rules as they were, decoding the document's whole value list through StringList.
bool reference_range(const std::string& start, const std::string& end, std::string_view value) {
	try {
		StringList data(value);
		if (data.empty() || end < data.front() || start > data.back()) {
			return false;
		}
		for (const auto& value_ : data) {
			if (value_ >= start) {
				return value_ <= end;
			}
		}
		return false;
	} catch (const SerializationError&) {
		return false;
	}
}

bool reference_ge(const std::string& start, std::string_view value) {
	try {
		StringList data(value);
		if (data.empty()) {
			return false;
		}
		return data.back() >= start;
	} catch (const SerializationError&) {
		return false;
	}
}

bool reference_le(const std::string& end, std::string_view value) {
	try {
		StringList data(value);
		if (data.empty()) {
			return false;
		}
		return data.front() <= end;
	} catch (const SerializationError&) {
		return false;
	}
}

std::string multi(const std::vector<std::string>& values) {
	return StringList::serialize(values.begin(), values.end());
}

// A list's bytes as given: the magic, then each value with its length (StringList::serialize keeps a single value bare).
std::string raw_list(const std::vector<std::string>& values) {
	std::string out(1, SERIALIZED_LIST_MAGIC);
	for (const auto& v : values) {
		out += serialize_string(v);
	}
	return out;
}

// The sources as the query DSL builds them; the templated constructors are reached through unserialize.
struct Sources {
	std::string start, end;
	std::unique_ptr<engine::PostingSource> range, ge, le;

	Sources(std::string start_, std::string end_)
		: start(std::move(start_)),
		  end(std::move(end_)),
		  range(MultipleValueRange().unserialize(multi({ serialize_length(3), start, end }))),
		  ge(MultipleValueGE().unserialize(multi({ serialize_length(3), start }))),
		  le(MultipleValueLE().unserialize(multi({ serialize_length(3), end }))) { }
};

int mismatches = 0;

// Every source agrees with its reference on the value; the first few disagreements are printed.
void check_value(const Sources& s, std::string_view value) {
	const bool ok = s.range->accept(value) == reference_range(s.start, s.end, value)
		&& s.ge->accept(value) == reference_ge(s.start, value)
		&& s.le->accept(value) == reference_le(s.end, value);
	CHECK(ok);
	if (!ok && ++mismatches <= 10) {
		std::string hex;
		for (unsigned char c : value) {
			char buf[4];
			std::snprintf(buf, sizeof(buf), "%02x", c);
			hex += buf;
		}
		std::fprintf(stderr, "  mismatch on value %s\n", hex.c_str());
	}
}

// Values around the bounds, single and in lists of every shape StringList reads: sorted, unsorted, with empty
// values first, inside and trailing, the magic alone, and cut short.
void check_around(const Sources& s, const std::vector<std::string>& near) {
	for (const auto& a : near) {
		check_value(s, a);
		check_value(s, raw_list({ a }));
		check_value(s, raw_list({ a, "" }));
		check_value(s, raw_list({ "", a }));
		for (const auto& b : near) {
			check_value(s, raw_list({ a, b }));
			check_value(s, raw_list({ a, "", b }));
			const auto both = raw_list({ a, b });
			check_value(s, both.substr(0, both.size() - 1));
			check_value(s, both + "\x05");
		}
	}
	check_value(s, "");
	check_value(s, std::string(1, SERIALIZED_LIST_MAGIC));
	check_value(s, raw_list({ "" }));
	check_value(s, raw_list({ "", "" }));
}

// C-logs' range queries in speed-floor's harness (logs.ranges.jsonl): @timestamp is a date of epoch seconds.
const std::vector<std::pair<int64_t, int64_t>> timestamp_ranges = {
	{ 893964617, 893986217 }, { 893964617, 894051017 }, { 893982176, 893983076 }, { 893976599, 893977499 },
	{ 893981244, 893982144 }, { 893965231, 893968831 }, { 893978826, 893979726 }, { 893966103, 893969703 },
	{ 893971932, 893972832 }, { 893977615, 893978515 }, { 893971861, 893972761 }, { 893968980, 893969880 },
	{ 893973475, 893977075 }, { 893974725, 893975625 }, { 893966305, 893969905 }, { 893970718, 893974318 },
	{ 893966674, 893967574 }, { 893971365, 893972265 }, { 893976069, 893979669 }, { 893965958, 893969558 },
	{ 893981392, 893982292 }, { 893967160, 893968060 }, { 893973462, 893974362 }, { 893965720, 893969320 },
	{ 893969573, 893970473 }, { 893976531, 893977431 }, { 893966921, 893967821 }, { 893968396, 893969296 },
	{ 893975844, 893976744 }, { 893971341, 893972241 }, { 893981922, 893982822 }, { 893973173, 893974073 },
	{ 893973342, 893976942 }, { 893977823, 893981423 }, { 893973772, 893974672 }, { 893972050, 893972950 },
	{ 893970150, 893973750 }, { 893971726, 893975326 }, { 893977587, 893978487 }, { 893966698, 893970298 },
	{ 893974296, 893977896 }, { 893974637, 893978237 },
};

// And size an integer.
const std::vector<std::pair<int64_t, int64_t>> size_ranges = {
	{ 0, 20126 }, { 670, 11971 }, { 2491, 6383 }, { 1007, 9035 }, { 568, 14834 }, { 933, 8712 }, { 0, 870 },
	{ 900, 1125 }, { 231, 3730 }, { 169, 1675 }, { 0, 297 }, { 568, 42591 }, { 177, 21003 }, { 416, 934 },
	{ 934, 1722 }, { 102, 231 }, { 954, 1054 }, { 516, 2122 }, { 177, 999 }, { 976, 12009 }, { 914, 9035 },
	{ 366, 933 }, { 138, 238 }, { 190, 290 }, { 366, 8389 }, { 0, 366 }, { 1569, 2672 }, { 248, 417 }, { 0, 568 },
	{ 187, 982 }, { 914, 1991 }, { 2140, 3730 }, { 176, 712 }, { 1807, 10557 }, { 4180, 6507 }, { 9015, 21003 },
	{ 0, 1056 }, { 9035, 60349 }, { 934, 2140 },
};

MsgPack range_of(int64_t from, int64_t to) {
	MsgPack obj = MsgPack::MAP();
	obj[RESERVED_QUERYDSL_FROM] = MsgPack(from);
	obj[RESERVED_QUERYDSL_TO] = MsgPack(to);
	return obj;
}

// The query DSL builds the source this test checks.
void check_built(const required_spc_t& field, int64_t from, int64_t to, const Sources& s) {
	const auto built = MultipleValueRange::getQuery(field, range_of(from, to)).description();
	CHECK(built.find(s.range->description()) != std::string::npos);
}

std::string timestamp_of(double t) {
	return Serialize::timestamp(Datetime::timestamp(Datetime::DatetimeParser(MsgPack(t))));
}

void test_identity_on_harness_timestamp_ranges() {
	required_spc_t field(3, FieldType::date, {}, {});
	int64_t lo = timestamp_ranges.front().first, hi = lo;
	for (const auto& [from, to] : timestamp_ranges) {
		lo = std::min(lo, from);
		hi = std::max(hi, to);
	}
	std::vector<std::string> sweep;
	for (int64_t t = lo - 3; t <= hi + 3; t += 7) {
		sweep.push_back(timestamp_of(double(t)));
	}
	for (const auto& [from, to] : timestamp_ranges) {
		Sources s(timestamp_of(double(from)), timestamp_of(double(to)));
		check_built(field, from, to, s);
		std::vector<std::string> near;
		for (const double d : { -1.0, -0.5, 0.0, 0.5, 1.0 }) {
			near.push_back(timestamp_of(double(from) + d));
			near.push_back(timestamp_of(double(to) + d));
		}
		near.push_back(timestamp_of(double(lo - 100)));
		near.push_back(timestamp_of(double(hi + 100)));
		for (const auto& v : sweep) {
			check_value(s, v);
		}
		check_around(s, near);
	}
}

void test_identity_on_harness_size_ranges() {
	required_spc_t field(3, FieldType::integer, {}, {});
	for (const auto& [from, to] : size_ranges) {
		Sources s(Serialize::positive(uint64_t(from)), Serialize::positive(uint64_t(to)));
		check_built(field, from, to, s);
		std::vector<std::string> near;
		for (const int64_t d : { -1, 0, 1 }) {
			for (const int64_t b : { from, to }) {
				const int64_t v = b + d;
				near.push_back(v < 0 ? Serialize::integer(v) : Serialize::positive(uint64_t(v)));
			}
		}
		near.push_back(Serialize::integer(-5));
		near.push_back(Serialize::positive(1000000));
		near.push_back(Serialize::floating(double(from) + 0.5));
		for (int64_t v = 0; v <= 61000; v += 3) {
			check_value(s, Serialize::positive(uint64_t(v)));
		}
		check_around(s, near);
	}
}

// Bytes of any shape against bounds of any shape: lists from short random values, lists with random length bytes,
// and plain random bytes.
void test_identity_on_random_bytes() {
	std::mt19937_64 rng(0x5eedf100);
	auto bytes = [&](size_t max_len) {
		std::string out(rng() % (max_len + 1), '\0');
		for (auto& c : out) {
			// Mostly a small alphabet, so values and bounds collide and tie.
			c = static_cast<char>(rng() % 4 ? "\x00\x01\x7f\x80\xfe\xff" "ab"[rng() % 8] : rng() % 256);
		}
		return out;
	};
	// A bound is never empty: a source whose last bound is empty does not round-trip through unserialize (StringList
	// skips a trailing empty value), and the sources here are built through it.
	auto bound = [&]() {
		auto out = bytes(3);
		out.push_back("\x00\x7f\x80\xff" "ab"[rng() % 6]);
		return out;
	};
	for (int round = 0; round < 400; ++round) {
		Sources s(bound(), bound());
		for (int i = 0; i < 250; ++i) {
			std::vector<std::string> values(rng() % 5);
			for (auto& v : values) {
				v = bytes(4);
			}
			check_value(s, raw_list(values));
			check_value(s, bytes(12));
			auto cut = raw_list(values);
			check_value(s, cut.substr(0, rng() % (cut.size() + 1)));
		}
	}
}

}  // namespace

TEST_MAIN(
	test_identity_on_harness_timestamp_ranges,
	test_identity_on_harness_size_ranges,
	test_identity_on_random_bytes
)
