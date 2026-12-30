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
#include "cluster/control.h"

#include <atomic>     // for std::atomic
#include <chrono>     // for std::chrono::milliseconds
#include <cstdlib>    // for std::atoi
#include <memory>     // for std::make_shared
#include <optional>   // for std::optional
#include <string_view>
#include <stdexcept>  // for std::runtime_error
#include <thread>     // for std::thread
#include <utility>    // for std::move

#include <sys/socket.h>  // for getsockopt, SO_PEERCRED
#include <unistd.h>      // for getpeereid

#include <asio/buffers_iterator.hpp>
#include <asio/connect.hpp>
#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/local/stream_protocol.hpp>
#include <asio/post.hpp>
#include <asio/read.hpp>
#include <asio/read_until.hpp>
#include <asio/steady_timer.hpp>
#include <asio/streambuf.hpp>
#include <asio/write.hpp>

#include "thread.hh"  // for set_thread_name

namespace cluster {

namespace {

using local = asio::local::stream_protocol;

const char* reason_of(int status) {
	switch (status) {
		case 200: return "OK";
		case 400: return "Bad Request";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 409: return "Conflict";
		case 503: return "Service Unavailable";
		default: return "Error";
	}
}

std::string http_answer(const ControlAnswer& a) {
	return "HTTP/1.1 " + std::to_string(a.status) + " " + reason_of(a.status) + "\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
		   std::to_string(a.body.size()) + "\r\nConnection: close\r\n\r\n" + a.body;
}

// The peer's uid, or nullopt when the system does not say.
std::optional<uid_t> peer_uid(int fd) {
#if defined(SO_PEERCRED)
	struct ucred cred {};
	socklen_t size = sizeof(cred);
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) == 0)
		return cred.uid;
#else
	uid_t uid = 0;
	gid_t gid = 0;
	if (getpeereid(fd, &uid, &gid) == 0)
		return uid;
#endif
	return std::nullopt;
}

// "GET /:cluster/tokens?ttl=1h HTTP/1.1" as a request bounded by `bound`; nullopt for anything else.
std::optional<ControlRequest> parse_request(std::string_view head, WaitBound bound) {
	const auto line = head.substr(0, head.find("\r\n"));
	const auto sp1 = line.find(' '), sp2 = line.rfind(' ');
	if (sp1 == std::string_view::npos || sp2 == sp1 || !line.substr(sp2 + 1).starts_with("HTTP/1."))
		return std::nullopt;
	ControlRequest r{{}, {}, {}, bound};
	r.method = std::string(line.substr(0, sp1));
	auto target = line.substr(sp1 + 1, sp2 - sp1 - 1);
	const auto q = target.find('?');
	r.path = std::string(target.substr(0, q));
	if (q != std::string_view::npos) {
		auto rest = target.substr(q + 1);
		while (!rest.empty()) {
			const auto amp = rest.find('&');
			const auto pair = rest.substr(0, amp);
			const auto eq = pair.find('=');
			r.query[std::string(pair.substr(0, eq))] = eq == std::string_view::npos ? std::string() : std::string(pair.substr(eq + 1));
			rest = amp == std::string_view::npos ? std::string_view() : rest.substr(amp + 1);
		}
	}
	if (r.method.empty() || r.path.empty() || r.path.front() != '/')
		return std::nullopt;
	return r;
}

} // namespace

struct ControlSocket::Impl {
	asio::io_context io;
	asio::executor_work_guard<asio::io_context::executor_type> work = asio::make_work_guard(io);
	local::acceptor acceptor{io};
	std::filesystem::path path;
	Handler handler;
	uid_t owner = 0;
	std::thread thread;
	bool started = false, stopped = false;
	std::atomic<int> pending{0};  // answers handed in and not yet written: stop() lets them finish

	struct Session {
		local::socket socket;
		asio::streambuf in{max_control_request};
		std::string out;
		explicit Session(asio::io_context& io) : socket(io) {}
	};

	void answer(const std::shared_ptr<Session>& s, ControlAnswer a) {
		++pending;
		s->out = http_answer(a);
		asio::async_write(s->socket, asio::buffer(s->out), [this, s](const asio::error_code&, std::size_t) {
			asio::error_code ignored;
			s->socket.shutdown(local::socket::shutdown_both, ignored);
			--pending;
		});
	}

	void accept() {
		auto s = std::make_shared<Session>(io);
		acceptor.async_accept(s->socket, [this, s](const asio::error_code& ec) {
			if (ec == asio::error::operation_aborted || !acceptor.is_open())
				return;
			if (!ec)
				serve(s);
			accept();
		});
	}

	void serve(const std::shared_ptr<Session>& s) {
		const auto uid = peer_uid(s->socket.native_handle());
		if (!uid || *uid != owner) {
			answer(s, {403, "refused: this socket answers uid " + std::to_string(owner) + " only, not " + (uid ? std::to_string(*uid) : std::string("an unknown uid")) + "\n"});
			return;
		}
		asio::async_read_until(s->socket, s->in, "\r\n\r\n", [this, s](const asio::error_code& ec, std::size_t size) {
			if (ec) {
				if (ec == asio::error::not_found)
					answer(s, {400, "refused: a request longer than " + std::to_string(max_control_request) + " bytes\n"});
				return;
			}
			const std::string head(asio::buffers_begin(s->in.data()), asio::buffers_begin(s->in.data()) + std::ptrdiff_t(size));
			auto request = parse_request(head, WaitBound::control_entry());
			if (!request) {
				answer(s, {400, "refused: not an HTTP/1.1 request\n"});
				return;
			}
			handler(std::move(*request), [this, s](ControlAnswer a) {
				++pending;
				asio::post(io, [this, s, a = std::move(a)]() mutable {
					answer(s, std::move(a));
					--pending;
				});
			});
		});
	}
};

ControlSocket::ControlSocket(std::filesystem::path path, Handler handler, uid_t owner) : impl_(std::make_unique<Impl>()) {
	impl_->path = std::move(path);
	impl_->handler = std::move(handler);
	impl_->owner = owner;
	std::error_code ec;
	if (std::filesystem::is_socket(impl_->path, ec))
		std::filesystem::remove(impl_->path, ec);  // a stale socket from a killed run
	try {
		local::endpoint at(impl_->path.string());
		impl_->acceptor.open(at.protocol());
		impl_->acceptor.bind(at);
		std::filesystem::permissions(impl_->path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
									 std::filesystem::perm_options::replace);
		impl_->acceptor.listen();
	} catch (const std::exception& e) {
		throw std::runtime_error("cluster: the local socket " + impl_->path.string() + ": " + e.what());
	}
}

ControlSocket::~ControlSocket() {
	stop();
}

void ControlSocket::start() {
	if (impl_->started)
		return;
	impl_->started = true;
	impl_->accept();
	impl_->thread = std::thread([this] {
		set_thread_name("CS");
		impl_->io.run();
	});
}

void ControlSocket::stop() {
	if (impl_->stopped)
		return;
	impl_->stopped = true;
	impl_->work.reset();
	// An answer handed in before the stop is written (a `node leave` answered as its node retires).
	for (int i = 0; impl_->pending.load() && impl_->started && i != 1000; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	impl_->io.stop();
	if (impl_->thread.joinable())
		impl_->thread.join();
	asio::error_code ignored;
	impl_->acceptor.close(ignored);
	std::error_code ec;
	std::filesystem::remove(impl_->path, ec);
}

void ControlSocket::post(std::function<void()> f) {
	asio::post(impl_->io, std::move(f));
}

void ControlSocket::after(std::chrono::milliseconds delay, std::function<void()> f) {
	auto timer = std::make_shared<asio::steady_timer>(impl_->io, delay);
	timer->async_wait([timer, f = std::move(f)](const asio::error_code& ec) {
		if (!ec)
			f();
	});
}

ControlAnswer control_call(const std::filesystem::path& path, const std::string& method, const std::string& target) {
	asio::io_context io;
	local::socket socket(io);
	asio::error_code ec;
	socket.connect(local::endpoint(path.string()), ec);
	if (ec)
		return {0, "no node answers on " + path.string() + ": " + ec.message() + "\n"};
	const std::string request = method + " " + target + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
	asio::write(socket, asio::buffer(request), ec);
	std::string reply;
	asio::read(socket, asio::dynamic_buffer(reply), ec);  // to the end: the node closes
	const auto head = reply.find("\r\n\r\n");
	if (!reply.starts_with("HTTP/1.1 ") || head == std::string::npos)
		return {0, "the node at " + path.string() + " answered no HTTP/1.1 reply\n"};
	ControlAnswer a;
	a.status = std::atoi(reply.c_str() + 9);
	a.body = reply.substr(head + 4);
	return a;
}

} // namespace cluster
