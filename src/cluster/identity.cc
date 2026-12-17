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
#include <openssl/rand.h>
#include <openssl/x509v3.h>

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

// Publishes `bytes` as `name` in `dir`, owner-only and crash-whole (join_detail::publish).
void publish(const std::filesystem::path& dir, const char* name, std::string_view bytes) {
	auto io = identity_io(dir);
	const jd::IdentityFile file{name, bytes, true};
	jd::publish(io, {&file, 1});
}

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

jd::Certificate make_ca(EVP_PKEY* key, const Identity& cluster) {
	jd::Certificate c(X509_new());
	unsigned char serial[16];
	if (!c || RAND_bytes(serial, sizeof serial) != 1)
		throw std::runtime_error("cluster: the CA certificate");
	serial[0] &= 0x7f;
	std::unique_ptr<BIGNUM, decltype(&BN_free)> bn(BN_bin2bn(serial, sizeof serial, nullptr), BN_free);
	X509_set_version(c.get(), 2);
	BN_to_ASN1_INTEGER(bn.get(), X509_get_serialNumber(c.get()));
	X509_gmtime_adj(X509_getm_notBefore(c.get()), -3600);
	X509_gmtime_adj(X509_getm_notAfter(c.get()), 10L * 365 * 24 * 3600);
	X509_set_pubkey(c.get(), key);
	std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> subject(X509_NAME_new(), X509_NAME_free);
	const auto cn = "Xapiand cluster " + hex(cluster);
	X509_NAME_add_entry_by_txt(subject.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(cn.c_str()), -1, -1, 0);
	X509_set_subject_name(c.get(), subject.get());
	X509_set_issuer_name(c.get(), subject.get());
	for (auto [nid, value] : {std::pair{NID_basic_constraints, "critical,CA:TRUE"}, {NID_key_usage, "critical,keyCertSign,cRLSign"},
							  {NID_subject_key_identifier, "hash"}}) {
		X509V3_CTX ctx;
		X509V3_set_ctx(&ctx, c.get(), c.get(), nullptr, nullptr, 0);
		X509_EXTENSION* ext = X509V3_EXT_conf_nid(nullptr, &ctx, nid, value);
		const bool added = ext && X509_add_ext(c.get(), ext, -1);
		X509_EXTENSION_free(ext);
		if (!added)
			throw std::runtime_error("cluster: the CA certificate's extensions");
	}
	if (!X509_sign(c.get(), key, EVP_sha256()))
		throw std::runtime_error("cluster: signing the CA certificate");
	return c;
}

std::string csr_der(EVP_PKEY* key) {
	jd::Request csr(X509_REQ_new());
	std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> subject(X509_NAME_new(), X509_NAME_free);
	if (!csr || !subject || X509_REQ_set_pubkey(csr.get(), key) != 1 ||
		X509_NAME_add_entry_by_txt(subject.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("founder"), -1, -1, 0) != 1 ||
		X509_REQ_set_subject_name(csr.get(), subject.get()) != 1 || X509_REQ_sign(csr.get(), key, EVP_sha256()) <= 0)
		throw std::runtime_error("cluster: the founder's request");
	return jd::der(csr.get());
}

std::string pem_of(X509* c) {
	return jd::pem([&](BIO* b) { return PEM_write_bio_X509(b, c); });
}

} // namespace

std::string hex(const Identity& cluster) {
	static constexpr char digits[] = "0123456789abcdef";
	std::string out;
	for (char c : cluster) {
		out += digits[static_cast<unsigned char>(c) >> 4];
		out += digits[static_cast<unsigned char>(c) & 15];
	}
	return out;
}

std::string node_prefix(const Identity& cluster) {
	return std::string(uri_scheme) + hex(cluster) + std::string(uri_node);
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
	Founded f;
	Identity cluster{};
	if (RAND_bytes(reinterpret_cast<unsigned char*>(cluster.data()), int(cluster.size())) != 1)
		throw std::runtime_error("cluster: the cluster id");
	cluster[0] |= 1;  // never the zero id
	jd::Key ca_key(EVP_EC_gen("P-256"));
	if (!ca_key)
		throw std::runtime_error("cluster: the CA key");
	auto ca = make_ca(ca_key.get(), cluster);
	f.record.name = std::move(name);
	f.record.ca = pem_of(ca.get());
	f.record.ca_key = jd::pem([&](BIO* b) { return PEM_write_bio_PrivateKey(b, ca_key.get(), nullptr, nullptr, 0, nullptr, nullptr); });
	// Node 1's key and certificate, signed as any join's, by an issuer that names it node 1.
	const auto key_pem = ct::fresh_join_key();
	jd::Key key = jd::key_of(key_pem);
	const auto lifetime = certificate_lifetime();
	ct::Issuer issuer(ca.get(), ca_key.get(), node_prefix(cluster), [](const ct::JoinRequest&) -> task::task<ct::Issuer::Assignment> {
		co_return ct::Issuer::Assignment{1};
	}, lifetime, issuer_retry(lifetime));
	ct::JoinRequest request{cluster, {}, 1, {}, csr_der(key.get()), {}};
	const auto answer = run<ct::JoinAnswer>([&](asio::any_io_executor, task::scheduler_ref) { return issuer.issue(request); });
	if (answer.fault)
		throw std::runtime_error("cluster: founding: node 1's certificate refused");
	publish(dir, "ca.key", f.record.ca_key);
	ct::Joined joined{1, key_pem, pem_of(jd::certificate_of(answer.certificate).get()), f.record.ca};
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

RenewalRequest renewal_request(const std::filesystem::path& dir, const Identity& cluster) {
	const auto ca_path = dir / "ca.pem";
	const auto ca_text = read_file(ca_path);
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(ca_text.data(), int(ca_text.size())), BIO_free);
	const jd::Certificate ca(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr);
	if (!ca)
		throw std::runtime_error("cluster: " + ca_path.string() + " holds no certificate");
	return {ct::JoinToken{cluster, ct::key_pin(ca.get()), {}}, read_file(dir / "node.key")};
}

task::task<ct::Joined> join_exchange(asio::any_io_executor executor, task::scheduler_ref loop, asio::ip::tcp::endpoint at,
									 ct::JoinToken token, std::string key, std::string detail, NodeId node, std::chrono::milliseconds limit) {
	auto joined = co_await ct::join(executor, loop, at, std::move(token), std::move(key), std::move(detail), node, limit);
	if (node && joined.node != node)
		throw std::runtime_error("issued for node " + std::to_string(joined.node));
	co_return joined;
}

NodeIdentity save_joined(const std::filesystem::path& dir, const ct::Joined& joined, const Identity& cluster, NodeId node) {
	auto io = identity_io(dir);
	joined.save(io);
	auto id = load_identity(dir);
	if (!id || id->cluster != cluster || (node && id->node != node))
		throw std::runtime_error("cluster: the saved identity does not load as node " + std::to_string(node ? node : joined.node) +
								 " of cluster " + hex(cluster));
	return std::move(*id);
}

void erase_ca_key(const std::filesystem::path& dir) {
	if (std::filesystem::remove(dir / "ca.key"))
		identity_io(dir).sync_directory();
}

std::optional<ClusterRecord> founder_record(const std::filesystem::path& dir, std::string name) {
	if (!std::filesystem::exists(dir / "ca.key"))
		return std::nullopt;
	ClusterRecord r;
	r.name = std::move(name);
	r.ca = read_file(dir / "ca.pem");
	r.ca_key = read_file(dir / "ca.key");
	// The root records both for every member: a damaged one is refused here, never recorded (S7).
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(r.ca.data(), int(r.ca.size())), BIO_free);
	const jd::Certificate ca(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr);
	const auto key = jd::key_of(r.ca_key);
	if (!ca || X509_verify(ca.get(), X509_get0_pubkey(ca.get())) != 1)
		throw std::runtime_error("cluster: " + (dir / "ca.pem").string() + " is damaged: it is not a certificate its own key signed");
	if (!key || X509_check_private_key(ca.get(), key.get()) != 1)
		throw std::runtime_error("cluster: " + (dir / "ca.key").string() + " is damaged: it is not the key of " + (dir / "ca.pem").string());
	return r;
}

NodeIdentity join_cluster(const std::filesystem::path& dir, const std::string& text, const std::vector<PeerAddress>& seeds,
						  std::string detail, std::chrono::milliseconds limit, std::function<void(const std::string&)> waiting,
						  std::function<std::string()> rename, std::string* named) {
	const auto token = ct::decode_join_token(text);  // malformed or another version: refused at once
	if (seeds.empty())
		throw std::runtime_error("cluster: joining " + hex(token.cluster) + ": no seed to ask");
	std::string key;
	if (std::filesystem::exists(dir / "node.key"))
		key = read_file(dir / "node.key");  // a retry after a crash: the same key, the same node
	else {
		auto io = identity_io(dir);
		ct::save_join_key(io, key = ct::fresh_join_key());
	}
	const auto until = std::chrono::steady_clock::now() + limit;
	auto pause = std::chrono::milliseconds(100);
	unsigned renames = 0;
	for (;;) {
		std::string last;
		bool renamed = false;
		for (const auto& seed : seeds) {
			try {
				std::vector<asio::ip::address> addresses = ct::system_resolver(seed.host);
				if (addresses.empty()) {
					last = seed.host + " does not resolve";
					continue;
				}
				const asio::ip::tcp::endpoint at(addresses.front(), seed.port);
				const auto joined = run<ct::Joined>([&](asio::any_io_executor executor, task::scheduler_ref loop) {
					return join_exchange(executor, loop, at, token, key, detail);
				});
				auto id = save_joined(dir, joined, token.cluster);
				if (named)
					*named = detail;
				return id;
			} catch (const JoinRefused& e) {
				if (e.fault == ct::JoinFault::refused && e.reason == join_name_taken && rename && renames++ < 16) {
					detail = rename();  // the generated name is another node's: draw again
					renamed = true;
					break;
				}
				if (e.fault != ct::JoinFault::refused || !e.reason.starts_with(join_unavailable))
					throw;
				last = seed.host + ":" + std::to_string(seed.port) + ": " + e.reason;
			} catch (const std::exception& e) {
				last = seed.host + ":" + std::to_string(seed.port) + ": " + e.what();
			}
		}
		if (renamed)
			continue;
		if (std::chrono::steady_clock::now() + pause > until)
			throw std::runtime_error("cluster: no member of " + hex(token.cluster) + " answered: " + last);
		if (waiting)
			waiting("cluster: waiting on cluster " + hex(token.cluster) + ": " + last);
		std::this_thread::sleep_for(pause);
		pause = std::min(pause * 2, std::chrono::milliseconds(5000));
	}
}

Resolved resolve_identity(const std::filesystem::path& dir, const std::string& token, const std::vector<PeerAddress>& seeds,
						  const std::string& node, const std::string& cluster, std::chrono::milliseconds limit,
						  std::function<void(const std::string&)> waiting, std::function<std::string()> rename) {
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
	if (!wanted) {
		if (std::filesystem::exists(dir / "node.key"))
			throw std::runtime_error("cluster: refused: token (" + dir.string() +
									 " holds a join key and no certificate: run with the token, XAPIAND_TOKEN or --token, to finish joining)");
		r.identity = found_cluster(dir, cluster).identity;
		r.founded = true;
		return r;
	}
	try {
		r.identity = join_cluster(dir, token, seeds, node, limit, std::move(waiting), std::move(rename), &r.name);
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
