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

#include "cluster/identity.h"

#include <algorithm>  // for std::all_of, std::min
#include <charconv>   // for std::from_chars, std::to_chars
#include <cstdio>     // for std::snprintf
#include <cstdlib>    // for std::getenv
#include <ctime>      // for std::tm, timegm
#include <fstream>    // for std::ifstream
#include <iterator>   // for std::istreambuf_iterator
#include <stdexcept>  // for std::runtime_error
#include <thread>     // for std::this_thread::sleep_for

#include <asio/io_context.hpp>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include <consensus/transport/founding.h>  // for found_ca, found_node, node_prefix, publish

#include "cluster/ca_replace.h"  // for split_bundle, bundle_pins, bundle_text, ca_wait
#include "cluster/seed_listen.h" // for SeedListener

#include "completion/posix.h"  // for kronuz::journal::PosixIO
#include "crc32c/crc32c.hh"     // for kronuz::crc32c::crc32c
#include "reactor_tls.h"         // for reactor::tls::configure
#include "task_asio.hh"          // for task::asio_scheduler

namespace cluster {

namespace {

namespace ct = kronuz::consensus::transport;
namespace jd = kronuz::consensus::transport::join_detail;
namespace jn = kronuz::journal;

// The state directory's IO, the directory made first: full syncs (the identity survives a power cut as the root's
// records do), admitting the symlinked or shared directories the data root's IOs admit.
jn::PosixIO identity_io(const std::filesystem::path& dir) {
	std::filesystem::create_directories(dir);
	return jn::PosixIO(dir, jn::PosixIOOptions{jn::FlushMode::full, true, true});
}

// Publishes `bytes` as `name` in `dir`, owner-only and crash-whole (transport::publish).
void publish(const std::filesystem::path& dir, const char* name, std::string_view bytes) {
	auto io = identity_io(dir);
	const ct::IdentityFile file{name, bytes, true};
	ct::publish(io, {&file, 1});
}

// The SPIFFE application segment the certificates' URIs name: spiffe://<cluster>/xapiand/node/<id>.
constexpr std::string_view application = "xapiand";
constexpr std::string_view uri_scheme = "spiffe://", uri_node = "/xapiand/node/";

int hex_digit(char c) {
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::size_t asn1_length(const ASN1_STRING* s) {
#if OPENSSL_VERSION_NUMBER >= 0x40100000L
	return ASN1_STRING_get_length(s);
#else
	return static_cast<std::size_t>(ASN1_STRING_length(s));
#endif
}

std::string read_file(const std::filesystem::path& path);

// A state file another node acts on ends in a seal: "crc32c " and the CRC-32C of the bytes before it, 8 hex digits.
constexpr std::string_view seal_prefix = "crc32c ";
constexpr std::size_t seal_size = seal_prefix.size() + 8 + 1;

std::string sealed(std::string body) {
	char seal[seal_size + 1];
	std::snprintf(seal, sizeof(seal), "crc32c %08x\n", static_cast<unsigned>(kronuz::crc32c::crc32c(body)));
	return body + seal;
}

// The body of the sealed file at `path`, nullopt when it is absent; a missing or wrong seal throws naming the file.
std::optional<std::string> unsealed(const std::filesystem::path& path) {
	if (!std::filesystem::exists(path))
		return std::nullopt;
	const auto text = read_file(path);
	const auto body = text.size() < seal_size ? std::string() : text.substr(0, text.size() - seal_size);
	if (text.size() < seal_size || text != sealed(body) || (!body.empty() && body.back() != '\n'))
		throw std::runtime_error("cluster: " + path.string() + " is damaged: its crc32c seal does not match its contents");
	return body;
}

// `text`, a whole decimal u64 with nothing around it; nullopt otherwise.
std::optional<std::uint64_t> whole_number(std::string_view text) {
	std::uint64_t n = 0;
	const auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
	if (text.empty() || ec != std::errc{} || p != text.data() + text.size())
		return std::nullopt;
	return n;
}

} // namespace

std::uint64_t load_admission(const std::filesystem::path& dir) {
	const auto body = unsealed(dir / "admission");
	if (!body)
		return 0;
	const auto n = body->empty() ? std::nullopt : whole_number(std::string_view(*body).substr(0, body->size() - 1));
	if (!n)
		throw std::runtime_error("cluster: " + (dir / "admission").string() + " is damaged: its line is not a number");
	return *n;
}

void save_admission(const std::filesystem::path& dir, std::uint64_t number) {
	publish(dir, "admission", sealed(std::to_string(number) + "\n"));
}

namespace {
// `path`'s nonempty lines; none when it is absent.
std::vector<std::string> load_lines(const std::filesystem::path& path) {
	std::vector<std::string> out;
	if (!std::filesystem::exists(path))
		return out;
	const auto text = read_file(path);
	for (std::size_t at = 0; at < text.size();) {
		const auto end = std::min(text.find('\n', at), text.size());
		if (end > at)
			out.emplace_back(text.substr(at, end - at));
		at = end + 1;
	}
	return out;
}
}  // namespace

std::vector<std::string> load_peers(const std::filesystem::path& dir) {
	return load_lines(dir / "peers");
}

void save_peers(const std::filesystem::path& dir, const std::vector<std::string>& peers) {
	std::string text;
	for (const auto& p : peers)
		text += p + "\n";
	publish(dir, "peers", text);
}

std::vector<NodeId> load_removed(const std::filesystem::path& dir) {
	const auto path = dir / "removed";
	const auto body = unsealed(path);
	std::vector<NodeId> out;
	for (std::size_t at = 0; body && at < body->size();) {
		const auto end = body->find('\n', at);
		const auto line = std::string_view(*body).substr(at, end - at);
		const auto node = whole_number(line);
		if (!node || *node == 0 || (!out.empty() && *node <= out.back()))
			throw std::runtime_error("cluster: " + path.string() + " is damaged: line " + std::to_string(out.size() + 1) + " (\"" +
									 std::string(line) + "\") is not a node id above the one before it");
		out.push_back(*node);
		at = end + 1;
	}
	return out;
}

void save_removed(const std::filesystem::path& dir, const std::vector<NodeId>& nodes) {
	std::string text;
	for (const auto node : nodes)
		text += std::to_string(node) + "\n";
	publish(dir, "removed", sealed(std::move(text)));
}

void save_retired(const std::filesystem::path& dir, NodeId node, const Identity& cluster) {
	publish(dir, "retired", "node " + std::to_string(node) + " of cluster " + hex(cluster) + " left the cluster\n");
}

bool is_retired(const std::filesystem::path& dir) {
	return std::filesystem::exists(dir / "retired");
}

void erase_retired(const std::filesystem::path& data, const std::filesystem::path& state) {
	const auto marker = std::filesystem::weakly_canonical(state / "retired");
	const auto walk = [&](const auto& self, const std::filesystem::path& dir) -> void {
		for (const auto& entry : std::filesystem::directory_iterator(dir)) {
			const auto at = std::filesystem::weakly_canonical(entry.path());
			if (at == marker)
				continue;
			const auto rel = marker.lexically_relative(at);
			if (!rel.empty() && *rel.begin() != ".." && entry.is_directory() && !entry.is_symlink())
				self(self, entry.path());  // holds the marker: emptied around it
			else
				std::filesystem::remove_all(entry.path());
		}
	};
	walk(walk, data);
}

namespace {

std::string read_file(const std::filesystem::path& path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		throw std::runtime_error("cluster: cannot read " + path.string());
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// Runs `t` to its end on a loop of its own.
std::int64_t unix_ms() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

template <class T> T run(std::function<task::task<T>(asio::any_io_executor, task::scheduler_ref)> make) {
	asio::io_context io;
	task::asio_scheduler scheduler{io.get_executor()};
	std::optional<T> value;
	std::exception_ptr error;
	task::spawn(task::scheduler_ref::of(scheduler), make(io.get_executor(), task::scheduler_ref::of(scheduler)),
				[&](std::exception_ptr e, std::optional<T> v) {
					error = e;
					value = std::move(v);
				});
	io.run();
	if (error)
		std::rethrow_exception(error);
	if (!value)
		throw std::runtime_error("cluster: a join step ended with no value");
	return std::move(*value);
}

} // namespace

std::string hex(const Identity& cluster) {
	return ct::identity_hex(cluster);
}

std::string node_prefix(const Identity& cluster) {
	return ct::node_prefix(cluster, application);
}

CertificateNames certificate_names(const X509* cert, const std::string& what) {
	CertificateNames r;
	if (!cert) {
		r.error = what + " holds no certificate";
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
		const bool is_hex = cluster.size() == 32 && std::all_of(cluster.begin(), cluster.end(), [](char c) { return hex_digit(c) >= 0; });
		if (!is_hex || error != std::errc{} || end != digits.data() + digits.size() || digits.empty() || digits[0] == '0' || !node) {
			r.error = what + ": its URI " + std::string(uri) + " is not spiffe://<32 hex digits>/xapiand/node/<id>";
			break;
		}
		if (r.node) {
			r.error = what + " names two nodes";
			break;
		}
		r.node = node;
		for (std::size_t b = 0; b != r.cluster.size(); ++b)
			r.cluster[b] = static_cast<char>(hex_digit(cluster[2 * b]) * 16 + hex_digit(cluster[2 * b + 1]));
	}
	GENERAL_NAMES_free(names);
	if (r.error.empty() && !r.node)
		r.error = what + " names no spiffe://<cluster>/xapiand/node/<id> URI";
	if (!r.error.empty())
		r.node = 0;
	return r;
}

std::optional<NodeIdentity> load_identity(const std::filesystem::path& dir) {
	const auto pem = dir / "node.pem";
	if (!std::filesystem::exists(pem))
		return std::nullopt;
	NodeIdentity id;
	id.tls = std::make_shared<asio::ssl::context>(asio::ssl::context::tls);
	try {
		reactor::tls::configure(*id.tls, {pem.string(), (dir / "node.key").string(), (dir / "ca.pem").string()}, reactor::tls::Role::Peer);
	} catch (const std::exception& e) {
		throw std::runtime_error(std::string("cluster: TLS: ") + e.what());
	}
	// The leaf the context loaded names this node: one read of the certificate.
	const auto names = certificate_names(SSL_CTX_get0_certificate(id.tls->native_handle()), pem.string());
	if (!names.error.empty())
		throw std::runtime_error("cluster: " + names.error);
	id.node = names.node;
	id.cluster = names.cluster;
	return id;
}

Founded found_cluster(const std::filesystem::path& dir, std::string name) {
	const auto cluster = ct::fresh_identity();
	const auto ca = ct::found_ca(cluster, "Xapiand cluster", std::chrono::hours(24 * 365 * 10));
	Founded f;
	f.record.name = std::move(name);
	f.record.cas = {{ct::certificate_pem(ca.certificate.get()), ct::key_pem(ca.key.get())}};
	f.record.ca_generation = 1;
	f.record.ca_since = unix_ms();
	// Node 1's key and certificate, for the lifetime the Issuer gives a joiner's (M8 renews it).
	const auto joined = ct::found_node(ca.certificate.get(), ca.key.get(), node_prefix(cluster), 1, {},
									   std::chrono::system_clock::now() + certificate_lifetime());
	publish(dir, "ca.key", f.record.cas[0].key);
	auto io = identity_io(dir);
	joined.save(io);
	auto loaded = load_identity(dir);
	if (!loaded || loaded->node != 1 || loaded->cluster != cluster)
		throw std::runtime_error("cluster: founding: the saved identity does not load as node 1");
	f.identity = std::move(*loaded);
	return f;
}

std::chrono::seconds certificate_lifetime() {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (const char* text = std::getenv("XAPIAND_CLUSTER_CERT_LIFETIME"); text && *text) {
		if (const auto n = whole_number(text); n && *n > 0)
			return std::chrono::seconds(*n);
	}
#endif
	return std::chrono::hours(24 * 365);
}

ct::SeedOptions multicast_options() {
	ct::SeedOptions o;
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (const char* text = std::getenv("XAPIAND_CLUSTER_MULTICAST"); text && *text) {
		const std::string_view v(text);
		const auto colon = v.rfind(':');
		const auto port = colon == std::string_view::npos ? std::nullopt : whole_number(v.substr(colon + 1));
		if (!port || !*port || *port > 65535 || !colon)
			throw std::invalid_argument("cluster: XAPIAND_CLUSTER_MULTICAST is not ADDRESS:PORT");
		o.interface = std::string(v.substr(0, colon));
		o.port = static_cast<std::uint16_t>(*port);
		o.ttl = 0;
	}
#endif
	return o;
}

std::chrono::milliseconds join_limit(std::chrono::milliseconds limit) {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (const char* text = std::getenv("XAPIAND_CLUSTER_JOIN_LIMIT_MS"); text && *text) {
		const auto n = whole_number(text);
		if (!n || !*n || *n > std::uint64_t(limit.count()))
			throw std::invalid_argument("cluster: XAPIAND_CLUSTER_JOIN_LIMIT_MS is not 1 to the join's limit");
		return std::chrono::milliseconds(*n);
	}
#endif
	return limit;
}

std::chrono::seconds issuer_retry(std::chrono::seconds lifetime) {
	return std::min<std::chrono::seconds>(std::chrono::minutes(10), lifetime / 12);
}

std::optional<RenewalTimes> renewal_times(const X509* certificate, double jitter) {
	const auto at = [](const ASN1_TIME* t) -> std::optional<std::chrono::system_clock::time_point> {
		std::tm tm{};
		if (!t || ASN1_TIME_to_tm(t, &tm) != 1)
			return std::nullopt;
		return std::chrono::system_clock::from_time_t(timegm(&tm));
	};
	const auto begins = certificate ? at(X509_get0_notBefore(certificate)) : std::nullopt;
	const auto ends = certificate ? at(X509_get0_notAfter(certificate)) : std::nullopt;
	if (!begins || !ends || *ends <= *begins)
		return std::nullopt;
	const auto life = *ends - *begins;
	const auto j = std::chrono::duration_cast<std::chrono::system_clock::duration>(life / 12 * std::clamp(jitter, 0.0, 1.0));
	return RenewalTimes{*begins, *begins + life * 2 / 3 - j, *begins + life * 5 / 6, *ends};
}

std::vector<std::string> read_bundle(const std::filesystem::path& dir) {
	const auto path = dir / "ca.pem";
	return split_bundle(read_file(path), "cluster: " + path.string() + " is damaged");
}

RenewalRequest renewal_request(const std::filesystem::path& dir, const Identity& cluster) {
	return {cluster, bundle_pins(read_bundle(dir), (dir / "ca.pem").string()), read_file(dir / "node.key")};
}

task::task<ct::Joined> join_exchange(asio::any_io_executor executor, task::scheduler_ref loop, asio::ip::tcp::endpoint at, Identity cluster,
									 std::vector<ct::Fingerprint> pins, std::string secret, std::string key, std::string detail, NodeId node,
									 std::chrono::milliseconds limit) {
	auto joined = co_await ct::join(executor, loop, at, cluster, std::move(pins), std::move(secret), std::move(key), std::move(detail), node, limit);
	if (node && joined.node != node)
		throw std::runtime_error("issued for node " + std::to_string(joined.node));
	co_return joined;
}

NodeIdentity save_joined(const std::filesystem::path& dir, const ct::Joined& joined, const Identity& cluster, NodeId node,
						 const std::vector<std::string>& bundle) {
	const OpensslErrors scope;  // the leaf fails to chain to every CA but its issuer's
	const auto refused = [&](const std::string& why) {
		return std::runtime_error("cluster: the issued certificate is not saved: " + why);
	};
	if (bundle.empty())
		throw refused("no CA to check it against");
	try {
		bundle_pins(bundle, "its bundle");
	} catch (const std::runtime_error& e) {
		throw refused(e.what());
	}
	const auto certificate = pem_certificate(joined.certificate);
	if (!certificate)
		throw refused("it does not read");
	if (std::none_of(bundle.begin(), bundle.end(), [&](const std::string& pem) {
			const auto ca = pem_certificate(pem);
			return ca && jd::chains_to(certificate.get(), nullptr, ca.get());
		}))
		throw refused("it does not chain to a CA of this node's bundle, valid on its clock");
	const auto saved = jd::key_of(read_file(dir / "node.key"));
	if (!saved || EVP_PKEY_eq(X509_get0_pubkey(certificate.get()), saved.get()) != 1)
		throw refused("its key is not " + (dir / "node.key").string() + "'s");
	const auto names = certificate_names(certificate.get(), "the issued certificate");
	if (!names.error.empty())
		throw refused(names.error);
	if (names.cluster != cluster || (node && names.node != node))
		throw refused("it names node " + std::to_string(names.node) + " of cluster " + hex(names.cluster));
	auto checked = joined;
	checked.ca = bundle_text(bundle);
	auto io = identity_io(dir);
	checked.save(io);
	ca_wait(dir, "saved");
	auto id = load_identity(dir);
	if (!id || id->cluster != cluster || (node && id->node != node))
		throw std::runtime_error("cluster: the saved identity does not load as node " + std::to_string(node ? node : joined.node) +
								 " of cluster " + hex(cluster));
	return std::move(*id);
}

NodeIdentity save_trust(const std::filesystem::path& dir, const std::vector<std::string>& bundle) {
	if (bundle.empty())
		throw std::runtime_error("cluster: the trusted bundle is not saved: no CA");
	try {
		bundle_pins(bundle, "the trusted bundle");
	} catch (const std::runtime_error& e) {
		throw std::runtime_error(std::string("cluster: the trusted bundle is not saved: ") + e.what());
	}
	erase_ca_key(dir);
	ca_wait(dir, "erased");
	publish(dir, "ca.pem", bundle_text(bundle));
	ca_wait(dir, "published");
	auto id = load_identity(dir);
	if (!id)
		throw std::runtime_error("cluster: the trusted bundle is saved, but " + (dir / "node.pem").string() + " does not load");
	return std::move(*id);
}

ct::Joined sign_renewal(const ClusterRecord& record, const Identity& cluster, NodeId node, const std::string& key_pem) {
	const CaEntry* signer = record.signer();
	const auto ca = signer ? pem_certificate(signer->certificate) : jd::Certificate();
	const auto ca_key = !signer || signer->key.empty() ? jd::Key() : jd::key_of(signer->key);
	const auto key = jd::key_of(key_pem);
	jd::Request csr(X509_REQ_new());
	if (!ca || !ca_key || !key || !csr || X509_REQ_set_pubkey(csr.get(), key.get()) != 1 || X509_REQ_sign(csr.get(), key.get(), EVP_sha256()) <= 0)
		throw std::runtime_error("cluster: a renewal from the root's copy: its CA, the CA's key or node " + std::to_string(node) + "'s key");
	unsigned char* der = nullptr;
	const int n = i2d_X509_REQ(csr.get(), &der);
	if (n <= 0)
		throw std::runtime_error("cluster: a renewal from the root's copy: the request");
	std::string request(reinterpret_cast<const char*>(der), std::size_t(n));
	OPENSSL_free(der);
	// The Issuer a root leader signs with (Joins::issue), its assignment the copy's admission.
	const auto lifetime = certificate_lifetime();
	ct::Issuer issuer(ca.get(), ca_key.get(), node_prefix(cluster), [node](const ct::JoinRequest&) -> task::task<ct::Issuer::Assignment> {
		co_return ct::Issuer::Assignment{node};
	}, lifetime, issuer_retry(lifetime));
	const auto answer = run<ct::JoinAnswer>([&](asio::any_io_executor, task::scheduler_ref) {
		return issuer.issue(ct::JoinRequest{cluster, {}, node, {}, std::move(request), {}});
	});
	if (answer.fault || answer.node != node)
		throw std::runtime_error("cluster: a renewal from the root's copy: the issuer refused (" + answer.reason + ")");
	return ct::Joined{node, key_pem, ct::certificate_pem(jd::certificate_of(answer.certificate).get()), {}};
}

void erase_ca_key(const std::filesystem::path& dir) {
	if (std::filesystem::remove(dir / "ca.key"))
		identity_io(dir).sync_directory();
}

namespace {

// A founding a cut tore: ca.key and no node.pem (found_cluster publishes ca.key before node.key; a join never writes
// it), before any port or token could name its cluster. Erased, ca.key last, so a cut in between leaves it torn still.
void discard_torn_founding(const std::filesystem::path& dir) {
	if (!std::filesystem::exists(dir / "ca.key"))
		return;
	for (const char* name : {"node.key", "ca.pem"})
		std::filesystem::remove(dir / name);
	identity_io(dir).sync_directory();
	erase_ca_key(dir);
}

} // namespace

std::optional<ClusterRecord> founder_record(const std::filesystem::path& dir, std::string name) {
	if (!std::filesystem::exists(dir / "ca.key"))
		return std::nullopt;
	// ca.key lives only beside the one CA its key signed: a rewrite of ca.pem erases it first (ca-replace.md D5).
	const auto cas = read_bundle(dir);
	if (cas.size() != 1)
		throw std::runtime_error("cluster: " + (dir / "ca.key").string() + " is damaged: it is beside " + std::to_string(cas.size()) +
								 " CAs in " + (dir / "ca.pem").string() + ", not its one");
	ClusterRecord r;
	r.name = std::move(name);
	r.cas = {{cas[0], read_file(dir / "ca.key")}};
	r.ca_generation = 1;
	r.ca_since = unix_ms();
	// The root records both for every member: a damaged one is refused here, never recorded (S7).
	const auto ca = pem_certificate(cas[0]);
	const auto key = jd::key_of(r.cas[0].key);
	if (!ca || X509_verify(ca.get(), X509_get0_pubkey(ca.get())) != 1)
		throw std::runtime_error("cluster: " + (dir / "ca.pem").string() + " is damaged: it is not a certificate its own key signed");
	if (!key || X509_check_private_key(ca.get(), key.get()) != 1)
		throw std::runtime_error("cluster: " + (dir / "ca.key").string() + " is damaged: it is not the key of " + (dir / "ca.pem").string());
	return r;
}

namespace {

// How consensus's join words a member's refusal: the member proved the token's CA before the request went out.
constexpr std::string_view member_refusal = "join: refused by the member: ";

// A join's limit as a message says it: whole seconds, else milliseconds.
std::string limit_text(std::chrono::milliseconds limit) {
	return limit.count() % 1000 ? std::to_string(limit.count()) + " ms" : std::to_string(limit.count() / 1000) + " s";
}

} // namespace

NodeIdentity join_cluster(const std::filesystem::path& dir, const std::string& text, const std::vector<PeerAddress>& seeds,
						  std::string detail, std::chrono::milliseconds limit, std::function<void(const std::string&)> waiting,
						  std::function<std::string()> rename, std::string* named, const std::optional<JoinMulticast>& multicast) {
	const auto token = ct::decode_join_token(text);  // malformed or another version: refused at once
	if (seeds.empty() && !multicast)
		throw std::runtime_error("cluster: joining " + hex(token.cluster) + ": no seed to ask (no --seed, and multicast is off)");
	std::string key;
	if (std::filesystem::exists(dir / "node.key"))
		key = read_file(dir / "node.key");  // a retry after a crash: the same key, the same node
	else {
		auto io = identity_io(dir);
		ct::save_join_key(io, key = ct::fresh_join_key());
	}
	const auto until = std::chrono::steady_clock::now() + limit;
	// The members' announcements, heard from now until the join returns; each heard seed is asked as a --seed is.
	std::optional<SeedListener> heard;
	if (multicast)
		heard.emplace(token.cluster, multicast->service, multicast->options);
	std::vector<SeedListener::Seed> offered;
	std::optional<NodeIdentity> id;
	std::string last;    // the latest failure, for the next waiting line and the limit's message
	bool asked = false;  // a seed was asked: past the limit no member answered, else there was no seed to ask
	auto pause = std::chrono::milliseconds(100);
	unsigned renames = 0;
	enum class Asked { joined, renamed, failed };
	// One request to the member at host:port; a heard seed's (`hint`) failures end the join only in the answer of a
	// member that proved the token's CA, as a --seed's do: anyone can announce.
	const auto ask = [&](const std::string& host, std::uint16_t port, bool hint) {
		asked = true;
		const auto at_text = host + ":" + std::to_string(port);
		try {
			std::vector<asio::ip::address> addresses = ct::system_resolver(host);
			if (addresses.empty()) {
				last = host + " does not resolve";
				return Asked::failed;
			}
			const asio::ip::tcp::endpoint at(addresses.front(), port);
			const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
			const auto bound = std::clamp(left, std::chrono::milliseconds(1), std::chrono::milliseconds(10000));
			const auto joined = run<ct::Joined>([&](asio::any_io_executor executor, task::scheduler_ref loop) {
				return join_exchange(executor, loop, at, token.cluster, {token.ca}, token.secret, key, detail, 0, bound);
			});
			// A join has no saved bundle: the offer's CAs, the issuing one first (ca-replace.md D7 row 3).
			id = save_joined(dir, joined, token.cluster, 0, split_bundle(joined.ca, "the member's offer"));
			return Asked::joined;
		} catch (const JoinRefused& e) {
			if (hint && e.fault != ct::JoinFault::issued && !std::string_view(e.what()).starts_with(member_refusal)) {
				last = at_text + ": " + e.what();  // no member of the token's cluster: skipped
				return Asked::failed;
			}
			if (e.fault == ct::JoinFault::refused && e.reason == join_name_taken && rename && renames++ < 16) {
				detail = rename();  // the generated name is another node's: draw again
				return Asked::renamed;
			}
			if (e.fault != ct::JoinFault::refused || !e.reason.starts_with(join_unavailable))
				throw;
			last = at_text + ": " + e.reason;
		} catch (const std::exception& e) {
			last = at_text + ": " + e.what();
		}
		return Asked::failed;
	};
	const auto joined = [&] {
		if (named)
			*named = detail;
		return std::move(*id);
	};
	// When the --seeds are asked again and the next waiting line is due: 100 ms doubling to 5 s. A heard seed is asked
	// as it comes, between them, and asked again only after Seeds' backoff.
	auto due = std::chrono::steady_clock::time_point::min();
	for (;;) {
		bool renamed = false;
		const bool round = std::chrono::steady_clock::now() >= due;
		for (std::size_t i = 0; round && !renamed && i != seeds.size(); ++i) {
			const auto a = ask(seeds[i].host, seeds[i].port, false);
			if (a == Asked::joined)
				return joined();
			renamed = a == Asked::renamed;
		}
		while (!renamed && !offered.empty()) {
			const auto& seed = offered.front();
			const auto a = ask(seed.address.to_string(), heard->port(seed), true);
			if (a == Asked::joined)
				return joined();
			if ((renamed = a == Asked::renamed))
				break;  // asked again, with the new name, at once
			heard->failed(seed.id);
			if (waiting)
				waiting("cluster: joining " + hex(token.cluster) + ": multicast seed skipped: " + last);
			offered.erase(offered.begin());
		}
		if (renamed) {
			due = std::chrono::steady_clock::time_point::min();
			continue;
		}
		const auto now = std::chrono::steady_clock::now();
		const auto unavailable = heard && !heard->unavailable().empty() ? " (multicast unavailable: " + heard->unavailable() + ")" : std::string();
		if (now >= until && !asked)
			throw std::runtime_error("cluster: joining " + hex(token.cluster) + ": no seed to ask: multicast heard no member within " +
									 limit_text(limit) + unavailable);
		if (now >= until)
			throw std::runtime_error("cluster: no member of " + hex(token.cluster) + " answered: " + last + unavailable);
		if (round) {
			if (waiting)
				waiting("cluster: waiting on cluster " + hex(token.cluster) + ": " + (last.empty() ? "multicast heard no member yet" : last) +
						unavailable);
			due = std::min(until, now + pause);
			pause = std::min(pause * 2, std::chrono::milliseconds(5000));
		}
		// The wait ends at `due`, never past the limit; with multicast it listens, and ends at a seed heard.
		if (heard)
			offered = heard->listen(due);
		else
			std::this_thread::sleep_until(due);
	}
}

Resolved resolve_identity(const std::filesystem::path& dir, const std::string& token, const std::vector<PeerAddress>& seeds,
						  const std::string& node, const std::string& cluster, std::chrono::milliseconds limit,
						  std::function<void(const std::string&)> waiting, std::function<std::string()> rename,
						  const std::optional<JoinMulticast>& multicast) {
	if (is_retired(dir))
		throw std::runtime_error("cluster: refused: retired: this directory's node left its cluster (" + dir.string() +
								 "/retired); empty the data directory by hand to join as a new node");
	std::optional<ct::JoinToken> wanted;
	if (!token.empty()) {
		try {
			wanted = ct::decode_join_token(token);
		} catch (const JoinRefused& e) {
			throw std::runtime_error(std::string("cluster: the token is refused: ") + ct::join_fault_name(e.fault) + " (" + e.what() + ")");
		}
	}
	Resolved r;
	if (auto saved = load_identity(dir)) {
		if (wanted && saved->cluster != wanted->cluster)
			throw std::runtime_error("cluster: the token is refused: cluster (this node is a member of cluster " + hex(saved->cluster) +
									 ", the token is for cluster " + hex(wanted->cluster) + ")");
		r.identity = std::move(*saved);
		return r;
	}
	discard_torn_founding(dir);  // from here the directory reads as empty
	if (!wanted) {
		if (std::filesystem::exists(dir / "node.key"))
			throw std::runtime_error("cluster: refused: token (" + dir.string() +
									 " holds a join key and no certificate: run with the token, XAPIAND_TOKEN or --token, to finish joining)");
		r.identity = found_cluster(dir, cluster).identity;
		r.founded = true;
		return r;
	}
	try {
		r.identity = join_cluster(dir, token, seeds, node, limit, std::move(waiting), std::move(rename), &r.name, multicast);
		r.joined = true;
	} catch (const JoinRefused& e) {
		if (e.fault == ct::JoinFault::refused && e.reason == join_name_taken)
			throw NameTaken("cluster: refused: name (the node name " + node + " is another node's in cluster " + hex(wanted->cluster) +
							": start with another --name, or free it with `xapiand node remove ID` if that node is gone)");
		const std::string why = e.reason.empty() ? ct::join_fault_name(e.fault) : e.reason;
		throw std::runtime_error("cluster: the token is refused: " + why + " (joining cluster " + hex(wanted->cluster) + ", " + e.what() + ")");
	}
	return r;
}

} // namespace cluster
