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

#include "cluster/server.h"

#include <algorithm>    // for std::count
#include <stdexcept>    // for std::runtime_error
#include <string_view>  // for std::string_view
#include <utility>      // for std::move

#include <openssl/ssl.h>

#include "cluster/identity.h"  // for certificate_names
#include "cluster/node.h"      // for Node
#include "reactor_tls.h"    // for reactor::tls::configure

namespace cluster {

namespace {

// "HOST[:PORT]" (an IPv6 host bare or in brackets) as host:port, the port defaulting to 9880.
PeerAddress seed_address(const std::string& seed) {
	std::string full = seed;
	const auto colons = std::count(seed.begin(), seed.end(), ':');
	if (!seed.empty() && seed.front() == '[') {
		if (seed.find("]:") == std::string::npos)
			full += ":" + std::to_string(default_cluster_port);
	} else if (colons == 0) {
		full += ":" + std::to_string(default_cluster_port);
	} else if (colons > 1) {
		full = "[" + seed + "]:" + std::to_string(default_cluster_port);
	}
	auto address = membership::parse_peer(full);
	if (!address)
		throw std::runtime_error("cluster: --seed " + seed + " is not HOST[:PORT]");
	return *address;
}

std::string level_text(membership::Liveness l) { return membership::name(l); }

} // namespace

struct Server::Impl {
	ServerOptions options;
	std::uint64_t node = 0;
	std::unique_ptr<Node> cluster;
};

Server::Server(ServerOptions o) : impl_(std::make_unique<Impl>()) {
	NodeOptions n;
	n.tls = std::make_shared<asio::ssl::context>(asio::ssl::context::tls);
	try {
		reactor::tls::configure(*n.tls, {o.cert, o.key, o.ca}, reactor::tls::Role::Peer);
	} catch (const std::exception& e) {
		throw std::runtime_error(std::string("cluster: TLS: ") + e.what());
	}
	// The leaf the context loaded names this node: one read of the certificate.
	const auto names = certificate_names(SSL_CTX_get0_certificate(n.tls->native_handle()), o.cert);
	if (!names.error.empty())
		throw std::runtime_error("cluster: " + names.error);
	n.node = names.node;
	n.cluster = names.cluster;
	n.bind = o.bind;
	n.port = o.port;
	n.name = o.name;
	n.http = o.http;
	for (const auto& s : o.seeds)
		n.seeds.push_back(seed_address(s));
	if (o.multicast)
		n.multicast = SeedOptions{};
	if (n.node == 1)
		n.root = o.root;  // the founder's id holds the root group until tokens place its replicas (M4)
	n.boot = o.boot;
	impl_->node = n.node;
	try {
		impl_->cluster = std::make_unique<Node>(std::move(n));
	} catch (const std::exception& e) {
		throw std::runtime_error(std::string("cluster: the cluster port ") + o.bind + ":" + std::to_string(o.port) + ": " + e.what());
	}
	auto& c = *impl_->cluster;
	auto log = o.log;
	const auto self = impl_->node;
	c.on_transition = [log](const membership::Transition& t) {
		if (log)
			log(t.to == membership::Liveness::up ? ServerOptions::Level::notice : ServerOptions::Level::warning,
				"cluster: node " + std::to_string(t.node) + " " + level_text(t.from) + " -> " + level_text(t.to));
	};
	c.on_standing = [log, self](const membership::Transition& t) {
		if (log)
			log(t.to == membership::Liveness::up ? ServerOptions::Level::notice : ServerOptions::Level::warning,
				"cluster: this node (" + std::to_string(self) + ") " + level_text(t.from) + " -> " + level_text(t.to));
	};
	c.on_refused = [log](const membership::Refusal& r) {
		if (log)
			log(ServerOptions::Level::warning, "cluster: seed " + r.seed.host + ":" + std::to_string(r.seed.port) + " refused (" + r.reason + "): " + r.text);
	};
	c.on_directory = [log](std::uint64_t version, std::size_t members) {
		if (log)
			log(ServerOptions::Level::notice, "cluster: directory version " + std::to_string(version) + ", " + std::to_string(members) + " members");
	};
	c.on_multicast_unavailable = [log](const std::string& why) {
		if (log)
			log(ServerOptions::Level::warning, "cluster: multicast unavailable: " + why);
	};
	impl_->options = std::move(o);
}

Server::~Server() {
	try {
		stop();
	} catch (const std::exception&) {
	}
}

void Server::start() { impl_->cluster->start(); }

void Server::stop() {
	if (impl_->cluster)
		impl_->cluster->stop();
}

std::uint64_t Server::node() const noexcept { return impl_->node; }

std::uint16_t Server::port() const noexcept { return impl_->cluster->port(); }

std::vector<ServerMember> Server::members() {
	auto& c = *impl_->cluster;
	if (!c.running())
		return {};
	return c.at_home([&c] {
		std::vector<ServerMember> out;
		const auto leader = c.membership().leader();
		for (const auto& [node, member] : c.membership().directory())
			out.push_back({node, member.peer, node == leader});
		return out;
	});
}

} // namespace cluster
