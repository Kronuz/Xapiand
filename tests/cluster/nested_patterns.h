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

// The parity fixture of index patterns: master's walk fixture (indexes inside indexes, a sharded one, logs three
// levels down, the node's own `.hid` ones) as the root records it, and what master's walk listed for each pattern set
// over that tree. tests/test_index_pattern.cc reads it over memory, tests/cluster/test_shard_map.cc over the root.

#pragma once

#include <string>
#include <vector>

namespace nested_patterns {

using Names = std::vector<std::string>;

// The indexes on disk the pool records; the node's own (`.hid`, `twitter/.hid`) are not recorded.
inline const Names recorded = {"deep/some-ef/mid/nested-xy", "deep/x/y/some-cd", "logs/2025/jan", "logs/2026/feb", "logs/2026/jan",
	"some-ab", "tenant/a", "tenant/b", "twitter", "twitter/tweet", "twitter/user", "twitter/user/lists"};

struct Case {
	Names items;
	Names walked;  // master's walk's answer
};

inline const std::vector<Case> cases = {
	{{"_all"}, recorded},
	{{"**"}, recorded},
	{{"*"}, {"some-ab", "twitter"}},  // one segment, the parent only
	{{"twitter*"}, {"twitter"}},
	{{"twitter/*"}, {"twitter/tweet", "twitter/user"}},
	{{"twitter/**"}, {"twitter", "twitter/tweet", "twitter/user", "twitter/user/lists"}},
	{{"twitter/*/*"}, {"twitter/user/lists"}},
	{{"**/user"}, {"twitter/user"}},
	{{"**/some-??"}, {"deep/x/y/some-cd", "some-ab"}},  // deep/some-ef is no index
	{{"**/some-*/**/nested-??"}, {"deep/some-ef/mid/nested-xy"}},
	{{"**/some-*/**/*-??"}, {"deep/some-ef/mid/nested-xy"}},
	{{"logs/2026/*"}, {"logs/2026/feb", "logs/2026/jan"}},
	{{"**/jan"}, {"logs/2025/jan", "logs/2026/jan"}},
	{{"**/[ab]"}, {"tenant/a", "tenant/b"}},
	{{"tenant/[!a]"}, {"tenant/b"}},
	{{"tenant"}, {"tenant"}},  // a name stands for itself, index or not
	{{"tenant*"}, {}},         // tenant holds indexes and is none
	{{"**", "-twitter/**"}, {"deep/some-ef/mid/nested-xy", "deep/x/y/some-cd", "logs/2025/jan", "logs/2026/feb", "logs/2026/jan", "some-ab", "tenant/a", "tenant/b"}},
	{{"twitter*", "twitter/user/*"}, {"twitter", "twitter/user/lists"}},
	{{"**/.hid"}, {}},     // the node's own are not listed, nested or not
	{{"**/strata"}, {}},   // the engine's directories are not indexes
	{{"**/.__?"}, {}},
	{{"twitter/tweet/**"}, {"twitter/tweet"}},
	{{"**/**/**/a"}, {"tenant/a"}},
};

}  // namespace nested_patterns
