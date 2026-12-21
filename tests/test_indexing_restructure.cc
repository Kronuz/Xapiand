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

// The indexing restructure's identity harness (docs/design/indexing-pipeline.md, "Proof per phase"). Each document
// goes through a RESTORE's prepare (Schema::index, then the record as finish_prepared sets it) on a schema that
// evolves as the rounds' does, and its engine document is digested: its whole content with the schema it writes, its
// terms, and its stored record. The digests are compared with golden ones captured from the walk at the branch base.
//
// The edge fixture and the probe corpora (the correctness review's differential) always run. The speed-floor corpora run when XAPIAND_IR_LOGS and XAPIAND_IR_WIKI name their
// NDJSON samples (XAPIAND_IR_REQUIRE=1 fails without them). XAPIAND_IR_RECORD=1 writes the golden files instead,
// into XAPIAND_IR_OUT when set.
// XAPIAND_IR_BENCH=N times the prepare N rounds per corpus, in CPU-seconds per 1,000 documents; XAPIAND_IR_CORPUS
// (logs or wiki) limits it to one corpus.

#include "test_harness.h"

#include <time.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "database/data.h"
#include "database/handler.h"
#include "database/schema.h"
#include "database/utils.h"
#include "engine/document.h"
#include "engine/strata/document.h"
#include "engine/sync.h"
#include "msgpack.h"
#include "rapidjson/document.h"
#include "reserved/fields.h"
#include "reserved/schema.h"

namespace {

// The edge fixture and the golden digests, as raw strings: included, so no path to them is needed at run time.
constexpr std::string_view edges_ndjson =
#include "test_indexing_restructure_edges.inc"
;
constexpr std::string_view golden_edges =
#include "test_indexing_restructure_edges.golden.inc"
;
constexpr std::string_view golden_logs =
#include "test_indexing_restructure_logs.golden.inc"
;
constexpr std::string_view golden_wiki =
#include "test_indexing_restructure_wiki.golden.inc"
;
constexpr std::string_view golden_probe =
#include "test_indexing_restructure_probe.golden.inc"
;

#include "test_indexing_restructure_probe.inc"

// FNV-1a, 64 bits: a stable digest across platforms and runs.
struct Fnv {
	std::uint64_t h = 0xcbf29ce484222325ULL;
	void add(std::string_view bytes) {
		for (unsigned char c : bytes) {
			h ^= c;
			h *= 0x100000001b3ULL;
		}
	}
	void add_u64(std::uint64_t v) {
		char buf[8];
		for (int i = 0; i < 8; ++i) { buf[i] = static_cast<char>(v >> (8 * i)); }
		add(std::string_view(buf, 8));
	}
};

std::string hex(std::uint64_t v) {
	char buf[17];
	std::snprintf(buf, sizeof buf, "%016" PRIx64, v);
	return buf;
}

std::string getenv_str(const char* name) {
	const char* v = std::getenv(name);
	return v != nullptr ? std::string(v) : std::string();
}

double thread_cpu_s() {
	timespec ts{};
	::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
	return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

// This thread's plan counts, for any arm the bench builds: the memo's root fields taken and missed (the one walk),
// the plan walk's documents (Xapiand:7943cc6da), or none (the branch base).
template <typename S>
concept HasMemo = requires { S::walk_counts().memo; S::walk_counts().missed; };

template <typename S>
concept HasPlanWalk = requires { S::walk_counts().plan; };

struct PlanCounts {
	std::uint64_t taken = 0;    // memo fields, or plan-walk documents
	std::uint64_t missed = 0;   // root fields under the memo that the walk took without it
};

template <typename S>
PlanCounts plan_counts() {
	if constexpr (HasMemo<S>) {
		return {S::walk_counts().memo, S::walk_counts().missed};
	} else if constexpr (HasPlanWalk<S>) {
		return {S::walk_counts().plan, 0};
	} else {
		return {};
	}
}

constexpr bool has_plan = HasMemo<Schema> || HasPlanWalk<Schema>;

// One document's digests: `all` is StrataDocument::serialize() up to the order of terms inside a field (fields
// stay in arrival order, which gives new fields their ids) plus the schema the document writes; `terms` is its terms
// (field, bytes, wdf, positions); `data` its stored record. Term order inside a field is the one order the index
// erases (prospect sorts postings by key) and it is platform-bound: geo trixels come from an unordered set. A
// prepare that throws digests its message.
struct DocDigest {
	std::uint64_t all = 0;
	std::uint64_t terms = 0;
	std::uint64_t data = 0;
};

// A RESTORE's prepare of one plain object, as handler.cc's prepare_plain and finish_prepared make it.
std::tuple<std::string, engine::Document, MsgPack> prepare(Schema& schema, DatabaseHandler& placement, MsgPack body, std::size_t seq, double& index_cpu) {
	MsgPack document_id;
	if (auto it = body.find(ID_FIELD_NAME); it != body.end()) {
		const auto& field = it.value();
		if (!field.is_map()) {
			document_id = field;
		} else if (auto v = field.find(RESERVED_VALUE); v != field.end()) {
			document_id = v.value();
		}
	}
	if (auto it = body.find(RESERVED_OP_TYPE); it != body.end()) {
		body.erase(it);
	}
	Data data;
	// Times Schema::index whichever walk takes the document, a throw included, so a failing document still counts.
	struct Timer {
		double& total;
		double t0 = thread_cpu_s();
		~Timer() { total += thread_cpu_s() - t0; }
	};
	auto prepared = [&] {
		Timer timer{index_cpu};
		return engine::sync_wait(schema.index(body, document_id, placement, data, seq));
	}();
	auto& doc = std::get<1>(prepared);
	data.set_obj(std::get<2>(prepared), false);
	data.flush();
	auto serialized = data.serialize();
	if (!serialized.empty()) {
		doc.set_data(serialized);
	}
	return prepared;
}

DocDigest digest(const engine::Document& doc) {
	const auto& native = static_cast<const engine::strata::StrataDocument&>(doc.native());
	struct Term {
		std::string_view bytes;
		engine::termcount wdf;
		std::vector<engine::termpos> positions;
	};
	// Each field's terms, its fields in arrival order (the order the index declares them in).
	std::vector<std::vector<Term>> by_field(native.fields().size());
	for (const auto& term : native.terms()) {
		by_field[term.field].push_back({native.term_bytes(term), term.wdf, native.positions_of(term)});
	}
	Fnv terms;
	for (std::size_t f = 0; f < by_field.size(); ++f) {
		auto& field_terms = by_field[f];
		std::sort(field_terms.begin(), field_terms.end(), [](const Term& a, const Term& b) { return a.bytes < b.bytes; });
		const auto& name = native.fields()[f].name;
		terms.add_u64(name.size());
		terms.add(name);
		terms.add_u64(field_terms.size());
		for (const auto& term : field_terms) {
			terms.add_u64(term.bytes.size());
			terms.add(term.bytes);
			terms.add_u64(term.wdf);
			terms.add_u64(term.positions.size());
			for (auto p : term.positions) { terms.add_u64(p); }
		}
	}
	// The serialization's content: version, key, data, values, fields in arrival order and their terms.
	Fnv all;
	all.add_u64(native.version());
	all.add_u64(native.key().size());
	all.add(native.key());
	all.add_u64(native.key_wdf());
	all.add_u64(native.data().size());
	all.add(native.data());
	all.add_u64(native.values().size());
	for (const auto& [slot, value] : native.values()) {
		all.add_u64(slot);
		all.add_u64(value.size());
		all.add(value);
	}
	all.add_u64(native.fields().size());
	for (const auto& field : native.fields()) {
		all.add_u64(field.name.size());
		all.add(field.name);
		all.add_u64(static_cast<std::uint64_t>(field.kind));
		all.add_u64(field.term_count);
	}
	all.add_u64(terms.h);
	DocDigest d;
	d.all = all.h;
	d.terms = terms.h;
	Fnv data;
	data.add(doc.get_data());
	d.data = data.h;
	return d;
}

// Indexes documents in input order on a schema that evolves as a RESTORE's rounds make it: one Schema per snapshot,
// replaced by the snapshot an object's change leaves.
class Indexer {
public:
	explicit Indexer(const MsgPack* explicit_schema) {
		snapshot_ = Schema::get_initial_schema();
		if (explicit_schema != nullptr) {
			Schema writer(snapshot_, nullptr, "");
			writer.write(*explicit_schema);
			if (auto changed = writer.get_modified_schema()) {
				snapshot_ = changed;
			}
		}
		schema_ = std::make_unique<Schema>(snapshot_, nullptr, "");
	}

	DocDigest index(const MsgPack& body) {
		DocDigest d;
		const auto plan_before = plan_counts<Schema>();
		const auto changes_before = changes;
		const auto errors_before = errors;
		try {
			auto prepared = prepare(*schema_, placement_, body, ++seq_, index_cpu);
			d = digest(std::get<1>(prepared));
			Fnv key;
			key.add(std::get<0>(prepared));
			d.all ^= key.h;
		} catch (const std::exception& exc) {
			Fnv err;
			err.add("error: ");
			err.add(exc.what());
			d.all = d.terms = d.data = err.h;
			++errors;
		}
		if (auto changed = schema_->get_modified_schema()) {
			Fnv schema;
			schema.add_u64(d.all);
			schema.add(changed->serialize());
			d.all = schema.h;
			snapshot_ = changed;
			++changes;
			schema_ = std::make_unique<Schema>(snapshot_, nullptr, "");
		}
		const auto plan_after = plan_counts<Schema>();
		memo_fields += plan_after.taken - plan_before.taken;
		if (plan_after.taken != plan_before.taken && plan_after.missed == plan_before.missed) {
			++planned;
			planned_docs.push_back(seq_);
		} else if (changes == changes_before && errors == errors_before) {
			++general_unchanged;   // a document the plan should have taken: no schema change, no error
		}
		return d;
	}

	double index_cpu = 0.0;   // CPU-seconds inside Schema::index
	std::size_t errors = 0;
	std::size_t changes = 0;
	std::size_t planned = 0;             // documents the plan took whole: every root field by the memo
	std::vector<std::size_t> planned_docs;   // their positions, from 1
	std::size_t memo_fields = 0;         // root fields the memo took (plan-walk documents at Xapiand:7943cc6da)
	std::size_t general_unchanged = 0;   // documents not taken whole that changed nothing in the schema

private:
	std::shared_ptr<const MsgPack> snapshot_;
	std::unique_ptr<Schema> schema_;
	DatabaseHandler placement_{Endpoints{}, cluster::unrequested};
	std::size_t seq_ = 0;
};

MsgPack parse_json(std::string_view line) {
	rapidjson::Document rdoc;
	json_load(rdoc, line);
	return MsgPack(rdoc);
}

// A corpus: its NDJSON lines, the index's explicit schema (as the closing harness's systems.py writes it), and how
// each line names its id.
struct Corpus {
	std::string name;
	std::string path;            // its NDJSON file, or empty for `text`
	std::string_view text;
	MsgPack schema;
	bool has_schema = true;
	std::string id_field;   // the line's key whose string is `_id` (C-wiki); `_id`: as given; empty: a UUID per line
	std::vector<MsgPack> extra = {};   // documents given as MessagePack, indexed after the lines
	bool coverage = true;   // every document that leaves the schema as it is takes the memo (design D1)
};

Corpus logs_corpus(std::string path) {
	return Corpus{"logs", std::move(path), {}, MsgPack({
		{"@timestamp", MsgPack({{"_type", "date"}})},
		{"clientip", MsgPack({{"_type", "keyword"}})},
		{"request", MsgPack({{"_type", "text"}})},
		{"status", MsgPack({{"_type", "integer"}})},
		{"size", MsgPack({{"_type", "integer"}})},
		{"stream", MsgPack({{"_type", "keyword"}})},
		{"seq", MsgPack({{"_type", "integer"}})},
	}), true, ""};
}

Corpus wiki_corpus(std::string path) {
	return Corpus{"wiki", std::move(path), {}, MsgPack({
		{"text", MsgPack({{"_type", "text"}})},
		{"sort_field", MsgPack({{"_type", "integer"}})},
		{"id", MsgPack({{"_type", "keyword"}, {"_index", "none"}})},
	}), true, "id"};
}

// A MessagePack map from raw bytes: one `_id` integer and one field with a raw-encoded value.
MsgPack raw_doc(int id, std::string_view field, std::string_view value_bytes) {
	std::string b;
	b.push_back(static_cast<char>(0x82));
	b.push_back(static_cast<char>(0xa3));
	b += "_id";
	b.push_back(static_cast<char>(0xcd));
	b.push_back(static_cast<char>((id >> 8) & 0xff));
	b.push_back(static_cast<char>(id & 0xff));
	b.push_back(static_cast<char>(0xa0 | field.size()));
	b += field;
	b += value_bytes;
	return MsgPack::unserialize(b);
}

std::string f32(float f) {
	std::uint32_t u;
	std::memcpy(&u, &f, 4);
	std::string s(1, static_cast<char>(0xca));
	for (int i = 3; i >= 0; --i) { s.push_back(static_cast<char>((u >> (8 * i)) & 0xff)); }
	return s;
}

std::string f64(double f) {
	std::uint64_t u;
	std::memcpy(&u, &f, 8);
	std::string s(1, static_cast<char>(0xcb));
	for (int i = 7; i >= 0; --i) { s.push_back(static_cast<char>((u >> (8 * i)) & 0xff)); }
	return s;
}

MsgPack typed(std::string_view type) {
	return MsgPack({{"_type", type}});
}

// The probe's corpora (test_indexing_restructure_probe.inc), each on its own schema history.
std::vector<Corpus> probe_corpora() {
	std::vector<Corpus> corpora;
	const auto add = [&](std::string name, std::string_view text, const MsgPack* schema, std::vector<MsgPack> extra = {}) {
		corpora.push_back(Corpus{std::move(name), "", text, schema != nullptr ? *schema : MsgPack(), schema != nullptr,
			ID_FIELD_NAME, std::move(extra), false});
	};

	// Every scalar type, D92 numbers (JSON and MessagePack), dates in every form, nulls, ids, reserved and unknown
	// keys, nested keys equal to root fields.
	const MsgPack typed_schema({
		{"i", typed("integer")},
		{"p", typed("positive")},
		{"f", typed("floating")},
		{"b", typed("boolean")},
		{"k", typed("keyword")},
		{"t", typed("text")},
		{"s", typed("string")},
		{"tl", MsgPack({{"_type", "text"}, {"_language", "en"}})},
		{"d", typed("date")},
		{"dt", typed("datetime")},
		{"tm", typed("time")},
		{"td", typed("timedelta")},
		{"u", typed("uuid")},
		{"ks", MsgPack({{"_type", "keyword"}, {"_store", false}})},
		{"ni", MsgPack({{"_type", "integer"}, {"_index", "none"}})},
		{"kt", MsgPack({{"_type", "keyword"}, {"_index", "field_terms"}})},
		{"o", MsgPack({{"k", typed("integer")}, {"i", typed("keyword")}})},
		{"g", typed("geo")},
		{"ar", typed("array/keyword")},
	});
	add("typed", probe_typed_ndjson, &typed_schema, {
		raw_doc(200, "f", f32(1.5f)),
		raw_doc(201, "i", f32(12.0f)),
		raw_doc(202, "i", f32(12.5f)),
		raw_doc(203, "f", f64(std::nan(""))),
		raw_doc(204, "f", f64(INFINITY)),
		raw_doc(205, "f", f32(INFINITY)),
		raw_doc(206, "p", std::string("\xcf\x00\x00\x00\x00\x00\x00\x00\x05", 9)),
		raw_doc(207, "i", std::string("\xd3\xff\xff\xff\xff\xff\xff\xff\xfe", 9)),
		raw_doc(208, "i", std::string("\xd3\x00\x00\x00\x00\x00\x00\x00\x09", 9)),
		raw_doc(209, "k", std::string("\xc4\x01x", 3)),
		raw_doc(210, "t", std::string("\xd9\x02hi", 4)),
		raw_doc(211, "d", f32(1577836800.0f)),
		raw_doc(212, "i", f64(std::nan(""))),
		raw_doc(213, "u", f32(1.0f)),
		MsgPack::unserialize(std::string("\x82\xa3_id\xcd\x00\xd6\x01\xa1x", 11)),   // an integer key
		// the warm document again: the plan still holds after the errors
		parse_json(R"({"_id": 300, "i": 3, "k": "z", "d": "2021-05-05", "u": "550e8400-e29b-41d4-a716-446655440000"})"),
	});

	// Persisted root flags: the plan's root specification (e2) and its usable bit.
	for (const auto& [name, flag, value] : std::vector<std::tuple<std::string, std::string, MsgPack>>{
			{"root-nostore", "_store", MsgPack(false)},
			{"root-norecurse", "_recurse", MsgPack(false)},
			{"root-strict", "_strict", MsgPack(true)},
			{"root-noindex", "_index", MsgPack("none")},
			{"root-lang", "_language", MsgPack("es")},
		}) {
		MsgPack rooted({{"k", typed("keyword")}, {"i", typed("integer")}});
		rooted[flag] = value;
		add(name, probe_rooted_ndjson, &rooted);
	}

	// The feed cache under a root reserved key (F-FC), cold; warm keeps only its plain document.
	const MsgPack fc_schema({{"k", typed("keyword")}, {"i", typed("integer")}});
	add("fc-cold", probe_fc_cold_ndjson, &fc_schema);
	add("fc-warm", probe_fc_warm_ndjson, &fc_schema);

	// A uuid `_id`: its stored form through the memo.
	const MsgPack uuid_schema({{"_id", typed("uuid")}, {"k", typed("keyword")}});
	add("uuid-id", probe_uuid_id_ndjson, &uuid_schema);

	add("kwid", probe_kwid_ndjson, nullptr);

	// The accept set's far sides (docs/mechanisms/indexing-pipeline.md): a root `_ignore` naming a schema field, a
	// namespace root, a root script, a field script, namespace fields with and without partial paths, a field the
	// schema gives no type, a field named by a uuid. The scripts drop `_id`, so the object they return has one key and a fixed order.
	const auto rooted_with = [](const char* flag, MsgPack value) {
		MsgPack rooted({{"k", typed("keyword")}, {"i", typed("integer")}});
		rooted[flag] = std::move(value);
		return rooted;
	};
	const auto with_f = [](MsgPack field) { return MsgPack({{"k", typed("keyword")}, {"f", std::move(field)}}); };
	const auto root_ignore = rooted_with("_ignore", MsgPack("k"));
	add("root-ignore", probe_rooted_ndjson, &root_ignore);
	const MsgPack root_namespace({{"_namespace", true}});
	add("root-namespace", probe_accept_ndjson, &root_namespace);
	const auto root_script = rooted_with("_script", MsgPack("_doc._id = nil"));
	add("root-script", probe_one_key_ndjson, &root_script);
	const auto field_script = with_f(MsgPack({{"_type", "keyword"}, {"_script", "_doc._id = nil"}}));
	add("field-script", probe_field_ndjson, &field_script);
	const auto field_namespace = with_f(MsgPack({{"_type", "keyword"}, {"_namespace", true}}));
	add("field-namespace", probe_field_ndjson, &field_namespace);
	const auto field_namespace_flat = with_f(MsgPack({{"_type", "keyword"}, {"_namespace", true}, {"_partial_paths", false}}));
	add("field-namespace-flat", probe_field_ndjson, &field_namespace_flat);
	const auto field_namespace_untyped = with_f(MsgPack({{"_namespace", true}}));
	add("field-namespace-untyped", probe_field_ndjson, &field_namespace_untyped);
	const auto field_untyped = with_f(MsgPack({{"_index", "none"}}));
	add("field-untyped", probe_field_ndjson, &field_untyped);
	add("uuid-field", probe_uuid_field_ndjson, nullptr);
	return corpora;
}

// The documents of a corpus, each with its `_id` set last as the harness's bulk sets it.
std::vector<MsgPack> load_documents(const Corpus& corpus, Fnv& input) {
	std::vector<MsgPack> docs;
	std::ifstream file;
	std::istringstream text{std::string(corpus.text)};
	if (!corpus.path.empty()) {
		file.open(corpus.path);
		if (!file) {
			std::fprintf(stderr, "  FAIL: cannot read %s\n", corpus.path.c_str());
			++testh::failures;
			return docs;
		}
	}
	std::istream& in = corpus.path.empty() ? static_cast<std::istream&>(text) : file;
	std::string line;
	std::size_t n = 0;
	while (std::getline(in, line)) {
		if (line.empty()) { continue; }
		input.add(line);
		input.add("\n");
		auto obj = parse_json(line);
		++n;
		if (corpus.id_field == ID_FIELD_NAME) {
			// the line names its own `_id`
		} else if (!corpus.id_field.empty()) {
			auto it = obj.find(corpus.id_field);
			if (it != obj.end()) {
				obj[ID_FIELD_NAME] = it.value().is_string() ? it.value().str() : it.value().to_string();
			}
		} else {
			char uuid[40];
			std::snprintf(uuid, sizeof uuid, "00000000-0000-4000-8000-%012zu", n);
			obj[ID_FIELD_NAME] = std::string(uuid);
		}
		docs.push_back(std::move(obj));
	}
	for (const auto& obj : corpus.extra) {
		input.add(obj.serialize());
		input.add("\n");
		docs.push_back(obj);
	}
	return docs;
}

// A golden file: per corpus, a header naming the input's digest and documents, then one line per chunk (or per
// document for the edges and the probe) with its documents' digests folded. A file of one corpus heads it
// `# input`; the probe's file holds several, each headed `# corpus NAME input`.
struct Golden {
	std::string input;
	std::size_t docs = 0;
	std::vector<std::string> lines;
};

std::string golden_name(const std::string& file) {
	return "test_indexing_restructure_" + file + ".golden.inc";
}

// The golden of corpus `name` in golden file `file`.
Golden read_golden(const std::string& file, const std::string& name) {
	Golden g;
	const auto text = file == "edges" ? golden_edges : file == "logs" ? golden_logs : file == "wiki" ? golden_wiki : golden_probe;
	std::istringstream in{std::string(text)};
	std::string line;
	bool ours = false;
	while (std::getline(in, line)) {
		char corpus[64] = {};
		char input[64] = {};
		std::size_t docs = 0;
		if (std::sscanf(line.c_str(), "# input %63s docs %zu", input, &docs) == 2) {
			ours = true;
		} else if (std::sscanf(line.c_str(), "# corpus %63s input %63s docs %zu", corpus, input, &docs) == 3) {
			ours = name == corpus;
		} else {
			if (ours && !line.empty() && line[0] != '#') {
				g.lines.push_back(line);
			}
			continue;
		}
		if (ours) {
			g.input = input;
			g.docs = docs;
		}
	}
	return g;
}

// A corpus indexed: its input's digest and its digest lines.
struct Run {
	std::string name;
	std::string input;
	std::size_t docs = 0;
	std::vector<std::string> lines;
};

// Indexes a corpus, chunk by chunk.
Run index_corpus(const Corpus& corpus, std::size_t chunk) {
	Fnv input;
	auto docs = load_documents(corpus, input);
	Run run{corpus.name, hex(input.h), docs.size(), {}};
	CHECK(!docs.empty());
	Indexer indexer(corpus.has_schema ? &corpus.schema : nullptr);
	Fnv all, terms, data;
	std::size_t in_chunk = 0;
	auto flush = [&](std::size_t end) {
		run.lines.push_back(std::to_string(end) + " " + hex(all.h) + " " + hex(terms.h) + " " + hex(data.h));
		all = Fnv(); terms = Fnv(); data = Fnv();
		in_chunk = 0;
	};
	for (std::size_t i = 0; i < docs.size(); ++i) {
		const auto d = indexer.index(docs[i]);
		all.add_u64(d.all);
		terms.add_u64(d.terms);
		data.add_u64(d.data);
		if (++in_chunk == chunk) {
			flush(i + 1);
		}
	}
	if (in_chunk != 0) {
		flush(docs.size());
	}
	std::printf("%s: %zu documents, %zu schema changes, %zu errors, planned %zu, memo fields %zu, general walk with no change %zu, input %s\n",
		corpus.name.c_str(), docs.size(), indexer.changes, indexer.errors, indexer.planned, indexer.memo_fields,
		indexer.general_unchanged, run.input.c_str());
	if (chunk == 1) {
		std::string list;
		for (auto n : indexer.planned_docs) { list += (list.empty() ? "" : " ") + std::to_string(n); }
		std::printf("%s: planned documents: %s\n", corpus.name.c_str(), list.c_str());
	}
	if (has_plan && corpus.coverage) {
		// Coverage (design D1): every root field of a corpus document that leaves the schema as it is takes the memo.
		CHECK_EQ(indexer.general_unchanged, 0u);
		CHECK_GT(indexer.planned, 0u);
	}
	return run;
}

// Compares the runs with golden file `file`, or records the file (XAPIAND_IR_RECORD=1).
void check_golden(const std::string& file, const std::vector<Run>& runs) {
	if (getenv_str("XAPIAND_IR_RECORD") == "1") {
		const auto out_dir = getenv_str("XAPIAND_IR_OUT");
		const auto path = std::filesystem::path(out_dir.empty() ? "." : out_dir) / golden_name(file);
		const auto unit = file == "logs" || file == "wiki" ? std::string("1000 documents") : std::string("document");
		std::ofstream out(path);
		out << "R\"GOLDEN(\n# " << file << ": digests of each " << unit
		    << " (end, all, terms, stored record), from tests/test_indexing_restructure.cc\n";
		for (const auto& run : runs) {
			if (runs.size() == 1 && run.name == file) {
				out << "# input " << run.input << " docs " << run.docs << "\n";
			} else {
				out << "# corpus " << run.name << " input " << run.input << " docs " << run.docs << "\n";
			}
			for (const auto& l : run.lines) { out << l << "\n"; }
		}
		out << ")GOLDEN\"\n";
		out.close();
		REQUIRE(out.good());
		std::printf("%s: recorded %s\n", file.c_str(), path.c_str());
		return;
	}

	for (const auto& run : runs) {
		const auto golden = read_golden(file, run.name);
		REQUIRE_EQ(golden.input, run.input);
		REQUIRE_EQ(golden.docs, run.docs);
		CHECK_EQ(golden.lines.size(), run.lines.size());
		std::size_t differ = 0;
		for (std::size_t i = 0; i < std::min(golden.lines.size(), run.lines.size()); ++i) {
			if (golden.lines[i] != run.lines[i]) {
				if (++differ <= 5) {
					std::fprintf(stderr, "  %s: chunk %zu differs: golden '%s', now '%s'\n", run.name.c_str(), i,
						golden.lines[i].c_str(), run.lines[i].c_str());
				}
			}
		}
		if (differ != 0) {
			std::fprintf(stderr, "  %s: %zu of %zu chunks differ\n", run.name.c_str(), differ, run.lines.size());
		}
		CHECK_EQ(differ, 0u);
	}
}

// Times the prepare of every document of a corpus, `rounds` times, each round on a fresh schema history.
void bench_corpus(const Corpus& corpus, int rounds) {
	Fnv input;
	const auto docs = load_documents(corpus, input);
	for (int r = 1; r <= rounds; ++r) {
		Indexer indexer(corpus.has_schema ? &corpus.schema : nullptr);
		const auto t0 = thread_cpu_s();
		for (const auto& doc : docs) {
			(void)indexer.index(doc);
		}
		const auto cpu = thread_cpu_s() - t0;
		const auto per_k = 1000.0 / static_cast<double>(docs.size());
		std::printf("bench %s round %d: %zu documents, prepare %.5f CPU-s/1k, Schema::index %.5f CPU-s/1k, errors %zu, planned %zu\n",
			corpus.name.c_str(), r, docs.size(), cpu * per_k, indexer.index_cpu * per_k, indexer.errors, indexer.planned);
	}
}

void test_edges() {
	if (!getenv_str("XAPIAND_IR_BENCH").empty()) {
		return;
	}
	Corpus edges{"edges", "", edges_ndjson, MsgPack(), false, ID_FIELD_NAME, {}, false};
	check_golden("edges", {index_corpus(edges, 1)});
}

void test_probe() {
	if (!getenv_str("XAPIAND_IR_BENCH").empty()) {
		return;
	}
	std::vector<Run> runs;
	for (const auto& corpus : probe_corpora()) {
		runs.push_back(index_corpus(corpus, 1));
	}
	check_golden("probe", runs);
}

void test_corpora() {
	const auto logs = getenv_str("XAPIAND_IR_LOGS");
	const auto wiki = getenv_str("XAPIAND_IR_WIKI");
	if (logs.empty() || wiki.empty()) {
		std::printf("SKIP corpora: XAPIAND_IR_LOGS and XAPIAND_IR_WIKI are not set\n");
		CHECK(getenv_str("XAPIAND_IR_REQUIRE") != "1");
		return;
	}
	const auto bench = std::atoi(getenv_str("XAPIAND_IR_BENCH").c_str());
	if (bench > 0) {
		const auto only = getenv_str("XAPIAND_IR_CORPUS");   // logs or wiki: bench that corpus alone (profiles)
		if (only.empty() || only == "logs") { bench_corpus(logs_corpus(logs), bench); }
		if (only.empty() || only == "wiki") { bench_corpus(wiki_corpus(wiki), bench); }
		return;
	}
	check_golden("logs", {index_corpus(logs_corpus(logs), 1000)});
	check_golden("wiki", {index_corpus(wiki_corpus(wiki), 1000)});
}

}  // namespace

TEST_MAIN(test_edges, test_probe, test_corpora)
