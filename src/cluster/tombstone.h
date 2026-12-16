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

#pragma once

// An index record's attributes while its delete drops its replicas (docs/design/shard-group-host/routed-write.md,
// "The cluster delete"): byte 0xc1, which starts no MsgPack value, then each holder that has not acked, 8 bytes
// big-endian, in ascending order.

#include <algorithm>    // for std::sort, std::unique
#include <cstdint>      // for std::uint64_t
#include <optional>     // for std::optional
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

namespace cluster {

inline constexpr char tombstone_byte = '\xc1';

inline bool
tombstoned(std::string_view attributes) noexcept
{
	return !attributes.empty() && attributes.front() == tombstone_byte;
}

// The tombstone naming `holders`.
inline std::string
tombstone(std::vector<std::uint64_t> holders)
{
	std::sort(holders.begin(), holders.end());
	holders.erase(std::unique(holders.begin(), holders.end()), holders.end());
	std::string out(1, tombstone_byte);
	for (const auto node : holders) {
		for (int i = 7; i >= 0; --i) {
			out.push_back(static_cast<char>((node >> (8 * i)) & 0xff));
		}
	}
	return out;
}

// The holders a tombstone names; none when `attributes` are no tombstone or not whole.
inline std::optional<std::vector<std::uint64_t>>
tombstone_holders(std::string_view attributes)
{
	if (!tombstoned(attributes) || (attributes.size() - 1) % 8 != 0) {
		return std::nullopt;
	}
	std::vector<std::uint64_t> out;
	for (std::size_t at = 1; at < attributes.size(); at += 8) {
		std::uint64_t node = 0;
		for (std::size_t i = 0; i < 8; ++i) {
			node = (node << 8) | static_cast<unsigned char>(attributes[at + i]);
		}
		out.push_back(node);
	}
	return out;
}

}  // namespace cluster
