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

// Schema's field plan and the walk over it (docs/design/indexing-pipeline.md, S2; docs/mechanisms/indexing-pipeline.md).

#include "database/schema/plan.h"

#include <utility>                                // for std::move
#include <vector>                                 // for std::vector

#include "exception_engine.h"                     // for ClientError
#include "reserved/fields.h"                      // for ID_FIELD_NAME, VERSION_FIELD_NAME
#include "reserved/reserved.h"                    // for is_valid, is_comment
#include "database/schema/reserved.h"
#include "database/schema/walk.h"


using namespace schema_detail;


namespace {

// Whether the general walk indexes a field of this completed specification exactly as one emission per partial
// index specification, with nothing written back to the schema.
bool
plannable(const specification_t& spc)
{
	const auto type = spc.sep_types[SPC_CONCRETE_TYPE];
	return spc.flags.concrete && spc.flags.complete
		&& type != FieldType::empty && type != FieldType::object && type != FieldType::foreign
		&& spc.sep_types[SPC_FOREIGN_TYPE] != FieldType::foreign && spc.endpoint.empty()
		&& !spc.flags.is_namespace && !spc.flags.partial_paths && !spc.flags.inside_namespace
		&& !spc.flags.uuid_field
#ifdef XAPIAND_LUA
		&& !spc.script
#endif
		;
}


// A value the walk takes as one item: not a map or an array.
bool
plain_scalar(const MsgPack& value)
{
	switch (value.get_type()) {
		case MsgPack::Type::STR:
		case MsgPack::Type::POSITIVE_INTEGER:
		case MsgPack::Type::NEGATIVE_INTEGER:
		case MsgPack::Type::FLOAT:
		case MsgPack::Type::BOOLEAN:
		case MsgPack::Type::NIL:
			return true;
		default:
			return false;
	}
}

// Whether a field of this type stores a value other than the one it was given.
bool
stored_differs(FieldType type)
{
	return type == FieldType::uuid || type == FieldType::date || type == FieldType::datetime;
}


// A msgpack stream into a reused string.
struct StoredBytes {
	std::string bytes;

	void write(const char* data, std::size_t size) {
		bytes.append(data, size);
	}
};

}  // namespace


std::shared_ptr<const IndexPlan>
Schema::get_plan()
{
	const auto& root = *schema;
	const auto cached = std::static_pointer_cast<const SchemaCache>(root.get_data());
	if (cached && cached->kind == SchemaCache::Kind::plan) {
		return std::static_pointer_cast<const IndexPlan>(cached);
	}
	auto plan = build_plan();
	root.set_data(plan);
	return plan;
}


// Feeds and completes each field of the root as the general walk does for a document with no reserved keys, once,
// never through the mutable schema: a field the schema does not fix a type for is not in the plan.
std::shared_ptr<const IndexPlan>
Schema::build_plan()
{
	L_CALL("Schema::build_plan()");

	auto plan = std::make_shared<IndexPlan>();
	auto saved = std::move(specification);

	const MsgPack& root = *schema;
	specification = default_spc;
	specification.slot = DB_SLOT_ROOT;
	dispatch_feed_properties(root);
	const specification_t root_spc = specification;

	if (root.is_map()) {
		plan->fields.reserve(root.size());
		const auto it_e = root.end();
		for (auto it = root.begin(); it != it_e; ++it) {
			const auto name = it->str_view();
			const bool candidate = name == ID_FIELD_NAME || name == VERSION_FIELD_NAME
				|| (is_valid(name) && name.find(DB_OFFSPRING_UNION) == std::string_view::npos);
			if (!candidate) {
				continue;
			}
			specification = root_spc;
			restart_specification();
			const MsgPack* properties = &root;
			if (!feed_subproperties(properties, name)) {
				continue;
			}
			update_prefixes();
			if (!specification.flags.concrete) {
				continue;
			}
			complete_specification(MsgPack());
			if (!plannable(specification)) {
				continue;
			}
			FieldPlan field;
			field.name.assign(name);
			field.type = specification.sep_types[SPC_CONCRETE_TYPE];
			field.store = specification.flags.store;
			if (specification.partial_index_spcs.empty()) {
				field.emit.push_back(specification);
			} else {
				for (const auto& index_spc : specification.partial_index_spcs) {
					auto emit = specification;
					emit.update(index_spc);
					field.emit.push_back(std::move(emit));
				}
			}
			field.spc = std::move(specification);
			plan->fields.push_back(std::move(field));
		}
	}

	if (mut_schema) {
		// Read only: a completion that writes the schema leaves no plan.
		mut_schema.reset();
		plan->fields.clear();
	}
	for (const auto& field : plan->fields) {
		plan->by_name.emplace(field.name, &field);
	}

	specification = std::move(saved);
	return plan;
}


// The walk of a document's root fields by the plan. It takes the document whole or not at all: false, with nothing
// done, when the root or any field is one the plan does not cover, and the general walk takes it.
bool
Schema::plan_walk(const IndexPlan& plan, engine::Document& doc, MsgPack& data, const Fields& fields)
{
	L_CALL("Schema::plan_walk(<plan>, <doc>, <data>, <fields>)");

	if (!specification.flags.concrete || specification.flags.is_namespace || !specification.flags.recurse
		|| specification.sep_types[SPC_CONCRETE_TYPE] != FieldType::object) {
		return false;
	}

	static thread_local std::vector<const FieldPlan*> planned;
	planned.clear();
	std::size_t stored = 0;
	for (const auto& [name, value] : fields) {
		if (is_comment(name)) {
			planned.push_back(nullptr);
			continue;
		}
		const auto* field = plan.find(name);
		if (field == nullptr || !field->spc.flags.complete || !plain_scalar(*value)) {
			return false;
		}
		if (!specification.ignored.empty() && specification.ignored.count(name) != 0) {
			return false;
		}
		if (field->store) {
			// A repeated stored key is the general walk's error to raise.
			for (std::size_t j = 0; j < planned.size(); ++j) {
				if (planned[j] == field) {
					return false;
				}
			}
			++stored;
		}
		planned.push_back(field);
	}

	// The stored object, packed once in walk order: the bytes MsgPack::serialize gives for the tree the general
	// walk builds by inserts.
	static thread_local StoredBytes out;
	out.bytes.clear();
	msgpack::packer<StoredBytes> pk(out);
	if (stored != 0) {
		pk.pack_map(static_cast<uint32_t>(stored));
	}
	std::size_t i = 0;
	for (const auto& [name, value] : fields) {
		const auto* field = planned[i++];
		if (field == nullptr) {
			continue;
		}
		if (field->store) {
			pk.pack_str(static_cast<uint32_t>(name.size()));
			pk.pack_str_body(name.data(), static_cast<uint32_t>(name.size()));
			if (value->is_null() || !stored_differs(field->type)) {
				pk.pack(*value);
			} else {
				pk.pack(stored_value(field->type, *value));
			}
		}
		if (!value->is_null()) {
			for (const auto& emit : field->emit) {
				index_item(doc, emit, *value, 0);
			}
		}
	}
	if (stored != 0) {
		data = MsgPack::unserialize(out.bytes);
	}
	return true;
}
