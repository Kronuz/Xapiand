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
#include "reserved/reserved.h"                    // for is_valid, is_comment, is_reserved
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
	plan->usable = root_spc.flags.concrete && root_spc.flags.recurse && !root_spc.flags.is_namespace
		&& root_spc.sep_types[SPC_CONCRETE_TYPE] == FieldType::object
#ifdef XAPIAND_LUA
		&& !root_spc.script
#endif
		;
	plan->root_ignored = root_spc.ignored;
	plan->spc_id = get_data_id();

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
	plan->id = plan->find(ID_FIELD_NAME);
	plan->version = plan->find(VERSION_FIELD_NAME);
	plan->root = root_spc;

	specification = std::move(saved);
	return plan;
}


namespace {

const MsgPack nil_version = MsgPack::NIL();

}  // namespace


// Whether the plan covers the document whole, decided on its raw keys before any root work: every key is a comment,
// `_id` with a scalar, or a planned field with a scalar, and no stored key repeats. Records the walk order: the
// object's keys, then `_id` when it has none, then `_version` (null), as the general walk appends them.
bool
Schema::plan_covers(const IndexPlan& plan, const MsgPack& object)
{
	L_CALL("Schema::plan_covers(<plan>, <object>)");

	if (!plan.usable || plan.id == nullptr || plan.version == nullptr || !object.is_map()) {
		return false;
	}
	auto& planned = planned_;
	auto& planned_stored = planned_stored_;
	planned.clear();
	planned_stored = 0;
	bool has_id = false;
	const auto add = [&](const FieldPlan* field, const MsgPack* value) {
		if (field->store) {
			for (const auto& p : planned) {
				if (p.field == field) {
					return false;   // a repeated stored key is the general walk's error to raise
				}
			}
			++planned_stored;
		}
		planned.push_back({field, value});
		return true;
	};
	const auto it_e = object.end();
	for (auto it = object.begin(); it != it_e; ++it) {
		const auto name = it->str_view();
		const auto& value = it.value();
		if (is_comment(name)) {
			continue;
		}
		if (!plain_scalar(value)) {
			return false;
		}
		if (name == ID_FIELD_NAME) {
			if (!add(plan.id, nullptr)) {
				return false;
			}
			has_id = true;
			continue;
		}
		const auto* field = is_reserved(name) ? nullptr : plan.find(name);
		if (field == nullptr || plan.ignored(name) || !add(field, &value)) {
			return false;
		}
	}
	if (!has_id && !add(plan.id, nullptr)) {
		return false;
	}
	return add(plan.version, &nil_version);
}


// The walk of the fields plan_covers recorded: per field in order, its stored value packed and its terms and values
// emitted through index_item under each emission specification. A null is stored and indexes nothing. Returns the
// stored object.
MsgPack
Schema::plan_walk(engine::Document& doc, const MsgPack& document_id)
{
	L_CALL("Schema::plan_walk(<doc>, {})", document_id.to_string());

	// The stored object, packed once in walk order: the bytes MsgPack::serialize gives for the tree the general
	// walk builds by inserts.
	static thread_local StoredBytes out;
	out.bytes.clear();
	msgpack::packer<StoredBytes> pk(out);
	if (planned_stored_ != 0) {
		pk.pack_map(static_cast<uint32_t>(planned_stored_));
	}
	for (const auto& [field, value_ptr] : planned_) {
		const auto& value = value_ptr != nullptr ? *value_ptr : document_id;
		if (field->store) {
			const auto& name = field->name;
			pk.pack_str(static_cast<uint32_t>(name.size()));
			pk.pack_str_body(name.data(), static_cast<uint32_t>(name.size()));
			// Packs the value's msgpack::object: Kronuz/msgpack's pack<MsgPack> adaptor recurses into itself.
			if (value.is_null() || !stored_differs(field->type)) {
				pk.pack(msgpack::object(value));
			} else if (field->type == FieldType::uuid) {
				pk.pack(msgpack::object(stored_value(field->type, value)));
			} else {
				pk.pack(stored_datetime(value));
			}
		}
		if (!value.is_null()) {
			for (const auto& emit : field->emit) {
				index_item(doc, emit, value, 0);
			}
		}
	}
	return planned_stored_ != 0 ? MsgPack::unserialize(out.bytes) : MsgPack();
}
