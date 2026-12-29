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

// The shard RPC's D10 parts (stats, search_partial) across the server's seam: std and rpc types alone
// (docs/mechanisms/distributed-search.md, "The RPC binding").

#pragma once

#include <optional>   // for std::optional
#include <stdexcept>  // for std::runtime_error
#include <string>     // for std::string

#include "cluster/deadline.h"  // for WaitBound
#include "cluster/rpc.h"       // for rpc::Method, rpc::Status, rpc::Failure
#include "task.hh"        // for task::task

namespace cluster {

// D10's parts this node serves (stats, search_partial; docs/mechanisms/distributed-search.md): an ask's envelope in,
// its answer's envelope out, its shards' pins ending by `bound` (the ask's rpc_entry). A refusal throws PartRefused;
// any other failure answers `internal`.
class SearchParts {
public:
	virtual ~SearchParts() = default;
	virtual task::task<std::string> serve(rpc::Method method, std::string envelope, WaitBound bound) = 0;
};

struct PartRefused : std::runtime_error {
	PartRefused(rpc::Status status, const std::string& text) : std::runtime_error(text), status(status) {}
	rpc::Status status;
};

// An ask's outcome at the caller: the answer's envelope, or why there is none.
struct Asked {
	std::optional<rpc::Failure> failure;
	std::string envelope;
};

}  // namespace cluster
