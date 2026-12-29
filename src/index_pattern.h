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

#include <bitset>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The index names a search may give as a pattern, a glob over the segments of an index path (the parts between `/`):
//
//   *     any run of bytes inside one segment, none included; it never matches `/`
//   ?     one character (a UTF-8 sequence) inside a segment
//   [..]  one character of a class inside a segment: `[abc]`, `[a-f]`, `[!x]` or `[^x]` (not x); a `]` first in the
//         class is a member, a `-` last is a member, and a `[` with no closing `]` is a plain `[`
//   **    a whole segment: any number of segments, none included, so `**/some-??` finds `some-ab` at any depth and
//         `logs/**` finds `logs` and everything below it
//
// `_all` is `**`. An item that starts with `-` removes the names it matches from the result wherever it stands in the
// list. A name that starts with `.` (the node's own indexes) is never listed by a pattern; it is searched by naming it.
// An index may hold other indexes: `twitter` and `twitter/user` are both listed by `**`, and `twitter*` lists only the
// first.
namespace index_pattern {

// The longest pattern: matching a segment backtracks over it, so its cost is the pattern's length times the name's.
inline constexpr std::size_t max_pattern_size = 256;

// Where the class `[...]` that opens at `pattern[open]` ends (the index just past its `]`), or npos when it is no class.
inline std::size_t
class_end(std::string_view pattern, std::size_t open) noexcept
{
	std::size_t i = open + 1;
	if (i < pattern.size() && (pattern[i] == '!' || pattern[i] == '^')) {
		++i;
	}
	if (i < pattern.size() && pattern[i] == ']') {
		++i;
	}
	const auto close = pattern.find(']', i);
	return close == std::string_view::npos ? close : close + 1;
}

inline bool
is_wildcard(std::string_view item) noexcept
{
	if (item == "_all" || item.find_first_of("*?") != std::string_view::npos) {
		return true;
	}
	for (auto open = item.find('['); open != std::string_view::npos; open = item.find('[', open + 1)) {
		if (class_end(item, open) != std::string_view::npos) {
			return true;
		}
	}
	return false;
}

// A pattern as a small automaton over the segments of a path: a position for each segment of the pattern, and the set of
// positions a path prefix leaves live. A `**` is a loop on its position (and may be skipped). The set moves one segment at
// a time, so a walk down a tree carries the set of each directory to its entries, and the work for an entry is the
// pattern's segments, however many `**` it holds. `steps` grows by the work done (a position tried, a byte of the name
// walked, a member of a class read), for a caller that bounds the total.
class Glob {
public:
	static constexpr std::size_t max_segments = max_pattern_size + 1;   // `////...`: a segment on either side of each `/`
	using States = std::bitset<max_segments + 1>;

	// `pattern` must outlive the Glob. A pattern past `max_pattern_size` matches nothing.
	explicit Glob(std::string_view pattern);

	// The live positions before any segment.
	States start() const;
	// The live positions after `segment`, from those before it.
	States step(const States& from, std::string_view segment, std::size_t& steps) const;
	// Whether the path read so far is one the pattern matches.
	bool accepts(const States& states) const noexcept { return states.test(segments_.size()); }
	// Whether a longer path can still match: some segment of the pattern is yet to be matched.
	bool live(const States& states) const noexcept { return states.count() > (accepts(states) ? 1u : 0u); }

private:
	struct Segment {
		std::string_view text;
		bool globstar;
	};
	void add(States& states, std::size_t position) const noexcept;

	std::vector<Segment> segments_;
	bool oversize_ = false;
};

// Whether `name` (an index path) is one `pattern` stands for.
bool match(std::string_view pattern, std::string_view name, std::size_t& steps);

inline bool
match(std::string_view pattern, std::string_view name)
{
	std::size_t steps = 0;
	return match(pattern, name, steps);
}

// The longest list of patterns (wildcards and exclusions together) a search may name. An expansion tests every name it
// reads against every pattern, so this bounds the work per name.
inline constexpr std::size_t max_patterns = 32;

// What one expansion may spend. `names` and `visits` are both `--max-search-indexes`: `names` bounds the indexes the
// patterns name, and `visits` the recorded names an expansion reads to find them, matching or not (a pattern and its own
// exclusion match nothing and still read their prefix), so the work has a number whatever the patterns say. `steps`
// bounds the work of matching (`steps_per_visit` for each name it may read): a pattern that backtracks over a long name
// costs the pattern's size times the name's.
inline constexpr std::size_t steps_per_visit = 4096;

struct Bounds {
	std::size_t names;
	std::size_t visits;
	std::size_t steps;
	Bounds(std::size_t names_, std::size_t visits_) noexcept : names(names_), visits(visits_), steps(visits_ * steps_per_visit) { }
	Bounds(std::size_t names_, std::size_t visits_, std::size_t steps_) noexcept : names(names_), visits(visits_), steps(steps_) { }
};

// What an expansion counts as its work, for the 400 that names it.
inline constexpr const char* names_work = "index names";

// Called before each name an expansion reads; it may throw to stop it.
using Checkpoint = std::function<void()>;

// The 400s of the bounds: more names than `limit`, or more work (`what`, and the steps it allows) than `limit`.
[[noreturn]] void too_many(std::size_t limit);
[[noreturn]] void too_much_work(std::size_t limit, const char* what);

// A search's items, split once for every source of names: the plain names no exclusion removes (they stand for
// themselves and are not looked up), the wanted patterns (`_all` as `**`) and the exclusions, each sorted with no
// repeats. `steps` is the matching the plain names took. Raises errc::invalid (a 400) for a pattern longer than
// `max_pattern_size`, more than `max_patterns` of them, plain names past `bounds.names`, or steps past `bounds.steps`
// (`what` names the source's work).
struct Items {
	std::vector<std::string> names;
	std::vector<std::string> wanted;
	std::vector<std::string> excluded;
	std::size_t steps = 0;
};
Items parse(std::span<const std::string> items, const Bounds& bounds, const char* what);

// The plain names and the names a source `found` for the patterns, sorted with no repeats; past `bounds.names`, a 400.
std::vector<std::string> merged(Items& parsed, std::vector<std::string>& found, const Bounds& bounds);

// The literal bytes a pattern's names start with, those before its first wildcard (`_all`: none): the prefix an
// expansion reads the root's records by.
std::string literal_prefix(std::string_view pattern);

// Where an expansion reads names: the recorded index paths that start with `prefix`, sorted, at most `limit` of them
// (docs/mechanisms/distributed-search.md, "Patterns from the root").
using Source = std::function<std::vector<std::string>(const std::string& prefix, std::size_t limit)>;

// The indexes `items` name: a plain item stands for itself, `_all` and a pattern for the names `source` gives for its
// literal prefix that it matches, and `-item` removes names. A name with a segment that starts with `.` is never listed
// by a pattern. Equal items count once, and one read serves every pattern whose prefix extends another's. The names are
// sorted and have no repeats. Raises errc::invalid (a 400) when a pattern is longer than `max_pattern_size`, there are
// more than `max_patterns` of them, the names pass `bounds.names`, or the expansion reads more than `bounds.visits`
// names or spends more than `bounds.steps` matching them.
std::vector<std::string> expand(std::span<const std::string> items, const Bounds& bounds, const Source& source, const Checkpoint& checkpoint = {});

}  // namespace index_pattern
