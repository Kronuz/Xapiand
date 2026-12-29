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


// A reserved key a document sets on an object (`_store`, `_index`) applies to every field below it, whether or
// not the schema's feed cache already holds the field, and never changes how a later document is indexed: the
// feed cache serves and fills only under a specification no document key changed (walk.h, feed_subproperties).

#include "test_harness.h"

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "database/data.h"
#include "database/handler.h"
#include "database/schema.h"
#include "database/utils.h"
#include "engine/document.h"
#include "engine/sync.h"
#include "msgpack.h"
#include "rapidjson/document.h"
#include "reserved/fields.h"

namespace {

struct Indexed {
	MsgPack record;
	std::vector<std::string> term_fields;

	bool stores(std::string_view name) const {
		return record.is_map() && record.find(name) != record.end();
	}

	bool stores_in(std::string_view object, std::string_view name) const {
		if (!record.is_map()) { return false; }
		auto it = record.find(object);
		return it != record.end() && it.value().is_map() && it.value().find(name) != it.value().end();
	}

	// Whether the document has a term under a field prefix (`name.` for a root field `name`).
	bool indexes(std::string_view prefix) const {
		for (const auto& field : term_fields) {
			if (field.starts_with(prefix)) { return true; }
		}
		return false;
	}
};

// Indexes documents in turn against one snapshot, moving to the modified schema after a document that wrote it,
// as the database handler does.
class Indexer {
public:
	explicit Indexer(std::string_view schema_json) {
		snapshot_ = Schema::get_initial_schema();
		Schema writer(snapshot_, nullptr, "");
		writer.write(parse(schema_json));
		if (auto changed = writer.get_modified_schema()) { snapshot_ = changed; }
		schema_ = std::make_unique<Schema>(snapshot_, nullptr, "");
	}

	Indexed index(std::string_view json) {
		auto body = parse(json);
		MsgPack document_id;
		if (auto it = body.find(ID_FIELD_NAME); it != body.end()) { document_id = it.value(); }
		Data data;
		auto prepared = engine::sync_wait(schema_->index(body, document_id, placement_, data, ++seq_));
		Indexed out;
		out.record = std::get<2>(prepared);
		std::get<1>(prepared).terms([&](std::string_view field, std::string_view, engine::termcount, std::span<const engine::termpos>) {
			out.term_fields.emplace_back(field);
		});
		if (auto changed = schema_->get_modified_schema()) {
			snapshot_ = changed;
			schema_ = std::make_unique<Schema>(snapshot_, nullptr, "");
		}
		return out;
	}

private:
	static MsgPack parse(std::string_view json) {
		rapidjson::Document rdoc;
		json_load(rdoc, json);
		return MsgPack(rdoc);
	}

	std::shared_ptr<const MsgPack> snapshot_;
	std::unique_ptr<Schema> schema_;
	DatabaseHandler placement_{Endpoints{}, cluster::unrequested};
	std::size_t seq_ = 0;
};

constexpr std::string_view people = R"({"name": {"_type": "keyword"}, "age": {"_type": "integer"}})";

void check_stores_all(const Indexed& doc) {
	CHECK(doc.stores("name"));
	CHECK(doc.stores("age"));
	CHECK(doc.stores("body"));
}

void check_stores_none(const Indexed& doc) {
	CHECK(!doc.stores("name"));
	CHECK(!doc.stores("age"));
	CHECK(!doc.stores("body"));
}

// A1: plain documents cache name and age first; the root `_store: false` still reaches them, and the next plain
// document stores all three.
void test_root_store_after_cached_fields() {
	Indexer ix(people);
	check_stores_all(ix.index(R"({"_id": 1, "name": "ann", "age": 30, "body": "first"})"));
	check_stores_all(ix.index(R"({"_id": 2, "name": "bob", "age": 31, "body": "second"})"));
	check_stores_none(ix.index(R"({"_id": 3, "_store": false, "name": "cid", "age": 32, "body": "third"})"));
	check_stores_all(ix.index(R"({"_id": 4, "name": "dan", "age": 33, "body": "fourth"})"));
	check_stores_all(ix.index(R"({"_id": 5, "name": "eve", "age": 34, "body": "fifth"})"));
}

// A1, the other order: the root `_store: false` arrives first, then plain documents.
void test_root_store_before_plain_documents() {
	Indexer ix(people);
	check_stores_none(ix.index(R"({"_id": 1, "_store": false, "name": "ann", "age": 30, "body": "first"})"));
	check_stores_all(ix.index(R"({"_id": 2, "name": "bob", "age": 31, "body": "second"})"));
	check_stores_all(ix.index(R"({"_id": 3, "name": "cid", "age": 32, "body": "third"})"));
	check_stores_none(ix.index(R"({"_id": 4, "_store": false, "name": "dan", "age": 33, "body": "fourth"})"));
	check_stores_all(ix.index(R"({"_id": 5, "name": "eve", "age": 34, "body": "fifth"})"));
}

// A1b: the first document on a new snapshot (a plain document just added `extra`) carries the root
// `_store: false`: it stores none of its existing fields, and the plain document after it stores them all.
void test_root_store_first_after_schema_change() {
	Indexer ix(people);
	check_stores_all(ix.index(R"({"_id": 1, "name": "ann", "age": 30, "body": "first"})"));
	auto widened = ix.index(R"({"_id": 2, "name": "bob", "age": 31, "body": "second", "extra": 7})");
	check_stores_all(widened);
	CHECK(widened.stores("extra"));
	auto keyed = ix.index(R"({"_id": 3, "_store": false, "name": "cid", "age": 32, "body": "third", "extra": 8})");
	check_stores_none(keyed);
	CHECK(!keyed.stores("extra"));
	auto plain = ix.index(R"({"_id": 4, "name": "dan", "age": 33, "body": "fourth", "extra": 9})");
	check_stores_all(plain);
	CHECK(plain.stores("extra"));
}

// A1b, review R1's fc-cold: the root `_store: false` is the first feed of `k` and `i` on the snapshot, and its
// document writes the schema (`_id`, `_version`); the plain document after it stores both.
void test_root_store_first_feed_on_snapshot() {
	Indexer ix(R"({"k": {"_type": "keyword"}, "i": {"_type": "integer"}})");
	auto keyed = ix.index(R"({"_id": 2, "_store": false, "k": "x", "i": 2})");
	CHECK(!keyed.stores("k"));
	CHECK(!keyed.stores("i"));
	auto plain = ix.index(R"({"_id": 3, "i": 4, "k": "z"})");
	CHECK(plain.stores("k"));
	CHECK(plain.stores("i"));
}

// The same class one level down: an object's own `_store: false` reaches its cached fields and leaves the next
// document's alone.
void test_object_store_after_cached_fields() {
	Indexer ix(R"({"o": {"a": {"_type": "keyword"}, "n": {"_type": "integer"}}})");
	auto first = ix.index(R"({"_id": 1, "o": {"a": "x", "n": 1}})");
	CHECK(first.stores_in("o", "a"));
	CHECK(first.stores_in("o", "n"));
	auto second = ix.index(R"({"_id": 2, "o": {"a": "y", "n": 2}})");
	CHECK(second.stores_in("o", "a"));
	auto keyed = ix.index(R"({"_id": 3, "o": {"_store": false, "a": "z", "n": 3}})");
	CHECK(!keyed.stores_in("o", "a"));
	CHECK(!keyed.stores_in("o", "n"));
	CHECK(!keyed.stores("o"));
	CHECK(!keyed.stores("a"));
	CHECK(!keyed.stores("n"));
	auto plain = ix.index(R"({"_id": 4, "o": {"a": "w", "n": 4}})");
	CHECK(plain.stores_in("o", "a"));
	CHECK(plain.stores_in("o", "n"));
}

// Cold, below the root (where no plan memo masks the cache): the root `_store: false` is the first feed of `o`
// and `o.a` on the snapshot, and the plain document after it stores `o.a`.
void test_root_store_first_feed_of_object() {
	Indexer ix(R"({"o": {"a": {"_type": "keyword"}}})");
	auto keyed = ix.index(R"({"_id": 1, "_store": false, "o": {"a": "x"}})");
	CHECK(!keyed.stores("o"));
	auto plain = ix.index(R"({"_id": 2, "o": {"a": "y"}})");
	CHECK(plain.stores_in("o", "a"));
	auto again = ix.index(R"({"_id": 3, "o": {"a": "z"}})");
	CHECK(again.stores_in("o", "a"));
}

// Another inherited flag: a root `_index: "none"` leaves cached fields unindexed, and the next plain document
// indexes them.
void test_root_index_after_cached_fields() {
	Indexer ix(people);
	auto first = ix.index(R"({"_id": 1, "name": "ann", "age": 30})");
	CHECK(first.indexes("name."));
	CHECK(first.indexes("age."));
	ix.index(R"({"_id": 2, "name": "bob", "age": 31})");
	auto keyed = ix.index(R"({"_id": 3, "_index": "none", "name": "cid", "age": 32})");
	CHECK(!keyed.indexes("name."));
	CHECK(!keyed.indexes("age."));
	auto plain = ix.index(R"({"_id": 4, "name": "dan", "age": 33})");
	CHECK(plain.indexes("name."));
	CHECK(plain.indexes("age."));
}

}  // namespace

TEST_MAIN(
	test_root_store_after_cached_fields,
	test_root_store_before_plain_documents,
	test_root_store_first_after_schema_change,
	test_root_store_first_feed_on_snapshot,
	test_object_store_after_cached_fields,
	test_root_store_first_feed_of_object,
	test_root_index_after_cached_fields)
