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

// Serialize::exact's identity cases (D92), inline for the walks that read a value in place.

#pragma once

#include <cmath>                                      // for std::isnan
#include <cstdint>                                    // for uint64_t, int64_t
#include <limits>                                     // for std::numeric_limits

#include "database/schema.h"                          // for FieldType
#include "msgpack.h"                                  // for MsgPack


// Whether Serialize::exact gives `value` itself for a field of `type`: a number already of the field's kind, a
// string for a string type, or any value of a type exact leaves to its own reader.
inline bool
exact_unchanged(FieldType type, const MsgPack& value)
{
	switch (type) {
		case FieldType::integer:
		case FieldType::positive:
		case FieldType::floating:
			switch (value.get_type()) {
				case MsgPack::Type::NEGATIVE_INTEGER:  // an int64, of either sign
					return type != FieldType::positive || value.i64() >= 0;
				case MsgPack::Type::POSITIVE_INTEGER:  // a uint64
					return type != FieldType::integer || value.u64() <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
				case MsgPack::Type::FLOAT:
					return type == FieldType::floating && !std::isnan(value.f64());
				default:
					return false;
			}
		case FieldType::keyword:
		case FieldType::text:
		case FieldType::uuid:
			return value.is_string();
		default:
			return true;
	}
}
