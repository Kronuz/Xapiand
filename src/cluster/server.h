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

// The server's one seam to the cluster side (docs/mechanisms/cluster-membership.md, "The server"):
// std types alone, so no consensus, asio or msgpack header reaches the server's sources.

#pragma once

#include <cstdint>     // for std::uint16_t, std::uint64_t
#include <functional>  // for std::function
#include <memory>      // for std::unique_ptr
#include <string>      // for std::string
#include <vector>      // for std::vector

namespace cluster {

inline constexpr std::uint16_t default_cluster_port = 9880;

struct ServerOptions {
	// PEM files: this node's certificate chain and key, and the cluster CA. The certificate's URI
	// `spiffe://<cluster id: 32 hex digits>/xapiand/node/<node id>` names the cluster and the node.
	std::string cert, key, ca;
	std::string bind;                         // the cluster port's address, as others dial it
	std::uint16_t port = default_cluster_port;
	std::vector<std::string> seeds;           // --seed HOST[:PORT], the port defaulting to 9880
	bool multicast = true;                    // announcements, and the announced ports as seeds
	std::string name, http;                   // as this node's keepalive reports them
	std::string root;                         // the root group's directory, held by node 1
	std::uint64_t boot = 0;                   // this process start's random id
	enum class Level { notice, warning };
	std::function<void(Level, const std::string&)> log;  // from the cluster's loop: liveness, refusals
};

struct ServerMember {
	std::uint64_t node = 0;
	std::string peer;     // its cluster port, host:port
	bool leader = false;  // it leads the root group
};

class Server {
  public:
	// Reads the certificates and binds the cluster port; throws std::runtime_error naming what failed.
	explicit Server(ServerOptions options);
	~Server();
	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	// From a thread that is none of the cluster's loops (the server's main thread).
	void start();
	void stop();  // idempotent

	std::uint64_t node() const noexcept;
	std::uint16_t port() const noexcept;
	std::vector<ServerMember> members();  // the directory as this node applied it

  private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// The node and cluster a certificate's URI names (as ServerOptions::cert says), or a message why not.
struct CertificateNames {
	std::uint64_t node = 0;
	std::string cluster;  // 32 hex digits
	std::string error;
};
CertificateNames certificate_names(const std::string& pem_path);

} // namespace cluster
