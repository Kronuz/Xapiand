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

/*
 * The relay (cluster-release D8; docs/mechanisms/shard-groups.md, "Write routing"): a request another node
 * relayed, run through the search service as if it had arrived over HTTP, on an HTTP reactor, its answer
 * captured instead of sent. A relayed request is served here and never relayed again.
 */

#pragma once

#include <atomic>    // for std::atomic
#include <chrono>    // for std::chrono::steady_clock
#include <cstddef>   // for std::size_t
#include <cstdint>   // for std::uint64_t
#include <memory>    // for std::shared_ptr
#include <optional>  // for std::optional
#include <string>    // for std::string
#include <vector>    // for std::vector

#include "cluster/write_route.h"  // for cluster::LocalWrites, cluster::Served
#include "http_handler.h"         // for http::HttpHandler
#include "http_message.h"         // for http::Request
#include "task.hh"                // for task::task, task::asio_scheduler

// Whether `request` was relayed from another node (or from this one through its router).
bool relayed(const http::Request& request) noexcept;

// The group a relayed request was routed to (its sender's shard choice, docs/mechanisms/shard-groups.md, "Write
// routing"); 0 for any other request.
std::uint64_t relayed_group(const http::Request& request) noexcept;

// The deadline a relayed request runs by, its relay's (cluster::LocalWrites::serve); none for any other request.
std::optional<std::chrono::steady_clock::time_point> relayed_deadline(const http::Request& request) noexcept;

class HttpRelay final : public cluster::LocalWrites {
public:
	// `reactors`: the HTTP reactors' schedulers, where a relay that arrives off them runs; `service` and
	// they outlive the relay.
	HttpRelay(http::HttpHandler& service, std::vector<task::asio_scheduler*> reactors);
	// From any scheduler, resumed on the caller's: the request's answer, or not_leader with the leader the
	// shard's group knows when this node holds a replica that does not lead. The request's deadline is `deadline`.
	task::task<cluster::Served> serve(cluster::rpc::Relayed request, std::string body, cluster::rpc::Clock::time_point deadline) override;
	// The same with a body that streams in (forward_write past the buffered bound): the view reads it as its
	// Request::body_stream, as it reads a client's.
	task::task<cluster::Served> serve_stream(cluster::rpc::Relayed request, std::shared_ptr<cluster::StreamedBody> body,
		cluster::rpc::Clock::time_point deadline) override;

private:
	task::task<cluster::Served> run(cluster::rpc::Relayed request, std::string body, std::shared_ptr<cluster::StreamedBody> stream,
		cluster::rpc::Clock::time_point deadline);

	http::HttpHandler& service_;
	std::vector<task::asio_scheduler*> reactors_;
	std::atomic<std::size_t> next_{0};
};
