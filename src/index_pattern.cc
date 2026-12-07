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


#include "index_pattern.h"

#include <algorithm>               // for std::sort, std::unique, std::any_of
#include <cstdint>                 // for std::uint32_t
#include <iterator>                // for std::make_move_iterator
#include <string>                  // for std::to_string

#include "engine/error.h"          // for Error, errc


namespace index_pattern {

void
too_many(std::size_t limit)
{
	throw engine::Error(engine::errc::invalid, "A search can read at most " + std::to_string(limit) + " indexes (--max-search-indexes) and these patterns name more; narrow the index pattern");
}

void
too_much_work(std::size_t limit, const char* what)
{
	throw engine::Error(engine::errc::invalid, "A search can look through at most " + std::to_string(limit) + " " + what + " (--max-search-indexes), and spend " + std::to_string(limit * steps_per_visit) + " steps matching them; these patterns need more; narrow the index pattern");
}


namespace {

// The length of the character at `s[i]`: a well-formed UTF-8 sequence, else the one byte.
std::size_t
unit(std::string_view s, std::size_t i) noexcept
{
	const auto c = static_cast<unsigned char>(s[i]);
	const std::size_t len = c < 0x80 ? 1 : (c >= 0xc2 && c <= 0xdf) ? 2 : (c >= 0xe0 && c <= 0xef) ? 3 : (c >= 0xf0 && c <= 0xf4) ? 4 : 1;
	if (i + len > s.size()) {
		return 1;
	}
	for (std::size_t k = 1; k < len; ++k) {
		if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) {
			return 1;
		}
	}
	return len;
}

std::uint32_t
code(std::string_view s, std::size_t i, std::size_t len) noexcept
{
	const auto c = static_cast<unsigned char>(s[i]);
	if (len == 1) {
		return c;
	}
	std::uint32_t cp = c & (0xff >> (len + 1));
	for (std::size_t k = 1; k < len; ++k) {
		cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
	}
	return cp;
}

// Whether the character `cp` is a member of the class `pattern[open, end)` (`[`, members, `]`).
bool
in_class(std::string_view pattern, std::size_t open, std::size_t end, std::uint32_t cp, std::size_t& steps) noexcept
{
	std::size_t i = open + 1;
	const std::size_t close = end - 1;
	bool negated = false;
	if (pattern[i] == '!' || pattern[i] == '^') {
		negated = true;
		++i;
	}
	bool found = false;
	while (i < close) {
		++steps;
		auto len = unit(pattern, i);
		const auto lo = code(pattern, i, len);
		auto hi = lo;
		i += len;
		if (i + 1 < close && pattern[i] == '-') {
			len = unit(pattern, i + 1);
			hi = code(pattern, i + 1, len);
			i += 1 + len;
		}
		found = found || (lo <= cp && cp <= hi);
	}
	return found != negated;
}

// Whether `name` is a segment `pattern` (one segment, no `/`) stands for: the two-pointer match, remembering the last
// `*` to retry from, so it never takes more than the pattern's length times the name's.
bool
match_segment(std::string_view pattern, std::string_view name, std::size_t& steps) noexcept
{
	constexpr auto none = std::string_view::npos;
	std::size_t p = 0, n = 0, star = none, mark = 0;
	while (n < name.size()) {
		++steps;
		if (p < pattern.size()) {
			const char c = pattern[p];
			if (c == '*') {
				while (p < pattern.size() && pattern[p] == '*') {
					++p;
				}
				star = p;
				mark = n;
				continue;
			}
			const auto len = unit(name, n);
			if (c == '?') {
				++p;
				n += len;
				continue;
			}
			if (c == '[') {
				const auto end = class_end(pattern, p);
				if (end != none) {
					steps += end - p;
					if (in_class(pattern, p, end, code(name, n, len), steps)) {
						p = end;
						n += len;
						continue;
					}
					goto retry;
				}
			}
			if (c == name[n]) {
				++p;
				++n;
				continue;
			}
		}
	retry:
		if (star == none) {
			return false;
		}
		p = star;
		mark += unit(name, mark);
		n = mark;
	}
	while (p < pattern.size() && pattern[p] == '*') {
		++p;
		++steps;
	}
	return p == pattern.size();
}

}  // namespace


Glob::Glob(std::string_view pattern)
{
	if (pattern.size() > max_pattern_size) {
		oversize_ = true;
		return;
	}
	for (std::size_t from = 0;;) {
		const auto cut = pattern.find('/', from);
		const auto text = pattern.substr(from, cut == std::string_view::npos ? cut : cut - from);
		const bool globstar = text == "**";
		if (!(globstar && !segments_.empty() && segments_.back().globstar)) {   // `**/**` is `**`
			segments_.push_back({text, globstar});
		}
		if (cut == std::string_view::npos) {
			break;
		}
		from = cut + 1;
	}
}

void
Glob::add(States& states, std::size_t position) const noexcept
{
	states.set(position);
	while (position < segments_.size() && segments_[position].globstar) {   // a `**` may match no segment
		states.set(++position);
	}
}

Glob::States
Glob::start() const
{
	States states;
	if (!oversize_) {
		add(states, 0);
	}
	return states;
}

Glob::States
Glob::step(const States& from, std::string_view segment, std::size_t& steps) const
{
	States next;
	for (std::size_t i = 0; i < segments_.size(); ++i) {
		if (!from.test(i)) {
			continue;
		}
		++steps;
		if (segments_[i].globstar) {
			add(next, i);
		} else if (match_segment(segments_[i].text, segment, steps)) {
			add(next, i + 1);
		}
	}
	return next;
}

bool
match(std::string_view pattern, std::string_view name, std::size_t& steps)
{
	const Glob glob(pattern);
	auto states = glob.start();
	for (std::size_t from = 0; states.any(); ) {
		const auto cut = name.find('/', from);
		states = glob.step(states, name.substr(from, cut == std::string_view::npos ? cut : cut - from), steps);
		if (cut == std::string_view::npos) {
			return glob.accepts(states);
		}
		from = cut + 1;
	}
	return false;
}


namespace {

// A name with a segment that starts with `.`: the node's own, which no pattern lists.
bool
hidden(std::string_view name) noexcept
{
	return name.starts_with('.') || name.find("/.") != std::string_view::npos;
}

void
sort_unique(std::vector<std::string>& names)
{
	std::sort(names.begin(), names.end());
	names.erase(std::unique(names.begin(), names.end()), names.end());
}

}  // namespace


Items
parse(std::span<const std::string> items, const Bounds& bounds, const char* what)
{
	Items parsed;
	std::vector<std::string> plain;
	for (const auto& item : items) {
		if (item.size() > max_pattern_size) {
			throw engine::Error(engine::errc::invalid, "An index pattern is at most " + std::to_string(max_pattern_size) + " bytes");
		}
		if (item.size() > 1 && item[0] == '-') {
			parsed.excluded.push_back(item.substr(1));
		} else if (is_wildcard(item)) {
			parsed.wanted.push_back(item == "_all" ? std::string("**") : item);
		} else {
			plain.push_back(item);
		}
	}
	sort_unique(plain);
	sort_unique(parsed.wanted);
	sort_unique(parsed.excluded);
	if (parsed.wanted.size() + parsed.excluded.size() > max_patterns) {
		throw engine::Error(engine::errc::invalid, "A search names at most " + std::to_string(max_patterns) + " index patterns (wildcards and exclusions together)");
	}
	for (auto& item : plain) {   // tested against the exclusions: at most a URL of names, 32 patterns, counted too
		const bool removed = std::any_of(parsed.excluded.begin(), parsed.excluded.end(), [&](const std::string& pattern) { return match(pattern, item, parsed.steps); });
		if (parsed.steps > bounds.steps) {
			too_much_work(bounds.visits, what);
		}
		if (!removed) {
			parsed.names.push_back(std::move(item));
		}
	}
	if (parsed.names.size() > bounds.names) {
		too_many(bounds.names);
	}
	return parsed;
}


std::vector<std::string>
merged(Items& parsed, std::vector<std::string>& found, const Bounds& bounds)
{
	auto names = std::move(parsed.names);
	names.insert(names.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
	sort_unique(names);
	if (names.size() > bounds.names) {
		too_many(bounds.names);
	}
	return names;
}


std::string
literal_prefix(std::string_view pattern)
{
	if (pattern == "_all") {
		return {};
	}
	for (std::size_t i = 0; i < pattern.size(); ++i) {
		if (pattern[i] == '*' || pattern[i] == '?' || (pattern[i] == '[' && class_end(pattern, i) != std::string_view::npos)) {
			// A `**` segment may match none: `a/**` names `a`, so the `/` before it is no part of the prefix.
			const bool globstar = pattern.substr(i, 2) == "**" && (i + 2 == pattern.size() || pattern[i + 2] == '/');
			return std::string(pattern.substr(0, globstar && i > 0 && pattern[i - 1] == '/' ? i - 1 : i));
		}
	}
	return std::string(pattern);
}


std::vector<std::string>
expand(std::span<const std::string> items, const Bounds& bounds, const Source& source, const Checkpoint& checkpoint)
{
	auto parsed = parse(items, bounds, names_work);
	std::vector<std::string> found;   // apart from the plain names, so a name in both counts once
	if (!parsed.wanted.empty()) {
		std::vector<std::string> prefixes;
		for (const auto& pattern : parsed.wanted) {
			prefixes.push_back(literal_prefix(pattern));
		}
		sort_unique(prefixes);
		std::vector<std::string> read;   // sorted, a prefix that extends a kept one reads nothing new
		for (auto& prefix : prefixes) {
			if (read.empty() || !prefix.starts_with(read.back())) {
				read.push_back(std::move(prefix));
			}
		}
		std::size_t visits = 0;
		std::size_t steps = parsed.steps;
		const auto listed = [&](const std::string& name) {
			if (hidden(name)) {
				return false;
			}
			const auto matches = [&](const std::string& pattern) { return match(pattern, name, steps); };
			return std::any_of(parsed.wanted.begin(), parsed.wanted.end(), matches) && std::none_of(parsed.excluded.begin(), parsed.excluded.end(), matches);
		};
		for (const auto& prefix : read) {
			const auto names = source(prefix, bounds.visits - visits + 1);
			for (const auto& name : names) {
				if (++visits > bounds.visits) {
					too_much_work(bounds.visits, names_work);
				}
				if (checkpoint) {
					checkpoint();
				}
				if (listed(name)) {
					found.push_back(name);
				}
				if (steps > bounds.steps) {
					too_much_work(bounds.visits, names_work);
				}
			}
		}
	}
	return merged(parsed, found, bounds);
}

}  // namespace index_pattern
