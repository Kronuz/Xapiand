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

// Whether an object field of this specification is walked into exactly as its fields' walks, with nothing written
// back to the schema.
bool
plannable_object(const specification_t& spc)
{
	return spc.flags.concrete && spc.flags.recurse && spc.sep_types[SPC_CONCRETE_TYPE] == FieldType::object
		&& spc.sep_types[SPC_FOREIGN_TYPE] != FieldType::foreign && spc.endpoint.empty()
		&& !spc.flags.is_namespace && !spc.flags.partial_paths && !spc.flags.inside_namespace
		&& !spc.flags.uuid_field
#ifdef XAPIAND_LUA
		&& !spc.script
#endif
		;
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


// Feeds the root as the general walk does for a document with no reserved keys, and its fields below, once, never
// through the mutable schema: a field the schema does not fix a type for is not in the plan.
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
	plan->usable = specification.flags.concrete && specification.flags.recurse && !specification.flags.is_namespace
		&& specification.sep_types[SPC_CONCRETE_TYPE] == FieldType::object
#ifdef XAPIAND_LUA
		&& !specification.script
#endif
		;
	plan->root.spc = specification;
	plan->root.type = FieldType::object;
	plan->root.store = specification.flags.store;
	plan->spc_id = get_data_id();

	if (root.is_map()) {
		build_plan_fields(*plan, plan->root, root, true);
	}

	if (mut_schema) {
		// Read only: a completion that writes the schema leaves no plan.
		mut_schema.reset();
		plan->usable = false;
	}
	plan->id = plan->root.find(ID_FIELD_NAME);
	plan->version = plan->root.find(VERSION_FIELD_NAME);

	specification = std::move(saved);
	return plan;
}


// Plans each field of `properties` from its parent's specification, as the general walk reaches it: restarted, fed
// and its prefixes updated. A typed scalar's specification is completed; a typed object's fields are planned below
// it. A field its parent ignores, or any field of a parent that does not recurse, is stored whole by the general
// walk: it is not planned.
void
Schema::build_plan_fields(IndexPlan& plan, FieldPlan& parent, const MsgPack& properties, bool root)
{
	L_CALL("Schema::build_plan_fields(<plan>, {}, <properties>, {})", repr(parent.name), root);

	if (!parent.spc.flags.recurse) {
		return;
	}
	const auto it_e = properties.end();
	for (auto it = properties.begin(); it != it_e; ++it) {
		const auto name = it->str_view();
		const bool candidate = (root && (name == ID_FIELD_NAME || name == VERSION_FIELD_NAME))
			|| (is_valid(name) && name.find(DB_OFFSPRING_UNION) == std::string_view::npos
				&& parent.spc.ignored.count(std::string(name)) == 0);
		if (!candidate) {
			continue;
		}
		specification = parent.spc;
		restart_specification();
		const MsgPack* field_properties = &properties;
		if (!feed_subproperties(field_properties, name)) {
			continue;
		}
		update_prefixes();
		if (!specification.flags.concrete) {
			continue;
		}
		FieldPlan field;
		field.type = specification.sep_types[SPC_CONCRETE_TYPE];
		field.store = specification.flags.store;
		field.array = specification.sep_types[SPC_ARRAY_TYPE] == FieldType::array;
		if (field.object()) {
			if (!plannable_object(specification)) {
				continue;
			}
			field.spc = std::move(specification);
			auto& node = plan.nodes.emplace_back(std::move(field));
			node.name.assign(name);
			parent.children.emplace(node.name, &node);
			build_plan_fields(plan, node, *field_properties, false);
			continue;
		}
		complete_specification(MsgPack());
		if (!plannable(specification)) {
			continue;
		}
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
		auto& node = plan.nodes.emplace_back(std::move(field));
		node.name.assign(name);
		parent.children.emplace(node.name, &node);
	}
}


namespace {

const MsgPack nil_version = MsgPack::NIL();

}  // namespace


// Whether the plan covers the document whole, decided on its raw keys before any root work: every key is a comment,
// `_id` with a scalar, or a planned field with a value its plan node takes (plan_cover). Records the walk order: the
// object's keys, then `_id` when it has none, then `_version` (null), as the general walk appends them. No key
// repeats: MsgPack's fill keeps a repeated key once, with its last value, before any iteration reads it
// (tests/test_indexing_restructure_keys.cc).
bool
Schema::plan_covers(const IndexPlan& plan, const MsgPack& object)
{
	L_CALL("Schema::plan_covers(<plan>, <object>)");

	if (!plan.usable || plan.id == nullptr || plan.version == nullptr || !object.is_map()) {
		return false;
	}
	planned_.clear();
	if (plan.root.store) {
		planned_.push_back({PlannedStep::Kind::map, 0, &plan.root, nullptr});
	}
	std::uint32_t entries = 0;
	bool touched = false;
	bool has_id = false;
	if (!plan_cover_fields(plan.root, object, entries, touched, has_id)) {
		return false;
	}
	const auto add = [&](const FieldPlan& field, Cover cover) {
		entries += cover == Cover::stored ? 1 : 0;
		touched = touched || field.store;
	};
	if (!has_id) {
		add(*plan.id, plan_cover(*plan.id, nullptr, true, 0));
	}
	add(*plan.version, plan_cover(*plan.version, &nil_version, true, 0));
	if (plan.root.store) {
		// The root's object stays undefined when no stored field writes into it.
		planned_.front().kind = touched ? PlannedStep::Kind::map : PlannedStep::Kind::skip;
		planned_.front().n = entries;
	}
	return true;
}


// Records an object's fields in its key order: comments skipped, each other key a planned field of `field`. Only the
// root plans `_id`: its value must be a scalar and the walk takes the document's id in its place. Counts the stored
// entries, and whether a stored field wrote its key: then the object is a map even if every key is erased.
bool
Schema::plan_cover_fields(const FieldPlan& field, const MsgPack& object, std::uint32_t& entries, bool& touched, bool& has_id)
{
	const auto it_e = object.end();
	for (auto it = object.begin(); it != it_e; ++it) {
		const auto name = it->str_view();
		const auto& value = it.value();
		if (is_comment(name)) {
			continue;
		}
		const MsgPack* child_value = &value;
		const FieldPlan* child = nullptr;
		if (name == ID_FIELD_NAME) {
			if (!plain_scalar(value)) {
				return false;
			}
			child = field.find(name);
			child_value = nullptr;
			has_id = true;
		} else if (!is_reserved(name)) {
			child = field.find(name);
		}
		if (child == nullptr) {
			return false;
		}
		const auto cover = plan_cover(*child, child_value, true, 0);
		if (cover == Cover::miss) {
			return false;
		}
		entries += cover == Cover::stored ? 1 : 0;
		touched = touched || child->store;
	}
	return true;
}


// Records the general walk of `value` under `field`: an object's entry when `keyed`, else an array's item at `pos`.
// A scalar or null is one item; a map walks the object's fields; an array walks its items in place. A null value
// pointer stands for the document's id. An object entry no stored field writes into stays undefined, and the general
// walk erases it; an array item that would be left undefined is not covered.
Schema::Cover
Schema::plan_cover(const FieldPlan& field, const MsgPack* value, bool keyed, std::uint32_t pos)
{
	const bool store = field.store;
	const auto key_at = planned_.size();
	if (store && keyed) {
		planned_.push_back({PlannedStep::Kind::key, 0, &field, nullptr});
	}
	if (value == nullptr || plain_scalar(*value)) {
		if (value != nullptr && !value->is_null() && field.object()) {
			return Cover::miss;
		}
		planned_.push_back({PlannedStep::Kind::item, pos, &field, value});
		return store ? Cover::stored : Cover::unstored;
	}
	if (value->is_map()) {
		if (!field.object()) {
			return Cover::miss;   // a cast object or `_value`
		}
		const auto head_at = planned_.size();
		if (store) {
			planned_.push_back({PlannedStep::Kind::map, 0, &field, nullptr});
		}
		std::uint32_t entries = 0;
		bool touched = false;
		bool has_id = false;
		if (!plan_cover_fields(field, *value, entries, touched, has_id)) {
			return Cover::miss;
		}
		if (!store) {
			return Cover::unstored;
		}
		if (!touched && !value->empty()) {
			if (!keyed) {
				return Cover::miss;
			}
			planned_[key_at].kind = PlannedStep::Kind::skip;
			planned_[head_at].kind = PlannedStep::Kind::skip;
			return Cover::unstored;
		}
		planned_[head_at].n = entries;
		return Cover::stored;
	}
	if (value->is_array()) {
		if (!field.array) {
			return Cover::miss;
		}
		if (store) {
			planned_.push_back({PlannedStep::Kind::array, static_cast<std::uint32_t>(value->size()), &field, nullptr});
		}
		std::uint32_t item_pos = 0;
		for (const auto& item : *value) {
			if (plan_cover(field, &item, false, item_pos++) == Cover::miss) {
				return Cover::miss;
			}
		}
		return store ? Cover::stored : Cover::unstored;
	}
	return Cover::miss;
}


// The walk plan_covers recorded: the stored object packed once in walk order, the root's map first, and each item's
// terms and values emitted through index_item under each emission specification, at its array position. A null is
// stored and indexes nothing. Returns the stored object.
MsgPack
Schema::plan_walk(engine::Document& doc, const MsgPack& document_id)
{
	L_CALL("Schema::plan_walk(<doc>, {})", document_id.to_string());

	// The stored object, packed once in walk order: the bytes MsgPack::serialize gives for the tree the general
	// walk builds by inserts.
	static thread_local StoredBytes out;
	out.bytes.clear();
	msgpack::packer<StoredBytes> pk(out);
	for (const auto& step : planned_) {
		const auto& field = *step.field;
		switch (step.kind) {
			case PlannedStep::Kind::key:
				pk.pack_str(static_cast<uint32_t>(field.name.size()));
				pk.pack_str_body(field.name.data(), static_cast<uint32_t>(field.name.size()));
				break;
			case PlannedStep::Kind::map:
				pk.pack_map(step.n);
				break;
			case PlannedStep::Kind::array:
				pk.pack_array(step.n);
				break;
			case PlannedStep::Kind::skip:
				break;
			case PlannedStep::Kind::item: {
				const auto& value = step.value != nullptr ? *step.value : document_id;
				if (field.store) {
					// Packs the value's msgpack::object: Kronuz/msgpack's pack<MsgPack> adaptor recurses into itself.
					if (value.is_null() || !stored_differs(field.type)) {
						pk.pack(msgpack::object(value));
					} else if (field.type == FieldType::uuid) {
						pk.pack(msgpack::object(stored_value(field.type, value)));
					} else {
						pk.pack(stored_datetime(value));
					}
				}
				if (!value.is_null()) {
					for (const auto& emit : field.emit) {
						index_item(doc, emit, value, step.n);
					}
				}
				break;
			}
		}
	}
	return out.bytes.empty() ? MsgPack() : MsgPack::unserialize(out.bytes);
}
