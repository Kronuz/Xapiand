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


// The index patterns a search may name (docs/api.md, "Multiple Indexes"): the glob, and the expansion over the root's
// records of the indexes, read by each pattern's literal prefix.

#include "test_harness.h"

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "engine/error.h"
#include "index_pattern.h"
#include "cluster/nested_patterns.h"
#include "opts.h"

namespace {

using index_pattern::expand;
using index_pattern::match;

void test_match() {
	CHECK_TRUE(match("a", "a"));
	CHECK_FALSE(match("a", "ab"));
	CHECK_FALSE(match("ab", "a"));
	CHECK_TRUE(match("*", ""));
	CHECK_TRUE(match("*", "anything at all"));
	CHECK_TRUE(match("test*", "test"));
	CHECK_TRUE(match("test*", "test1"));
	CHECK_FALSE(match("test*", "tes"));
	CHECK_TRUE(match("*test", "mytest"));
	CHECK_FALSE(match("*test", "testy"));
	CHECK_TRUE(match("te*t", "test"));
	CHECK_TRUE(match("te*t", "tet"));
	CHECK_TRUE(match("te*t", "te12t"));
	CHECK_FALSE(match("te*t", "te12"));
	CHECK_TRUE(match("*test*", "a test b"));
	CHECK_TRUE(match("a*b*c", "aXbYc"));
	CHECK_TRUE(match("a*b*c", "abbc"));
	CHECK_FALSE(match("a*b*c", "acb"));
	CHECK_TRUE(match("a**b", "ab"));
	CHECK_FALSE(match("", "a"));
	CHECK_TRUE(match("", ""));
	// A `*` and a `?` stay in one segment of the path.
	CHECK_FALSE(match("a*", "a/b"));
	CHECK_FALSE(match("*", "a/b"));
	CHECK_FALSE(match("*b", "a/b"));
	CHECK_FALSE(match("a?b", "a/b"));
	CHECK_TRUE(match("a/*", "a/b"));
	CHECK_TRUE(match("*/*", "a/b"));
	CHECK_FALSE(match("a/*", "a/b/c"));
	CHECK_FALSE(match("a/*", "a"));
	CHECK_TRUE(match("a*/b*", "ax/by"));
	CHECK_FALSE(match("a*/b*", "ax/cy"));
	CHECK_TRUE(match("some-??", "some-ab"));
	CHECK_FALSE(match("some-??", "some-a"));
	CHECK_FALSE(match("some-??", "some-abc"));
	CHECK_TRUE(match("?", "\xc3\xa9"));          // a character is a UTF-8 sequence
	CHECK_FALSE(match("??", "\xc3\xa9"));
	CHECK_TRUE(match("*\xc3\xa9?", "x\xc3\xa9y"));
	CHECK_TRUE(match("a?c", "a\xe2\x82\xac" "c"));
	// A class is one character of a set.
	CHECK_TRUE(match("[abc]", "b"));
	CHECK_FALSE(match("[abc]", "d"));
	CHECK_FALSE(match("[abc]", "ab"));
	CHECK_TRUE(match("[a-c]x", "bx"));
	CHECK_FALSE(match("[a-c]x", "dx"));
	CHECK_TRUE(match("[!a-c]x", "dx"));
	CHECK_TRUE(match("[^a-c]x", "dx"));
	CHECK_FALSE(match("[!a-c]x", "bx"));
	CHECK_TRUE(match("[]]", "]"));                 // a `]` first is a member
	CHECK_TRUE(match("[!]]", "a"));
	CHECK_FALSE(match("[!]]", "]"));
	CHECK_TRUE(match("[a-]", "-"));                // a `-` last is a member
	CHECK_TRUE(match("[a-]", "a"));
	CHECK_TRUE(match("[\xc3\xa0-\xc3\xbf]", "\xc3\xa9"));   // a range of characters
	CHECK_TRUE(match("a[0-9]*", "a7zz"));
	CHECK_FALSE(match("a[0-9]*", "az"));
	CHECK_TRUE(match("[", "["));                   // no closing `]`: a plain `[`
	CHECK_TRUE(match("a[b", "a[b"));
	CHECK_FALSE(match("a[b", "ab"));
	CHECK_TRUE(match("[]", "[]"));
	CHECK_FALSE(match("[a-c]", "a/c"));            // a class never matches `/`
	CHECK_TRUE(match("*[0-9]", "ab12"));
	CHECK_FALSE(match("*[0-9]", "ab12x"));
	// `**` is a whole segment of any number of segments (none included); inside a segment it is a `*`.
	CHECK_TRUE(match("**", "a"));
	CHECK_TRUE(match("**", "a/b/c"));
	CHECK_TRUE(match("**/some-??", "some-ab"));
	CHECK_TRUE(match("**/some-??", "x/some-ab"));
	CHECK_TRUE(match("**/some-??", "x/y/z/some-ab"));
	CHECK_FALSE(match("**/some-??", "some-abc"));
	CHECK_FALSE(match("**/some-??", "some-ab/x"));
	CHECK_TRUE(match("a/**", "a"));
	CHECK_TRUE(match("a/**", "a/b"));
	CHECK_TRUE(match("a/**", "a/b/c"));
	CHECK_FALSE(match("a/**", "b/a"));
	CHECK_FALSE(match("a/**", "ab"));
	CHECK_TRUE(match("a/**/b", "a/b"));
	CHECK_TRUE(match("a/**/b", "a/x/y/b"));
	CHECK_FALSE(match("a/**/b", "a/x/y/c"));
	CHECK_FALSE(match("a/**/b", "a/x/y/b/c"));
	CHECK_TRUE(match("a**b", "aXb"));
	CHECK_FALSE(match("a**b", "a/b"));
	CHECK_TRUE(match("abc-*", "abc-x"));
	CHECK_FALSE(match("abc-*", "d/abc-x"));       // one level
	// More than one `**`.
	CHECK_TRUE(match("**/some-*/**/nested-??", "some-1/nested-ab"));
	CHECK_TRUE(match("**/some-*/**/nested-??", "x/some-1/y/z/nested-ab"));
	CHECK_TRUE(match("**/some-*/**/nested-??", "x/some-1/some-2/nested-ab"));
	CHECK_FALSE(match("**/some-*/**/nested-??", "x/other/nested-ab"));
	CHECK_FALSE(match("**/some-*/**/nested-??", "some-1/nested-abc"));
	CHECK_FALSE(match("**/some-*/**/nested-??", "nested-ab/some-1"));
	CHECK_TRUE(match("**/a/**/b/**", "a/b"));
	CHECK_TRUE(match("**/a/**/b/**", "x/a/y/b/z"));
	CHECK_FALSE(match("**/a/**/b/**", "b/a"));
	CHECK_TRUE(match("**/**/**/a", "a"));
	CHECK_TRUE(match("**/**/**/a", "x/y/a"));
	CHECK_FALSE(match("**/**/**/a", "x/y/b"));
	// The names: `_all` is `**`, and a `?` or a class makes a pattern.
	CHECK_TRUE(index_pattern::is_wildcard("_all"));
	CHECK_TRUE(index_pattern::is_wildcard("a*"));
	CHECK_TRUE(index_pattern::is_wildcard("a?"));
	CHECK_TRUE(index_pattern::is_wildcard("a[bc]"));
	CHECK_TRUE(index_pattern::is_wildcard("**"));
	CHECK_FALSE(index_pattern::is_wildcard("a"));
	CHECK_FALSE(index_pattern::is_wildcard("a[b"));      // no closing `]`
	CHECK_FALSE(index_pattern::is_wildcard("a[]"));
	CHECK_FALSE(index_pattern::is_wildcard("_allx"));
	CHECK_FALSE(index_pattern::is_wildcard("a/b"));
	// A pattern built to make a matcher backtrack: bounded by the pattern's size, so it ends.
	CHECK_FALSE(match(std::string(100, 'a') + std::string("*a*a*a*a*a*a*b"), std::string(2000, 'a')));
}

// `**` is a loop of an automaton over the segments, never a backtrack: the work for a path is its segments times the
// pattern's, however many `**` the pattern holds.
void test_many_globstars_stay_linear() {
	std::string deep = "x";
	for (int i = 0; i < 1999; ++i) {
		deep += "/x";
	}
	for (const std::string pattern : {"**/**/**/a", "**/*/**/*/**/*/**/*/**/a", "**/x/**/x/**/x/**/x/**/x/**/x/**/x/**/x/b", "**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/**/a"}) {
		std::size_t steps = 0;
		CHECK_FALSE(match(pattern, deep, steps));
		std::size_t segments = 1;
		for (char c : pattern) {
			segments += c == '/';
		}
		CHECK_LE(steps, std::size_t{2000} * (segments + 2) * 4);      // segments of the path x segments of the pattern, a few steps each
		CHECK_GE(steps, std::size_t{2000});
	}
	std::size_t steps = 0;
	CHECK_TRUE(match("**/**/**/a", deep + "/a", steps));
	CHECK_LE(steps, std::size_t{2000} * 12);
	// Many `**` are one: `**/**` is `**`.
	steps = 0;
	CHECK_FALSE(match("**/**/**/**/**/**/**/**/**/**/**/**/a", deep, steps));
	CHECK_LE(steps, std::size_t{2000} * 8);
	// A segment that backtracks is still bounded by its length times the name's.
	steps = 0;
	CHECK_FALSE(match("**/*a*a*a*a*a*a*b/**", std::string(200, 'a'), steps));
	CHECK_LE(steps, std::size_t{200} * 40);
}

// A node's data directory: a1 (one shard), a2 (shards 1 and 2), a3 (only shard 3), b1, c/d1, c/d2, a stray
// directory, a hidden index, and a file.
void test_a_zero_cap_is_refused() {
	const auto exits = [](std::vector<std::string> args) {
		std::fflush(nullptr);
		const pid_t pid = ::fork();
		if (pid == 0) {
			std::freopen("/dev/null", "w", stderr);
			std::freopen("/dev/null", "w", stdout);
			std::vector<char*> argv;
			for (auto& arg : args) {
				argv.push_back(arg.data());
			}
			parseOptions(static_cast<int>(argv.size()), argv.data());
			::_exit(0);
		}
		int status = 0;
		::waitpid(pid, &status, 0);
		return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	};
	CHECK_EQ(exits({"xapiand", "--max-search-indexes", "1"}), 0);
	CHECK_NE(exits({"xapiand", "--max-search-indexes", "0"}), 0);
	CHECK_NE(exits({"xapiand", "--max-search-indexes", "0"}), -1);   // it exits, it does not crash
	CHECK_NE(exits({"xapiand", "--max-search-indexes", "-1"}), 0);
	CHECK_NE(exits({"xapiand", "--search-walk-queue", "8"}), 0);     // the walk and its options are gone
	CHECK_NE(exits({"xapiand", "--search-walk-wait", "10"}), 0);
}

using Names = std::vector<std::string>;

// The root's records as an expansion reads them: sorted paths, a read by prefix, counted.
struct Records {
	Names paths;
	std::size_t reads = 0;
	Names prefixes;
	explicit Records(Names p) : paths(std::move(p)) { std::sort(paths.begin(), paths.end()); }
	index_pattern::Source source() {
		return [this](const std::string& prefix, std::size_t limit) {
			++reads;
			prefixes.push_back(prefix);
			Names out;
			for (const auto& path : paths) {
				if (path.starts_with(prefix) && (limit == 0 || out.size() < limit)) {
					out.push_back(path);
				}
			}
			return out;
		};
	}
	Names names(const Names& items, std::size_t limit = 100, std::size_t visits = 1000, const index_pattern::Checkpoint& checkpoint = {}) {
		return expand(items, {limit, visits}, source(), checkpoint);
	}
};

// The indexes of a small tree: c holds indexes and is none; .hidden is the node's own.
Records tree() {
	return Records({"a1", "a2", "a3", "b1", "c/d1", "c/d2", ".hidden"});
}

void test_literal_prefix() {
	CHECK_TRUE(index_pattern::literal_prefix("_all").empty());
	CHECK_TRUE(index_pattern::literal_prefix("**").empty());
	CHECK_TRUE(index_pattern::literal_prefix("twitter*") == "twitter");
	CHECK_TRUE(index_pattern::literal_prefix("twitter/*") == "twitter/");
	CHECK_TRUE(index_pattern::literal_prefix("logs/2026/j?n") == "logs/2026/j");
	CHECK_TRUE(index_pattern::literal_prefix("a[bc]") == "a");
	CHECK_TRUE(index_pattern::literal_prefix("a[b") == "a[b");   // no class: a plain `[`
	CHECK_TRUE(index_pattern::literal_prefix("plain") == "plain");
	CHECK_TRUE(index_pattern::literal_prefix("twitter/**") == "twitter");   // `**` may match no segment: twitter itself
	CHECK_TRUE(index_pattern::literal_prefix("a/**/b") == "a");
	CHECK_TRUE(index_pattern::literal_prefix("a/**b") == "a/");
}

void test_expand() {
	auto t = tree();
	const Names all = {"a1", "a2", "a3", "b1", "c/d1", "c/d2"};
	CHECK_TRUE(t.names({"_all"}) == all);
	CHECK_TRUE(t.names({"*"}) == (Names{"a1", "a2", "a3", "b1"}));   // one segment: c is no index
	CHECK_TRUE(t.names({"a*"}) == (Names{"a1", "a2", "a3"}));
	CHECK_TRUE(t.names({"*1"}) == (Names{"a1", "b1"}));
	CHECK_TRUE(t.names({"**/*1"}) == (Names{"a1", "b1", "c/d1"}));
	CHECK_TRUE(t.names({"*d*"}).empty());
	CHECK_TRUE(t.names({"**/*d*"}) == (Names{"c/d1", "c/d2"}));
	CHECK_TRUE(t.names({"c/*"}) == (Names{"c/d1", "c/d2"}));
	CHECK_TRUE(t.names({"c*"}).empty());
	CHECK_TRUE(t.names({"c/**"}) == (Names{"c/d1", "c/d2"}));
	CHECK_TRUE(t.names({"c/d?"}) == (Names{"c/d1", "c/d2"}));
	CHECK_TRUE(t.names({"c/d[1]"}) == (Names{"c/d1"}));
	CHECK_TRUE(t.names({"a*", "-a2"}) == (Names{"a1", "a3"}));
	CHECK_TRUE(t.names({"-a2", "a*"}) == (Names{"a1", "a3"}));   // an exclusion applies wherever it stands
	CHECK_TRUE(t.names({"_all", "-a*", "-c/*"}) == (Names{"b1"}));
	CHECK_TRUE(t.names({"_all", "-**/d?"}) == (Names{"a1", "a2", "a3", "b1"}));
	CHECK_TRUE(t.names({"b1", "a*", "b*"}) == (Names{"a1", "a2", "a3", "b1"}));   // sorted, no repeats
	CHECK_TRUE(t.names({"zzz", "a1"}) == (Names{"a1", "zzz"}));   // a plain name stands for itself, recorded or not
	CHECK_TRUE(t.names({"zzz", "-zzz"}).empty());
	CHECK_TRUE(t.names({"q*"}).empty());
	CHECK_TRUE(t.names({".*"}).empty());        // the node's own indexes are not listed by a pattern
	CHECK_TRUE(t.names({".hidden"}) == (Names{".hidden"}));   // ... but they can be named
	CHECK_TRUE(t.names({"-"}) == (Names{"-"}));  // a lone dash is a name
	CHECK_EQ(t.reads, std::size_t{20});   // plain names read nothing
}

void test_the_limit() {
	auto t = tree();
	CHECK_EQ(t.names({"_all"}, 6).size(), std::size_t{6});
	CHECK_THROW(t.names({"_all"}, 5), engine::Error);
	CHECK_THROW(t.names({"a*", "b*", "c/*"}, 5), engine::Error);
	CHECK_EQ(t.names({"_all", "-c/*"}, 4).size(), std::size_t{4});   // the names removed do not count as names
	CHECK_THROW(t.names({"x1", "x2", "x3"}, 2), engine::Error);
	CHECK_THROW(t.names({std::string(index_pattern::max_pattern_size + 1, 'a') + "*"}), engine::Error);
	CHECK_TRUE(t.names({std::string(index_pattern::max_pattern_size - 1, 'a') + "*"}).empty());
}

// The names read count against the cap whether they match or not, and the source is asked for one past what is left.
void test_the_reads_are_bounded() {
	Names many;
	for (int i = 0; i < 50; ++i) {
		many.push_back("i" + std::to_string(i));
	}
	Records r(many);
	CHECK_THROW(r.names({"*", "-*"}, 100, 49), engine::Error);
	CHECK_TRUE(r.names({"*", "-*"}, 100, 50).empty());
	CHECK_THROW(r.names({"i1*", "-i1*"}, 100, 10), engine::Error);   // i1, i10 to i19: 11 names
	CHECK_TRUE(r.names({"i1*", "-i1*"}, 100, 11).empty());
	CHECK_EQ(r.names({"x", "y", "z"}, 100, 0).size(), std::size_t{3});   // plain names read nothing
	Records counted(many);
	(void)counted.names({"i2*"}, 100, 1000);
	CHECK_TRUE(counted.prefixes == (Names{"i2"}));
}

// A pattern that backtracks over long names spends its matching budget, and answers 400 past it.
void test_the_matching_is_bounded() {
	Names long_names;
	for (int i = 0; i < 50; ++i) {
		long_names.push_back(std::string(200, 'a') + std::to_string(i));
	}
	Records r(long_names);
	const Names slow = {"*a*a*a*a*a*a*a*b"};
	CHECK_THROW(expand(slow, {100, 50, 1000}, r.source()), engine::Error);
	CHECK_TRUE(expand(slow, {100, 50, std::size_t{1} << 40}, r.source()).empty());
	CHECK_EQ(expand(Names{"a*"}, {100, 50}, r.source()).size(), std::size_t{50});   // an ordinary pattern costs a step a byte
}

// One read serves every pattern whose literal prefix extends another's.
void test_one_read_for_nested_prefixes() {
	auto t = tree();
	CHECK_TRUE(t.names({"c/d*", "c*", "c/*"}) == (Names{"c/d1", "c/d2"}));
	CHECK_TRUE(t.prefixes == (Names{"c"}));
	t.prefixes.clear();
	CHECK_TRUE(t.names({"a*", "b*", "a1*"}) == (Names{"a1", "a2", "a3", "b1"}));
	CHECK_TRUE(t.prefixes == (Names{"a", "b"}));
	t.prefixes.clear();
	CHECK_EQ(t.names({"a*", "**"}).size(), std::size_t{6});
	CHECK_TRUE(t.prefixes == (Names{""}));
}

void test_the_patterns_are_bounded() {
	auto t = tree();
	Names items;
	for (std::size_t i = 0; i < index_pattern::max_patterns; ++i) {
		items.push_back("p" + std::to_string(i) + "*");
	}
	CHECK_TRUE(t.names(items).empty());
	items.push_back("-x*");
	CHECK_THROW(t.names(items), engine::Error);
}

void test_the_expansion_can_be_cancelled() {
	Names many;
	for (int i = 0; i < 50; ++i) {
		many.push_back("i" + std::to_string(i));
	}
	Records r(many);
	struct Stop { };
	int calls = 0;
	CHECK_THROW(r.names({"*"}, 100, 1000, [&] { if (++calls == 5) { throw Stop{}; } }), Stop);
	CHECK_EQ(calls, 5);
}

void test_equal_items_count_once() {
	auto t = tree();
	CHECK_TRUE(t.names({"a*", "a*"}, 3) == (Names{"a1", "a2", "a3"}));
	CHECK_TRUE(t.names({"a*", "a*", "a1", "a1", "a*"}, 3) == (Names{"a1", "a2", "a3"}));   // a name in a pattern and by itself too
	CHECK_TRUE(t.names({"a*", "a2*", "a*", "-b1", "-b1"}, 3) == (Names{"a1", "a2", "a3"}));
	CHECK_THROW(t.names({"a*"}, 2), engine::Error);
}

// Master's walk fixture as the pool records it (tests/cluster/nested_patterns.h): every pattern set answers what the
// walk answered over the tree.
Records nested() {
	return Records(nested_patterns::recorded);
}

Names nested_names(Records& tree, const Names& items) {
	return tree.names(items);
}

void test_nested_indexes_are_listed() {
	for (const auto& c : nested_patterns::cases) {
		auto tree = nested();
		CHECK_TRUE(nested_names(tree, c.items) == c.walked);
	}
}

// An index's own record never hides the ones below it, and a prefix of another's name finds only its own.
void test_an_index_does_not_hide_the_ones_below_it() {
	auto t = nested();
	t.paths.push_back("tenant");
	t.paths.push_back("twitter2");
	t.paths.push_back("strata");   // at the top, an ordinary name
	std::sort(t.paths.begin(), t.paths.end());
	CHECK_TRUE(nested_names(t, {"tenant/**"}) == (Names{"tenant", "tenant/a", "tenant/b"}));
	CHECK_TRUE(nested_names(t, {"tenant*"}) == (Names{"tenant"}));
	CHECK_TRUE(nested_names(t, {"stra*"}) == (Names{"strata"}));
	CHECK_TRUE(nested_names(t, {"twitter*"}) == (Names{"twitter", "twitter2"}));
	CHECK_TRUE(nested_names(t, {"twitter/**"}) == (Names{"twitter", "twitter/tweet", "twitter/user", "twitter/user/lists"}));
}

}  // namespace

int main(int argc, char** argv) {
	struct TestCase { const char* name; void (*fn)(); };
	const TestCase cases[] = {
		{"test_a_zero_cap_is_refused", test_a_zero_cap_is_refused},   // first: it forks, before any test starts threads
		{"test_match", test_match},
		{"test_many_globstars_stay_linear", test_many_globstars_stay_linear},
		{"test_literal_prefix", test_literal_prefix},
		{"test_expand", test_expand},
		{"test_the_limit", test_the_limit},
		{"test_the_reads_are_bounded", test_the_reads_are_bounded},
		{"test_the_matching_is_bounded", test_the_matching_is_bounded},
		{"test_one_read_for_nested_prefixes", test_one_read_for_nested_prefixes},
		{"test_the_patterns_are_bounded", test_the_patterns_are_bounded},
		{"test_the_expansion_can_be_cancelled", test_the_expansion_can_be_cancelled},
		{"test_equal_items_count_once", test_equal_items_count_once},
		{"test_nested_indexes_are_listed", test_nested_indexes_are_listed},
		{"test_an_index_does_not_hide_the_ones_below_it", test_an_index_does_not_hide_the_ones_below_it},
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;
		}
		const int before = testh::failures;
		try {
			c.fn();
		} catch (const engine::Error& error) {
			std::fprintf(stderr, "  FAIL %s: threw engine::Error %s: %s\n", c.name, engine::to_string(error.kind), error.description().c_str());
			++testh::failures;
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  FAIL %s: threw %s\n", c.name, exc.what());
			++testh::failures;
		}
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
