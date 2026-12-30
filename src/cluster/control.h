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
// The membership routes on a node's local socket (docs/design/cluster-membership.md M4,
// docs/mechanisms/cluster-membership.md "The local socket"): one HTTP/1.1 request per connection
// on a Unix socket in the state directory, mode 0600, answered only to a peer of the owner's uid.

#pragma once

#include <chrono>      // for std::chrono::milliseconds
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <map>         // for std::map
#include <memory>      // for std::unique_ptr
#include <string>      // for std::string

#include <sys/types.h>  // for uid_t

#include "cluster/deadline.h"  // for cluster::WaitBound

namespace cluster {

struct ControlRequest {
	std::string method, path;                  // "GET", "/:cluster/tokens"
	std::map<std::string, std::string> query;  // ?ttl=1h&uses=2, undecoded
	WaitBound bound;                           // its routes' waits end by it: control_entry() at its head's arrival
};

struct ControlAnswer {
	int status = 200;
	std::string body;  // text for the caller to print
};

// Requests longer than this are refused (400) before any route sees them.
inline constexpr std::size_t max_control_request = 4096;

class ControlSocket {
  public:
	// Calls `done` once with the answer, from any thread.
	using Handler = std::function<void(ControlRequest, std::function<void(ControlAnswer)> done)>;

	// Binds `path` (a stale socket file is replaced) at mode 0600; answers peers of uid `owner`
	// only, 403 to any other. Throws std::runtime_error naming the path.
	ControlSocket(std::filesystem::path path, Handler handler, uid_t owner);
	~ControlSocket();
	ControlSocket(const ControlSocket&) = delete;
	ControlSocket& operator=(const ControlSocket&) = delete;

	void start();  // serves on a thread of its own
	void stop();   // idempotent; removes the socket file

	// Runs `f` on the socket's thread (a timer's retries, the handler's work).
	void post(std::function<void()> f);
	void after(std::chrono::milliseconds delay, std::function<void()> f);

  private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// One request to the socket at `path`: the answer, or status 0 and why when nothing answers.
ControlAnswer control_call(const std::filesystem::path& path, const std::string& method, const std::string& target);

} // namespace cluster
