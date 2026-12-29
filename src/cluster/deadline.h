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

// A request's one deadline (docs/mechanisms/shard-groups.md, "One request deadline"): made once where the request
// arrives, passed down, and shared by every wait on its path.

#pragma once

#include <algorithm>  // for std::max
#include <chrono>     // for std::chrono::steady_clock, std::chrono::seconds
#include <cstddef>    // for std::size_t

class Request;   // an HTTP request (src/server/http_utils.h)

namespace cluster {

namespace rpc {
class ServerCall;   // an RPC's served call (src/cluster/rpc.h)
}

// A request's deadline at its receiving node, from its body's end (its arrival when buffered): the root reads, the placement, the forwards and the
// search's asks share it, and past it the request answers. Below a client's 10 s.
inline constexpr std::chrono::seconds request_budget{8};

class WaitBound;

namespace testing {
struct Bounds;
}

}  // namespace cluster

// The bound of an HTTP request's waits: its deadline, request_budget from its body's end (search_views.cc).
cluster::WaitBound bound_of(const Request& request);
// The bound of one relayed part, request_budget from now, made once at the relayer where the part starts
// (search_views.cc).
cluster::WaitBound part_of(const Request& request);

namespace cluster {

// What a cluster wait ends by, stated by its caller with no default (docs/mechanisms/shard-groups.md, "Where a wait's
// bound comes from"). Only five makers: bound_of(request), rpc_entry(call), control_entry(), part_of(request) and
// `unrequested`.
class WaitBound {
public:
	// The caller's deadline as the RPC carries it (rpc::ServerCall::deadline): the bound of the waits it serves.
	static WaitBound rpc_entry(const rpc::ServerCall& call) noexcept;
	// request_budget from a control request's arrival at the control socket (src/cluster/control.cc).
	static WaitBound control_entry() noexcept;
	// Work no request waits on: each wait takes 30 s from its own start.
	static const WaitBound unrequested;

	std::chrono::steady_clock::time_point deadline() const {
		return budget_ != std::chrono::steady_clock::duration::zero() ? std::chrono::steady_clock::now() + budget_ : deadline_;
	}
	// A request's (or a part's, or an RPC's) one deadline; false for `unrequested`'s budget per wait.
	bool requested() const noexcept { return budget_ == std::chrono::steady_clock::duration::zero(); }

private:
	friend WaitBound (::bound_of)(const Request& request);
	friend WaitBound (::part_of)(const Request& request);
	friend struct testing::Bounds;   // tests' deadlines (tests/cluster/bounds.h); no source file defines it
	constexpr explicit WaitBound(std::chrono::steady_clock::time_point deadline) noexcept : deadline_(deadline) {}
	constexpr explicit WaitBound(std::chrono::steady_clock::duration budget) noexcept : budget_(budget) {}

	std::chrono::steady_clock::time_point deadline_{};
	std::chrono::steady_clock::duration budget_{};
};

inline constexpr WaitBound WaitBound::unrequested{std::chrono::steady_clock::duration{std::chrono::seconds{30}}};

inline WaitBound
WaitBound::control_entry() noexcept
{
	return WaitBound{std::chrono::steady_clock::now() + request_budget};
}

inline constexpr const WaitBound& unrequested = WaitBound::unrequested;

// What the next of `waits` waits in sequence may take of what remains to `deadline`: an equal share, so a wait that
// never ends leaves the later ones theirs. `deadline` itself once it has passed or for the last wait.
inline std::chrono::steady_clock::time_point share(std::chrono::steady_clock::time_point deadline, std::size_t waits) {
	const auto now = std::chrono::steady_clock::now();
	if (now >= deadline) {
		return deadline;
	}
	return now + (deadline - now) / static_cast<long>(std::max<std::size_t>(waits, 1));
}

}  // namespace cluster
