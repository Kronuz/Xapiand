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

#include "engine/document.h"

#include <algorithm>               // for std::max
#include <functional>              // for std::hash
#include <string>                  // for std::string

#include "engine/error.h"          // for Error, errc
#include "engine/strata/document.h"  // for engine::strata::new_native, unserialize_document


// A document is built in the representation of the engine that will write it (engine-write-path.md).

engine::Document::Document() : Document(std::pmr::get_default_resource()) { }


engine::Document::Document(std::pmr::memory_resource* resource) : native_(strata::new_native(resource)), fields_(resource), table_(resource) { }


engine::Document::Document(const Document& other, std::pmr::memory_resource* resource) :
	native_(other.native_->clone_into(resource)),
	fields_(other.fields_, resource),
	table_(other.table_, resource)
{
}


namespace {

// Up to this many fields a name is found by comparing each, with no table.
constexpr std::size_t linear_fields = 16;

std::size_t
hash_of(std::string_view name) noexcept
{
	return std::hash<std::string_view>{}(name);
}

}  // namespace


void
engine::Document::rebuild(std::size_t slots)
{
	table_.assign(slots, 0);
	const std::size_t mask = slots - 1;
	for (std::size_t id = 0; id < fields_.size(); ++id) {
		auto at = hash_of(fields_[id].name) & mask;
		while (table_[at]) {
			at = (at + 1) & mask;
		}
		table_[at] = static_cast<std::uint32_t>(id + 1);
	}
}


engine::FieldRef
engine::Document::field(std::string_view name, FieldKind kind)
{
	assert(native_->writable());   // D3.3: a sealed document's fields stay as they are
	auto id = fields_.size();
	if (table_.empty()) {
		for (std::size_t i = 0; i < fields_.size(); ++i) {
			if (fields_[i].name == name) {
				id = i;
				break;
			}
		}
	} else {
		const std::size_t mask = table_.size() - 1;
		for (auto at = hash_of(name) & mask; table_[at]; at = (at + 1) & mask) {
			if (fields_[table_[at] - 1].name == name) {
				id = table_[at] - 1;
				break;
			}
		}
	}
	if (id < fields_.size()) {
		auto& known = fields_[id];
		if (kind > known.kind) {
			known.kind = kind;
		}
		return FieldRef{static_cast<std::uint32_t>(id)};
	}
	fields_.emplace_back(name, kind, static_cast<std::uint32_t>(id));
	if (fields_.size() > linear_fields) {
		if (table_.size() < fields_.size() * 2) {
			rebuild(std::max<std::size_t>(table_.size() * 2, 64));
		} else {
			const std::size_t mask = table_.size() - 1;
			auto at = hash_of(name) & mask;
			while (table_[at]) {
				at = (at + 1) & mask;
			}
			table_[at] = static_cast<std::uint32_t>(id + 1);
		}
	}
	return FieldRef{static_cast<std::uint32_t>(id)};
}


engine::Document
engine::Document::unserialize(std::string_view serialized)
{
	return strata::unserialize_document(serialized);
}


engine::Document
engine::Document::logged(const PreparedWrite& prepared) const
{
	thread_local std::string scratch;
	serialize_into(scratch, prepared);
	return unserialize(scratch);
}
