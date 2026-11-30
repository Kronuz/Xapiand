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

#include <algorithm>    // for std::count, std::all_of
#include <charconv>     // for std::from_chars
#include <stdexcept>    // for std::runtime_error
#include <string_view>  // for std::string_view
#include <utility>      // for std::move

#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "cluster/node.h"   // for Node
#include "reactor_tls.h"    // for reactor::tls::configure

namespace cluster {

namespace {

constexpr std::string_view uri_scheme = "spiffe://", uri_node = "/xapiand/node/";

int hex_digit(char c) {
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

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

std::size_t asn1_length(const ASN1_STRING* s) {
#if OPENSSL_VERSION_NUMBER >= 0x40100000L
	return ASN1_STRING_get_length(s);
#else
	return static_cast<std::size_t>(ASN1_STRING_length(s));
#endif
}

// The node and cluster a certificate's URI names (as ServerOptions::cert says), or a message why not;
// `pem_path` only names it in the message.
struct CertificateNames {
	std::uint64_t node = 0;
	std::string cluster;  // 32 hex digits
	std::string error;
};

CertificateNames certificate_names(const X509* cert, const std::string& pem_path) {
	CertificateNames r;
	if (!cert) {
		r.error = pem_path + " holds no certificate";
		return r;
	}
	auto* names = static_cast<GENERAL_NAMES*>(X509_get_ext_d2i(cert, NID_subject_alt_name, nullptr, nullptr));
	for (int i = 0; names && i < sk_GENERAL_NAME_num(names); ++i) {
		const GENERAL_NAME* n = sk_GENERAL_NAME_value(names, i);
		if (n->type != GEN_URI)
			continue;
		const std::string_view uri(reinterpret_cast<const char*>(ASN1_STRING_get0_data(n->d.uniformResourceIdentifier)),
								   asn1_length(n->d.uniformResourceIdentifier));
		if (!uri.starts_with(uri_scheme))
			continue;
		const auto rest = uri.substr(uri_scheme.size());
		const auto slash = rest.find('/');
		if (slash == std::string_view::npos || !rest.substr(slash).starts_with(uri_node))
			continue;
		const auto cluster = rest.substr(0, slash), digits = rest.substr(slash + uri_node.size());
		std::uint64_t node = 0;
		const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), node);
		const bool hex = cluster.size() == 32 && std::all_of(cluster.begin(), cluster.end(), [](char c) { return hex_digit(c) >= 0; });
		if (!hex || error != std::errc{} || end != digits.data() + digits.size() || digits.empty() || digits[0] == '0' || !node) {
			r.error = pem_path + ": its URI " + std::string(uri) + " is not spiffe://<32 hex digits>/xapiand/node/<id>";
			break;
		}
		if (r.node) {
			r.error = pem_path + " names two nodes";
			break;
		}
		r.node = node;
		r.cluster = std::string(cluster);
	}
	GENERAL_NAMES_free(names);
	if (r.error.empty() && !r.node)
		r.error = pem_path + " names no spiffe://<cluster>/xapiand/node/<id> URI";
	if (!r.error.empty())
		r.node = 0;
	return r;
}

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
	for (std::size_t i = 0; i != n.cluster.size(); ++i)
		n.cluster[i] = static_cast<char>(hex_digit(names.cluster[2 * i]) * 16 + hex_digit(names.cluster[2 * i + 1]));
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
