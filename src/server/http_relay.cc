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

#include "server/http_relay.h"

#include <charconv>     // for std::from_chars
#include <chrono>       // for std::chrono::steady_clock
#include <cstdint>      // for std::uint16_t, std::uint64_t
#include <exception>    // for std::exception_ptr, std::current_exception
#include <memory>       // for std::shared_ptr, std::get_deleter
#include <optional>     // for std::optional
#include <string>       // for std::to_string
#include <string_view>  // for std::string_view
#include <utility>      // for std::move

#include "database/shard_group.h"  // for NotLeader
#include "engine/host_asio.h"      // for engine::AsioHost

namespace {

// The group a relayed request was routed to, a header only the relay sets.
constexpr std::string_view GROUP_HEADER = "X-Xapiand-Group";

// What a relayed request carries in its user data: the deadline it runs by. Its deleter's type tells it from any
// other user data, which the pointer, type-erased, cannot.
struct RelayMark {
	std::chrono::steady_clock::time_point deadline;
};

struct RelayMarkDelete {
	void operator()(RelayMark* mark) const noexcept { delete mark; }
};

const RelayMark*
mark_of(const http::Request& request) noexcept
{
	return std::get_deleter<RelayMarkDelete>(request.user_data) != nullptr ? static_cast<const RelayMark*>(request.user_data.get()) : nullptr;
}

// The answer as the service gives it, kept instead of sent.
class Capture final : public http::ResponseWriter {
public:
	void status(int code) override { answer.status = static_cast<std::uint16_t>(code); }
	void set_header(std::string_view name, std::string_view value) override {
		if (http::iequal(name, "Content-Type")) {
			answer.content_type = std::string(value);
		} else {
			answer.headers.emplace_back(std::string(name), std::string(value));
		}
	}
	void write(std::string_view chunk) override { body.append(chunk); }
	void end() override { }
	void set_close() override { }

	cluster::rpc::Answer answer;
	std::string body;
};

// The chunks a relayed stream holds between the call and the view: the call's own buffer does the rest.
constexpr std::size_t body_stream_chunks = 4;

// The streamed body into the view's BodyStream, on its reactor: true once it ended whole.
task::task<bool>
pump(std::shared_ptr<cluster::StreamedBody> from, std::shared_ptr<http::BodyStream> to)
{
	for (;;) {
		std::string chunk;
		bool more = false;
		try {
			more = co_await from->read(chunk);
		} catch (const std::exception&) {
			to->fail(asio::error::connection_reset);
			co_return false;
		}
		if (!more) {
			to->finish();
			co_return true;
		}
		if (!co_await to->push(std::move(chunk), {})) {
			co_return false;   // the view is done with the body
		}
	}
}

}  // namespace


bool
relayed(const http::Request& request) noexcept
{
	return mark_of(request) != nullptr;
}


std::optional<std::chrono::steady_clock::time_point>
relayed_deadline(const http::Request& request) noexcept
{
	if (const auto* mark = mark_of(request)) {
		return mark->deadline;
	}
	return std::nullopt;
}


std::uint64_t
relayed_group(const http::Request& request) noexcept
{
	if (!relayed(request)) {
		return 0;   // the header is trusted only as the relay set it
	}
	const auto value = request.header(GROUP_HEADER);
	std::uint64_t group = 0;
	std::from_chars(value.data(), value.data() + value.size(), group);
	return group;
}


HttpRelay::HttpRelay(http::HttpHandler& service, std::vector<task::asio_scheduler*> reactors)
	: service_(service), reactors_(std::move(reactors))
{
}


task::task<cluster::Served>
HttpRelay::serve(cluster::rpc::Relayed request, std::string body, cluster::rpc::Clock::time_point deadline)
{
	co_return co_await run(std::move(request), std::move(body), nullptr, deadline);
}


task::task<cluster::Served>
HttpRelay::serve_stream(cluster::rpc::Relayed request, std::shared_ptr<cluster::StreamedBody> body,
	cluster::rpc::Clock::time_point deadline)
{
	co_return co_await run(std::move(request), {}, std::move(body), deadline);
}


task::task<cluster::Served>
HttpRelay::run(cluster::rpc::Relayed request, std::string body, std::shared_ptr<cluster::StreamedBody> stream,
	cluster::rpc::Clock::time_point deadline)
{
	const auto home = task::current();
	auto* host = dynamic_cast<engine::AsioHost*>(engine::Host::current());
	task::asio_scheduler* reactor = host != nullptr ? &host->scheduler() : nullptr;
	const bool moved = reactor == nullptr;
	if (moved) {
		if (reactors_.empty()) {
			cluster::Served served;
			served.failure.emplace();
			served.failure->fault = cluster::rpc::Fault::status;
			served.failure->status = cluster::rpc::Status::unavailable;
			served.failure->text = "no HTTP reactor serves relayed requests";
			co_return served;
		}
		reactor = reactors_[next_.fetch_add(1, std::memory_order_relaxed) % reactors_.size()];
		co_await task::schedule_on{task::scheduler_ref::of(*reactor)};
	}

	http::Request hreq;
	hreq.method = request.verb;
	hreq.path = request.path;
	hreq.query = request.query;
	hreq.target = request.query.empty() ? request.path : request.path + "?" + request.query;
	if (!request.content_type.empty()) {
		hreq.headers.emplace_back("Content-Type", request.content_type);
	}
	if (!request.accept.empty()) {
		hreq.headers.emplace_back("Accept", request.accept);
	}
	if (stream) {
		hreq.headers.emplace_back("Content-Length", std::to_string(stream->length()));
		hreq.body_stream = std::make_shared<http::BodyStream>(*reactor, body_stream_chunks);
		task::spawn(task::scheduler_ref::of(*reactor), pump(stream, hreq.body_stream), [](std::exception_ptr, std::optional<bool>) { });
	} else if (!body.empty()) {
		hreq.headers.emplace_back("Content-Length", std::to_string(body.size()));
	}
	if (request.group != 0) {
		hreq.headers.emplace_back(GROUP_HEADER, std::to_string(request.group));
	}
	hreq.body = std::move(body);
	hreq.user_data = std::shared_ptr<RelayMark>(new RelayMark{deadline}, RelayMarkDelete{});
	hreq.set_scheduler(reactor);
	hreq.extension = service_.create_extension(hreq);

	Capture out;
	std::optional<std::uint64_t> not_leader;
	std::exception_ptr error;
	try {
		co_await service_.handle(hreq, out);
	} catch (const NotLeader& e) {
		not_leader = e.leader;
	} catch (...) {
		error = std::current_exception();
	}
	if (error) {
		service_.on_error(error, hreq, out);
	}
	if (hreq.body_stream) {
		hreq.body_stream->abandon();   // a pump waiting for room ends
	}

	cluster::Served served;
	if (not_leader) {
		served.failure.emplace();
		served.failure->fault = cluster::rpc::Fault::status;
		served.failure->status = cluster::rpc::Status::not_leader;
		served.failure->leader = *not_leader;
		served.failure->text = "not the leader";
	} else {
		served.answer = std::move(out.answer);
		served.body = std::move(out.body);
	}
	if (moved) {
		co_await task::schedule_on{home};
	}
	co_return served;
}
