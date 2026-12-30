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

// CA replacement's formats and saves (docs/design/ca-replace.md D2 to D7), each case values only:
//   record     the cluster record at each step round-trips; step() and signer() per shape; the
//              decoder refuses, by message, each shape D2 names
//   directory  the directory answer's CAs round-trip; the decoder refuses a count, generation or
//              step that disagree, an entry not one certificate, a key, one CA twice, a missing key
//   keepalive  trusts and signed round-trip; a keepalive without them is malformed
//   bundle     ca.pem of one CA reads as a bundle of one; two read in order; three, one CA twice, a
//              key in it, or none are refused naming the file; renewal_request pins every CA
//   save       save_joined writes the bundle it is given as ca.pem and node.pem last; refuses, saving
//              nothing, a certificate outside the bundle (C5), another key, another node
//   sign       sign_renewal signs with the record's signer at each step and answers no CA
//   founder    founder_record refuses ca.key beside two CAs
//   rules      D8's invariant over every (step, leaf) cell; the start cells (N15's token clause
//              within W0); W; the keepalive report; issuer_index; D7's save source, each row
//   trust      save_trust erases ca.key first, then writes ca.pem; a failed erase leaves ca.pem
//   renewal    a Renewal on a frozen clock: the start cells' due time, a trusting directory arms
//              at R, a resigning one is due at apply + u x W with the start's u; a trust write
//              saves and loads the bundle and reports trusts and signed; N15's settled directory
//   cut        the cut cell on a frozen clock: Unheard fires once per down episode at the first
//              moment two CAs, a leaf not under the first and armed at R hold (at the transition,
//              at a load, after a start round re-armed); Heard drops it, a cut backoff and a failed
//              in-flight round, at every node of a quorum loss; nothing for one CA, a leaf under the
//              first, a round already due
//   driver     CaClock on a fake steady clock: trusting waits for every member, down ones included;
//              resigning for every up one, then the rotation bound after the last progress (F4); the
//              deadlines; a new leader counts from its own sight
//   errors     each check that fails (issuer_index, pem_certificate, split_bundle, save_joined, new_ca)
//              leaves the thread's OpenSSL error queue as it found it (F1)
//   xapiand_cluster_test_ca_replace [case]

#include "cluster/ca_replace.h"
#include "cluster/cert_renewal.h"
#include "cluster/identity.h"
#include "cluster/rpc_methods.h"
#include "cluster/tokens.h"
#include "test_harness.h"

#include <cstring>     // for std::strcmp
#include <openssl/err.h>
#include <openssl/evp.h>   // for EVP_EncodeBlock
#include <openssl/x509.h>  // for i2d_X509, d2i_X509
#include <fstream>     // for std::ofstream, std::ifstream
#include <functional>  // for std::function
#include <iterator>    // for std::istreambuf_iterator
#include <memory>      // for std::unique_ptr
#include <set>         // for std::set
#include <thread>      // for std::this_thread::sleep_for
#include <vector>      // for std::vector
#include <sys/stat.h>  // for mkfifo
#include <unistd.h>    // for getpid

#include <asio/io_context.hpp>
#include <consensus/transport/founding.h>  // for found_ca, found_node, fresh_identity

#include "task_asio.hh"  // for task::asio_scheduler

namespace {

namespace ct = kronuz::consensus::transport;
namespace rpc = cluster::rpc;
using cluster::CaStep;
using cluster::ClusterRecord;

std::string read(const std::filesystem::path& p) {
	std::ifstream in(p, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}
void write(const std::filesystem::path& p, const std::string& text) {
	std::filesystem::create_directories(p.parent_path());
	std::ofstream(p, std::ios::binary) << text;
}

// What `f` throws, "" when it returns.
template <class F> std::string refusal(F f) {
	try {
		f();
	} catch (const std::exception& e) {
		return e.what();
	}
	return {};
}
bool has(const std::string& text, std::string_view part) {
	return text.find(part) != std::string::npos;
}

struct Ca {
	std::string certificate, key;
	ct::Fingerprint pin{};
};
Ca make_ca(const cluster::Identity& cluster) {
	const auto f = ct::found_ca(cluster, "Xapiand cluster", std::chrono::hours(24));
	return {ct::certificate_pem(f.certificate.get()), ct::key_pem(f.key.get()), ct::key_pin(f.certificate.get())};
}

// One cluster, its CAs A and B, and node 2's leaf under each, for one key.
struct Fixture {
	cluster::Identity cluster = ct::fresh_identity();
	Ca a = make_ca(cluster), b = make_ca(cluster);
	ct::Joined under_a, under_b;
	Fixture() {
		under_a = leaf(a, 2, {});
		under_b = leaf(b, 2, under_a.key);
	}
	// Node `node`'s leaf under `ca`, for `key` (empty: a fresh one).
	ct::Joined leaf(const Ca& ca, cluster::NodeId node, const std::string& key) const {
		const auto c = cluster::pem_certificate(ca.certificate);
		const auto k = ct::join_detail::key_of(ca.key);
		auto j = ct::found_node(c.get(), k.get(), cluster::node_prefix(cluster), node, {}, std::chrono::system_clock::now() + std::chrono::hours(1));
		if (key.empty())
			return j;
		// found_node draws a key: sign this one instead, through the copy path's Issuer.
		ClusterRecord r;
		r.cas = {{ca.certificate, ca.key}};
		r.ca_generation = 1;
		return cluster::sign_renewal(r, cluster, node, key);
	}
	ClusterRecord settled_a() const {
		ClusterRecord r;
		r.name = "c";
		r.cas = {{a.certificate, a.key}};
		r.ca_generation = 1;
		r.ca_since = 1700000000000;
		r.next_token = 3;
		r.tokens = {{1, {}, 0, true, 2, false, 0}};
		r.root = {{7, 1, 0}};
		return r;
	}
	ClusterRecord trusting() const {
		auto r = settled_a();
		r.cas = {{b.certificate, b.key}, {a.certificate, a.key}};
		r.ca_generation = 2;
		return r;
	}
	ClusterRecord resigning() const {
		auto r = trusting();
		r.cas[1].key.clear();
		return r;
	}
};

void test_record() {
	const Fixture f;
	const auto settled = f.settled_a(), trusting = f.trusting(), resigning = f.resigning();
	for (const auto* r : {&settled, &trusting, &resigning})
		CHECK(cluster::decode_cluster_record(cluster::encode(*r)) == *r);
	CHECK(cluster::decode_cluster_record("") == ClusterRecord{});
	CHECK(settled.step() == CaStep::settled);
	CHECK(trusting.step() == CaStep::trusting);
	CHECK(resigning.step() == CaStep::resigning);
	CHECK_EQ(settled.signer()->certificate, f.a.certificate);
	CHECK_EQ(trusting.signer()->certificate, f.a.certificate);  // trust before signing: A signs until resigning
	CHECK_EQ(resigning.signer()->certificate, f.b.certificate);
	CHECK(ClusterRecord{}.signer() == nullptr);
	CHECK(trusting.bundle() == (std::vector<std::string>{f.b.certificate, f.a.certificate}));
	// The encoder checks nothing: each shape is written as is, and the decoder refuses it.
	const auto refused = [](const ClusterRecord& r) { return refusal([&] { cluster::decode_cluster_record(cluster::encode(r)); }); };
	auto v2 = cluster::encode(settled);
	v2[0] = 2;
	CHECK(has(refusal([&] { cluster::decode_cluster_record(v2); }), "cluster record: version"));
	auto three = trusting;
	three.cas.push_back({make_ca(f.cluster).certificate, "k"});
	CHECK(has(refused(three), "cluster record: CA count"));
	auto none = settled;
	none.cas.clear();
	CHECK(has(refused(none), "cluster record: CA generation"));  // a generation with no CA
	auto unnumbered = settled;
	unnumbered.ca_generation = 0;
	CHECK(has(refused(unnumbered), "cluster record: CA generation"));
	auto two_at_one = trusting;
	two_at_one.ca_generation = 1;
	CHECK(has(refused(two_at_one), "cluster record: CA generation"));
	auto keyless = settled;
	keyless.cas[0].key.clear();
	CHECK(has(refused(keyless), "cluster record: CA key"));
	auto newest_keyless = trusting;
	newest_keyless.cas[0].key.clear();
	CHECK(has(refused(newest_keyless), "cluster record: newest CA key"));
	auto twice = trusting;
	twice.cas[1] = twice.cas[0];
	CHECK(has(refused(twice), "twice"));
	auto garbage = settled;
	garbage.cas[0].certificate = "not a certificate";
	CHECK(has(refused(garbage), "not a sequence of PEM certificates"));
	auto doubled = settled;
	doubled.cas[0].certificate += f.b.certificate;
	CHECK(has(refused(doubled), "holds 2 certificates"));
}

rpc::DirectoryAnswer directory(std::vector<std::string> cas, std::uint64_t g, CaStep s) {
	return {9, {{1, "a:1", std::string(32, 'p'), 0, "one"}}, {{1, 1, 0}}, {}, {std::move(cas), g, s}};
}
template <class T> std::string malformed(const std::string& bytes) {
	try {
		(void)T::decode(bytes);
	} catch (const rpc::Malformed& e) {
		return e.what();
	} catch (const std::exception& e) {
		return std::string("not Malformed: ") + e.what();
	}
	return {};
}

void test_directory() {
	const Fixture f;
	for (const auto& d : {directory({}, 0, CaStep::settled), directory({f.a.certificate}, 1, CaStep::settled),
						  directory({f.b.certificate, f.a.certificate}, 2, CaStep::trusting),
						  directory({f.b.certificate, f.a.certificate}, 2, CaStep::resigning)})
		CHECK(rpc::DirectoryAnswer::decode(d.encode()) == d);
	const auto disagree = "the directory's CAs, generation and step disagree";
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({}, 1, CaStep::settled).encode()), disagree));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.certificate}, 0, CaStep::settled).encode()), disagree));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.certificate}, 1, CaStep::trusting).encode()), disagree));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.b.certificate, f.a.certificate}, 2, CaStep::settled).encode()), disagree));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.b.certificate, f.a.certificate}, 1, CaStep::trusting).encode()), disagree));
	const auto c = make_ca(f.cluster);
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({c.certificate, f.b.certificate, f.a.certificate}, 3, CaStep::trusting).encode()),
			  disagree));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.certificate, f.a.certificate}, 2, CaStep::trusting).encode()), "twice"));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.certificate + f.b.certificate}, 1, CaStep::settled).encode()),
			  "holds 2 certificates"));
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.certificate + f.a.key}, 1, CaStep::settled).encode()),
			  "not a sequence of PEM certificates"));  // never a key
	CHECK(has(malformed<rpc::DirectoryAnswer>(directory({f.a.key}, 1, CaStep::settled).encode()), "not a sequence of PEM certificates"));
	auto m = MsgPack::unserialize(directory({f.a.certificate}, 1, CaStep::settled).encode());
	m.erase("c");
	CHECK(has(malformed<rpc::DirectoryAnswer>(m.serialize()), "lacks 'c'"));
	auto bad_step = MsgPack::unserialize(directory({f.a.certificate}, 1, CaStep::settled).encode());
	bad_step["s"] = 3;
	CHECK(has(malformed<rpc::DirectoryAnswer>(bad_step.serialize()), "out of range"));
}

void test_keepalive() {
	rpc::Keepalive k{"n", "h:1", "p:2", 5, 1, false, 0, 3};
	k.trusts = 2;
	k.signed_by = 1;
	CHECK(rpc::Keepalive::decode(k.encode()) == k);
	for (const char* key : {"t", "s"}) {
		auto m = MsgPack::unserialize(k.encode());
		m.erase(key);
		CHECK(has(malformed<rpc::Keepalive>(m.serialize()), std::string("lacks '") + key + "'"));
	}
}

// `ca`'s certificate with its public key's point moved off the curve: it parses, its key does not decode.
std::string off_curve(const Ca& ca, bool& parses) {
	const auto c = cluster::pem_certificate(ca.certificate);
	unsigned char* der = nullptr;
	const int n = i2d_X509(c.get(), &der);
	std::string d(reinterpret_cast<const char*>(der), std::size_t(n));
	OPENSSL_free(der);
	const ASN1_BIT_STRING* key = X509_get0_pubkey_bitstr(c.get());
	const auto at = d.find(std::string(reinterpret_cast<const char*>(key->data), std::size_t(key->length)));
	d[at + 2] = char(d[at + 2] ^ 0x01);  // X's first byte, after the 0x04 prefix
	const auto* p = reinterpret_cast<const unsigned char*>(d.data());
	X509* parsed = d2i_X509(nullptr, &p, long(d.size()));
	parses = parsed && !X509_get0_pubkey(parsed);
	X509_free(parsed);
	ERR_clear_error();
	std::string b64(4 * ((d.size() + 2) / 3) + 1, '\0');
	b64.resize(std::size_t(EVP_EncodeBlock(reinterpret_cast<unsigned char*>(b64.data()), reinterpret_cast<const unsigned char*>(d.data()), int(d.size()))));
	std::string pem = "-----BEGIN CERTIFICATE-----\n";
	for (std::size_t i = 0; i < b64.size(); i += 64)
		pem += b64.substr(i, 64) + "\n";
	return pem + "-----END CERTIFICATE-----\n";
}

void test_bundle() {
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_bundle." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	write(dir / "ca.pem", f.a.certificate);
	CHECK(cluster::read_bundle(dir) == std::vector<std::string>{f.a.certificate});  // an older single-CA file: a bundle of one
	write(dir / "node.key", f.under_a.key);
	auto request = cluster::renewal_request(dir, f.cluster);
	CHECK(request.pins == std::vector<ct::Fingerprint>{f.a.pin});
	CHECK(request.cluster == f.cluster);
	CHECK_EQ(request.key, f.under_a.key);
	write(dir / "ca.pem", f.b.certificate + f.a.certificate);
	CHECK(cluster::read_bundle(dir) == (std::vector<std::string>{f.b.certificate, f.a.certificate}));
	request = cluster::renewal_request(dir, f.cluster);
	CHECK(request.pins == (std::vector<ct::Fingerprint>{f.b.pin, f.a.pin}));  // every CA pinned (D5)
	const auto file = (dir / "ca.pem").string();
	const auto refused = [&](const std::string& text, std::string_view why) {
		write(dir / "ca.pem", text);
		const auto e = refusal([&] { cluster::read_bundle(dir); });
		return has(e, file) && has(e, why);
	};
	CHECK(refused(f.b.certificate + f.a.certificate + make_ca(f.cluster).certificate, "3 CAs, past 2"));
	CHECK(refused(f.a.certificate + f.a.certificate, "twice"));  // N11: a damaged file
	CHECK(refused(f.a.certificate + f.a.key, "not a sequence of PEM certificates"));
	CHECK(refused("", "no certificate"));
	CHECK(refused("garbage\n" + f.a.certificate, "not a sequence of PEM certificates"));
	// msg-8: a CA that parses but whose key does not decode has no pin: refused, naming the file.
	bool parses = false;
	const auto bad_key = off_curve(f.b, parses);
	CHECK(parses);
	CHECK(refused(bad_key + f.a.certificate, ""));
	std::filesystem::remove_all(dir);
}

void test_save() {
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_save." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	// Node 2's saved files under A, trusting [B, A] (a trust write): the renewal under B saves.
	write(dir / "node.key", f.under_a.key);
	write(dir / "ca.pem", f.b.certificate + f.a.certificate);
	write(dir / "node.pem", f.under_a.certificate);
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	auto id = cluster::save_joined(dir, f.under_b, f.cluster, 2, both);
	CHECK_EQ(id.node, 2u);
	CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);  // byte-equal, never reordered
	CHECK_EQ(read(dir / "node.pem"), f.under_b.certificate);
	// The Joined's own CA is never what the save writes: the bundle given is (D7).
	auto offered = f.under_b;
	offered.ca = f.b.certificate;
	cluster::save_joined(dir, offered, f.cluster, 2, both);
	CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);
	// C5: a certificate under a CA outside the bundle is refused, nothing saved.
	const auto nothing_saved = [&](const ct::Joined& j, cluster::NodeId node, const std::vector<std::string>& bundle, std::string_view why) {
		const auto pem = read(dir / "ca.pem"), leaf = read(dir / "node.pem");
		const auto e = refusal([&] { cluster::save_joined(dir, j, f.cluster, node, bundle); });
		return has(e, "not saved") && has(e, why) && read(dir / "ca.pem") == pem && read(dir / "node.pem") == leaf;
	};
	CHECK(nothing_saved(f.under_b, 2, {f.a.certificate}, "does not chain to a CA"));
	const auto c = make_ca(f.cluster);
	CHECK(nothing_saved(f.leaf(c, 2, f.under_a.key), 2, both, "does not chain to a CA"));
	CHECK(nothing_saved(f.leaf(f.b, 2, {}), 2, both, "its key is not"));  // another key
	CHECK(nothing_saved(f.leaf(f.b, 3, f.under_a.key), 2, both, "names node 3"));
	CHECK(nothing_saved(f.under_b, 2, {f.a.certificate, f.a.certificate}, "twice"));
	CHECK(nothing_saved(f.under_b, 2, {}, "no CA"));
	std::filesystem::remove_all(dir);
}

void test_sign() {
	const Fixture f;
	const auto by = [&](const ClusterRecord& r) {
		const auto j = cluster::sign_renewal(r, f.cluster, 2, f.under_a.key);
		const auto leaf = cluster::pem_certificate(j.certificate);
		const auto a = cluster::pem_certificate(f.a.certificate), b = cluster::pem_certificate(f.b.certificate);
		CHECK(j.ca.empty());  // the certificate only: its save checks it against the node's bundle
		return ct::join_detail::chains_to(leaf.get(), nullptr, a.get()) ? 'A' : ct::join_detail::chains_to(leaf.get(), nullptr, b.get()) ? 'B' : '?';
	};
	CHECK_EQ(by(f.settled_a()), 'A');
	CHECK_EQ(by(f.trusting()), 'A');
	CHECK_EQ(by(f.resigning()), 'B');
}

void test_founder() {
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_founder." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	write(dir / "ca.pem", f.a.certificate);
	write(dir / "ca.key", f.a.key);
	const auto r = cluster::founder_record(dir, "c");
	CHECK(r && r->cas == (std::vector<cluster::CaEntry>{{f.a.certificate, f.a.key}}) && r->ca_generation == 1 && r->step() == CaStep::settled);
	write(dir / "ca.pem", f.b.certificate + f.a.certificate);
	CHECK(has(refusal([&] { cluster::founder_record(dir, "c"); }), "beside 2 CAs"));
	std::filesystem::remove_all(dir);
}


void test_rules() {
	using std::chrono::milliseconds;
	const milliseconds w(1000);
	// D8's invariant: trusting never; a leaf under the signer never; resigning u x W; settled at once.
	for (const bool under : {false, true}) {
		CHECK(!cluster::invariant_due(CaStep::trusting, under, 0.5, w));
		CHECK(cluster::invariant_due(CaStep::resigning, under, 0.5, w) == (under ? std::nullopt : std::optional(milliseconds(500))));
		CHECK(cluster::invariant_due(CaStep::settled, under, 0.5, w) == (under ? std::nullopt : std::optional(milliseconds(0))));
	}
	// The start cells: 1, under no CA: at once; 1's token clause (N15) and 2: u x W0; 3: armed at R.
	CHECK(cluster::start_due(1, std::nullopt, false, 0.5, w) == milliseconds(0));
	CHECK(cluster::start_due(2, std::nullopt, true, 0.5, w) == milliseconds(0));
	CHECK(cluster::start_due(1, 0, true, 0.25, w) == milliseconds(250));
	CHECK(cluster::start_due(2, 1, false, 0.25, w) == milliseconds(250));  // finding D8: [B, A], leaf A
	CHECK(!cluster::start_due(2, 0, false, 0.25, w));
	CHECK(!cluster::start_due(1, 0, false, 0.25, w));
	CHECK(cluster::renewal_window(3, milliseconds(10000), std::chrono::microseconds(20000)) == milliseconds(10000));
	CHECK(cluster::renewal_window(100000, milliseconds(10000), std::chrono::microseconds(20000)) == milliseconds(2000000));
	// D4's report: G under the first CA, G - 1 under the second, 0 under neither or before a directory.
	CHECK(cluster::ca_report(2, 0) == (cluster::CaReport{2, 2}));
	CHECK(cluster::ca_report(2, 1) == (cluster::CaReport{2, 1}));
	CHECK(cluster::ca_report(2, std::nullopt) == (cluster::CaReport{2, 0}));
	CHECK(cluster::ca_report(0, 0) == cluster::CaReport{});
	const Fixture f;
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	const auto a = cluster::pem_certificate(f.under_a.certificate), b = cluster::pem_certificate(f.under_b.certificate);
	CHECK(cluster::issuer_index(a.get(), both) == std::optional<std::size_t>(1));
	CHECK(cluster::issuer_index(b.get(), both) == std::optional<std::size_t>(0));
	CHECK(!cluster::issuer_index(b.get(), {f.a.certificate}));
	// D7's source: the applied directory's; else the saved bundle, the token's CA first only when outside it and offered (N11); else the offer.
	const std::vector<std::string> only_a{f.a.certificate};
	CHECK(cluster::save_source(both, only_a, f.b.pin, f.b.certificate) == both);
	CHECK(cluster::save_source(std::nullopt, both, std::nullopt, f.a.certificate) == both);
	CHECK(cluster::save_source(std::nullopt, both, f.a.pin, f.b.certificate + f.a.certificate) == both);  // a token older than the replacement
	CHECK(cluster::save_source(std::nullopt, only_a, f.b.pin, f.b.certificate + f.a.certificate) == both);  // the token flow (D10)
	CHECK(cluster::save_source(std::nullopt, only_a, f.b.pin, f.a.certificate) == only_a);
	CHECK(cluster::save_source(std::nullopt, std::nullopt, std::nullopt, f.b.certificate + f.a.certificate) == both);  // a join
}

void test_trust() {
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_trust." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	write(dir / "node.key", f.under_a.key);
	write(dir / "node.pem", f.under_a.certificate);
	write(dir / "ca.pem", f.a.certificate);
	write(dir / "ca.key", f.a.key);
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	auto id = cluster::save_trust(dir, both);
	CHECK(id.tls != nullptr);
	CHECK_EQ(id.node, 2u);
	CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);
	CHECK(!std::filesystem::exists(dir / "ca.key"));  // N4: erased before the first ca.pem rewrite
	// A failed erase fails the write: ca.pem untouched.
	write(dir / "ca.pem", f.a.certificate);
	write(dir / "ca.key" / "held", "x");  // a directory with a file: remove() throws
	CHECK(!refusal([&] { cluster::save_trust(dir, both); }).empty());
	CHECK_EQ(read(dir / "ca.pem"), f.a.certificate);
	std::filesystem::remove_all(dir / "ca.key");
	CHECK(has(refusal([&] { cluster::save_trust(dir, {f.a.certificate, f.a.certificate}); }), "twice"));
	CHECK(has(refusal([&] { cluster::save_trust(dir, {}); }), "no CA"));
	CHECK_EQ(read(dir / "ca.pem"), f.a.certificate);
	std::filesystem::remove_all(dir);
}

// A Renewal on loops this thread polls, its wall clock frozen at `now`; reloads counted, each applied at once. Its
// timers re-read that clock every 1 ms (recheck): a due time fires once the test moves `now`, never as real time passes.
struct Harness {
	asio::io_context home, writer;
	task::asio_scheduler scheduler{home.get_executor()};
	std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
	int reloads = 0, rotated = 0, warnings = 0;
	std::unique_ptr<cluster::Renewal> renewal;
	Harness(const std::filesystem::path& dir, const cluster::Identity& cluster, std::optional<ct::Fingerprint> token_pin = std::nullopt) {
		cluster::Renewal::Options o;
		o.state = dir;
		o.node = 2;
		o.cluster = cluster;
		o.name = "two";
		o.now = [this] { return now; };
		o.bundle = cluster::read_bundle(dir);
		o.token_pin = token_pin;
		o.floor = std::chrono::minutes(10);
		o.per_member = std::chrono::seconds(1);
		o.recheck = std::chrono::milliseconds(1);
		auto id = cluster::load_identity(dir);
		renewal = std::make_unique<cluster::Renewal>(home.get_executor(), task::scheduler_ref::of(scheduler), writer.get_executor(), o, id->tls,
													 [] { return std::vector<cluster::PeerAddress>{}; },
													 [this](std::shared_ptr<asio::ssl::context>, bool rotate, std::chrono::milliseconds, std::function<void()> applied) {
														 ++reloads;
														 rotated += rotate;
														 applied();
													 });
		renewal->on_log = [this](bool warning, const std::string& line) {
			std::printf("  %s%s\n", warning ? "warning: " : "", line.c_str());
			warnings += warning;
		};
		renewal->start();
		poll();
	}
	~Harness() {
		renewal->stop();
		renewal.reset();
	}
	void poll() {
		for (int i = 0; i != 8; ++i) {
			writer.restart();
			writer.poll();
			home.restart();
			home.poll();
		}
	}
	// Both loops until `done`, the frozen clock unmoved: what a round finds does not depend on the host's load; the
	// bound only stops a hang.
	template <class Done> bool run_until(Done done) {
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		while (!done()) {
			if (std::chrono::steady_clock::now() >= end)
				return false;
			writer.restart();
			writer.poll();
			home.restart();
			home.run_for(std::chrono::milliseconds(1));
		}
		return true;
	}
	// A round to its end: it starts (due), then leaves due and saving.
	bool round() {
		using State = cluster::Renewal::State;
		bool began = false;
		return run_until([&] {
			const auto s = renewal->state();
			began = began || s == State::due || s == State::saving;
			return began && s != State::due && s != State::saving;
		});
	}
	// The current wait's end, as an offset from `from`.
	std::chrono::milliseconds after(std::chrono::system_clock::time_point from) const {
		return std::chrono::duration_cast<std::chrono::milliseconds>(renewal->until() - from);
	}
};

rpc::DirectoryCa ca_at(std::vector<std::string> cas, std::uint64_t generation, CaStep step) {
	return {std::move(cas), generation, step};
}

void test_renewal() {
	using std::chrono::milliseconds;
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_renewal." + std::to_string(::getpid()));
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	const milliseconds w0 = std::chrono::minutes(10);
	const auto setup = [&](const std::string& bundle, const ct::Joined& leaf) {
		std::filesystem::remove_all(dir);
		write(dir / "node.key", f.under_a.key);
		write(dir / "node.pem", leaf.certificate);
		write(dir / "ca.pem", bundle);
	};
	{
		// Start cell 2 (finding D8): [B, A], leaf A, no directory: due within W0 by the draw.
		setup(f.b.certificate + f.a.certificate, f.under_a);
		Harness h(dir, f.cluster);
		const auto start = h.now;
		const auto renew = h.renewal->until();
		const auto d = h.after(start);
		CHECK(d >= milliseconds(0) && d < w0);
		const double u = double(d.count()) / double(w0.count());
		// A trusting directory applied before the draw fires: armed at R; trusts 2, signed 1 (leaf under the second CA).
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		CHECK(h.renewal->until() > renew);
		CHECK(h.renewal->report() == (cluster::CaReport{2, 1}));
		CHECK_EQ(h.reloads, 0);  // the same bundle: nothing written
		const auto at_r = h.renewal->until();
		// A resigning one: due at apply + u x W, the same u; W = max(W0, 1000 x 1 s).
		h.now += std::chrono::minutes(1);
		const auto apply = h.now;
		h.renewal->trust(ca_at(both, 2, CaStep::resigning), 1000);
		const auto e = h.after(apply), want = milliseconds(std::int64_t(1000000 * u));
		CHECK(e < at_r - apply);
		CHECK(e - want <= milliseconds(2) && want - e <= milliseconds(2));
		// A later directory of the same step keeps the event: the due time does not move.
		h.now += std::chrono::seconds(5);
		h.renewal->trust(ca_at(both, 2, CaStep::resigning), 1000);
		CHECK(h.after(apply) == e);
		CHECK_EQ(h.warnings, 0);
	}
	{
		// N15: [B], leaf B, token pin A: due within W0; then a settled directory: armed at R, no warning.
		setup(f.b.certificate, f.under_b);
		Harness h(dir, f.cluster, f.a.pin);
		const auto d = h.after(h.now);
		CHECK(d >= milliseconds(0) && d < w0);
		h.renewal->trust(ca_at({f.b.certificate}, 2, CaStep::settled), 4);
		h.poll();
		CHECK(h.after(h.now) > w0);
		CHECK(h.renewal->report() == (cluster::CaReport{2, 2}));
		CHECK_EQ(h.warnings, 0);
		CHECK(h.renewal->state() == cluster::Renewal::State::armed);
	}
	{
		// Start cell 3, then a trust write: [A] with ca.key, leaf A; a trusting directory [B, A] is saved and loaded.
		setup(f.a.certificate, f.under_a);
		write(dir / "ca.key", f.a.key);
		Harness h(dir, f.cluster);
		const auto renew = h.renewal->until();
		CHECK(h.after(h.now) > w0);
		CHECK(h.renewal->report() == cluster::CaReport{});
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);
		CHECK(!std::filesystem::exists(dir / "ca.key"));
		CHECK_EQ(h.reloads, 1);
		CHECK_EQ(h.rotated, 0);  // trusting adds a CA: no link moves
		CHECK(h.renewal->report() == (cluster::CaReport{2, 1}));
		CHECK(h.renewal->until() == renew);
		CHECK_EQ(h.warnings, 0);
		// A failed trust write (ca.key a full directory) keeps the old file and report, and warns.
		write(dir / "ca.key" / "held", "x");
		h.renewal->trust(ca_at({f.b.certificate}, 2, CaStep::settled), 4);
		h.poll();
		CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);
		CHECK(h.renewal->report() == (cluster::CaReport{2, 1}));
		CHECK(h.warnings >= 1);
	}
	std::filesystem::remove_all(dir);
}

// The cut cell (docs/mechanisms/ca-replace.md, "The cut cell"), one block per row.
void test_cut() {
	using std::chrono::milliseconds;
	using State = cluster::Renewal::State;
	const Fixture f;
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_cut." + std::to_string(::getpid()));
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	const milliseconds w = std::chrono::minutes(10);  // W = max(W0, 4 x 1 s)
	const auto setup = [&](const std::string& bundle, const ct::Joined& leaf) {
		std::filesystem::remove_all(dir);
		write(dir / "node.key", f.under_a.key);
		write(dir / "node.pem", leaf.certificate);
		write(dir / "ca.pem", bundle);
	};
	{
		// trusting: [B, A], leaf A, armed at R; Unheard: due within u x W; Heard: R again (mutant cut-kept).
		setup(f.b.certificate + f.a.certificate, f.under_a);
		Harness h(dir, f.cluster);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		const auto r = h.renewal->until();
		CHECK(h.after(h.now) > w);
		h.renewal->unheard(true);
		CHECK(h.after(h.now) >= milliseconds(0) && h.after(h.now) < w);
		h.renewal->unheard(false);
		CHECK(h.renewal->until() == r);
		// One per episode: a second episode fires again, Heard drops it again.
		h.renewal->unheard(true);
		CHECK(h.renewal->until() < r);
		h.renewal->unheard(false);
		CHECK(h.renewal->until() == r);
		CHECK_EQ(h.warnings, 0);
	}
	{
		// D9: one CA, Unheard: nothing; trusting [B, A] loads while down: due within u x W of the load (mutant cut-edge-only).
		setup(f.a.certificate, f.under_a);
		write(dir / "ca.key", f.a.key);
		Harness h(dir, f.cluster);
		const auto r = h.renewal->until();
		h.renewal->unheard(true);
		CHECK(h.renewal->until() == r);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		CHECK_EQ(read(dir / "ca.pem"), f.b.certificate + f.a.certificate);
		CHECK(h.after(h.now) >= milliseconds(0) && h.after(h.now) < w);
		// The condition holding again in the same episode fires nothing more.
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		CHECK(h.renewal->until() == r);
	}
	{
		// D9's variant: Unheard with start cell 2's round pending: unchanged; the first trusting directory
		// re-arms it at R, still down: the cut round is due within u x W (mutant cut-edge-only).
		setup(f.b.certificate + f.a.certificate, f.under_a);
		Harness h(dir, f.cluster);
		const auto start = h.renewal->until();
		h.renewal->unheard(true);
		CHECK(h.renewal->until() == start);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		CHECK(h.after(h.now) >= milliseconds(0) && h.after(h.now) < w);
	}
	{
		// signed, and two CAs steady: [B, A], leaf B: no episode renews (mutant cut-no-leaf-check).
		setup(f.b.certificate + f.a.certificate, f.under_b);
		Harness h(dir, f.cluster);
		const auto r = h.renewal->until();
		for (int i = 0; i != 3; ++i) {
			h.renewal->unheard(true);
			CHECK(h.renewal->until() == r);
			h.renewal->unheard(false);
		}
		h.renewal->trust(ca_at(both, 2, CaStep::resigning), 4);
		h.renewal->unheard(true);
		CHECK(h.renewal->until() == r);
		CHECK_EQ(h.renewal->renewed(), 0u);
	}
	{
		// resigning (and settle): a round already due; Unheard leaves it.
		setup(f.b.certificate + f.a.certificate, f.under_a);
		Harness h(dir, f.cluster);
		h.renewal->trust(ca_at(both, 2, CaStep::resigning), 4);
		const auto due = h.renewal->until();
		h.renewal->unheard(true);
		CHECK(h.renewal->until() == due);
		h.renewal->unheard(false);
		CHECK(h.renewal->until() == due);
	}
	{
		// N18: a pending cut round, then settled [B] applies: its invariant replaces it, due at once (the
		// round runs; with no target it backs off).
		setup(f.b.certificate + f.a.certificate, f.under_a);
		Harness h(dir, f.cluster);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);
		h.poll();
		h.renewal->unheard(true);
		CHECK(h.renewal->state() == State::armed && h.after(h.now) < w);
		h.renewal->trust(ca_at({f.b.certificate}, 2, CaStep::settled), 4);
		CHECK(h.round());
		CHECK_EQ(read(dir / "ca.pem"), f.b.certificate);
		CHECK(h.renewal->state() == State::backoff);
	}
	{
		// N17, N21: the cut round fails twice, its mark kept through the backoff; Heard: armed at R (mutant cut-kept).
		setup(f.a.certificate, f.under_a);  // [A] at start: armed at R
		Harness h(dir, f.cluster);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);  // written: [B, A] loaded
		h.poll();
		const auto r = h.renewal->until();
		h.renewal->unheard(true);
		for (int i = 0; i != 2; ++i) {
			h.now = h.renewal->until() + milliseconds(1);
			CHECK(h.round());
			CHECK(h.renewal->state() == State::backoff);
		}
		CHECK(h.renewal->until() < r);
		h.renewal->unheard(false);
		CHECK(h.renewal->state() == State::armed);
		CHECK(h.renewal->until() == r);
	}
	{
		// quorum-loss-trusting, every node: Unheard at once spreads the cut rounds over [0, W), one draw per
		// node; each fails (no leader) and backs off; Heard: every node armed at R, none renewed (mutant cut-kept).
		std::vector<std::unique_ptr<Harness>> nodes;
		std::vector<std::chrono::system_clock::time_point> rs;
		std::set<std::int64_t> dues;
		for (int i = 0; i != 6; ++i) {
			const auto d = dir / ("node" + std::to_string(i));
			write(d / "node.key", f.under_a.key);
			write(d / "node.pem", f.under_a.certificate);
			write(d / "ca.pem", f.a.certificate);  // [A] at start: armed at R
			auto& h = *nodes.emplace_back(std::make_unique<Harness>(d, f.cluster));
			h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);  // written: [B, A] loaded
			h.poll();
			rs.push_back(h.renewal->until());
			h.renewal->unheard(true);
			CHECK(h.after(h.now) >= milliseconds(0) && h.after(h.now) < w);
			dues.insert(h.after(h.now).count());
		}
		CHECK(dues.size() > 1);
		for (auto& h : nodes) {
			h->now = h->renewal->until() + milliseconds(1);
			CHECK(h->round());
			CHECK(h->renewal->state() == State::backoff);
		}
		for (std::size_t i = 0; i != nodes.size(); ++i) {
			nodes[i]->renewal->unheard(false);
			CHECK(nodes[i]->renewal->state() == State::armed);
			CHECK(nodes[i]->renewal->until() == rs[i]);
			CHECK_EQ(nodes[i]->renewal->renewed(), 0u);
		}
	}
	{
		// Heard while the cut round is in flight: it runs to its end; failing, it re-arms at R, no backoff.
		setup(f.a.certificate, f.under_a);  // [A] at start: armed at R
		Harness h(dir, f.cluster);
		h.renewal->trust(ca_at(both, 2, CaStep::trusting), 4);  // written: [B, A] loaded
		h.poll();
		const auto r = h.renewal->until();
		h.renewal->unheard(true);
		h.now = h.renewal->until() + milliseconds(1);
		CHECK(h.run_until([&] { return h.renewal->state() == State::due; }));
		h.renewal->unheard(false);
		CHECK(h.renewal->state() == State::due);
		CHECK(h.run_until([&] { return h.renewal->state() != State::due; }));
		CHECK(h.renewal->state() == State::armed);
		CHECK(h.renewal->until() == r);
	}
	std::filesystem::remove_all(dir);
}

// D1's driver on a fake steady clock (N12): trusting waits for every member, down ones included,
// until its deadline from the start; resigning for every up node, until its deadline from the last
// progress; a new step restarts both.
// CaDriver on fake hooks, a 1 ms tick: the guard (leads, full_at) holds when it acts, not only when it
// read. A lead lost with its keepalive table makes every other member read as down (C1).
struct FakeLead {
	using C = cluster::CaDriver::Clock;
	asio::io_context home;
	bool leads = true;
	std::optional<C::time_point> full = C::now() - std::chrono::hours(1);  // the term: its full_at
	std::vector<cluster::CaMember> members{{1, true, {2, 2}}, {2, true, {2, 1}}};
	std::function<void(std::optional<ClusterRecord>)> pending;
	int advances = 0;
	std::unique_ptr<cluster::CaDriver> d;
	FakeLead() {
		cluster::CaDriver::Options o;
		o.interval = std::chrono::milliseconds(1);
		o.drained = std::chrono::milliseconds(1);
		o.trusting = o.resigning = std::chrono::hours(2);
		cluster::CaDriver::Hooks h;
		h.leads = [this] { return leads; };
		h.full_at = [this] { return full; };
		h.members = [this] { return members; };
		h.record = [this](std::function<void(std::optional<ClusterRecord>)> done) { pending = std::move(done); };
		h.advance = [this](std::uint64_t, CaStep, std::function<void(std::optional<ClusterRecord>)> done) {
			++advances;
			done(std::nullopt);
		};
		h.log = [](bool, const std::string&) {};
		d = std::make_unique<cluster::CaDriver>(home.get_executor(), o, h);
		d->start();
	}
	~FakeLead() { d->stop(); }
	void run_for(std::chrono::milliseconds t) {
		home.restart();
		home.run_for(t);
	}
	// Runs ticks until a record read is in flight.
	bool until_read() {
		for (int i = 0; !pending && i != 1000; ++i)
			run_for(std::chrono::milliseconds(1));
		return bool(pending);
	}
	void answer(const ClusterRecord& r) {
		std::exchange(pending, nullptr)(r);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));  // past `drained`
	}
};

void driver_terms() {
	using C = FakeLead::C;
	ClusterRecord r;
	r.cas = {{"b", "bk"}, {"a", ""}};
	r.ca_generation = 2;
	CHECK(r.step() == CaStep::resigning);
	const std::vector<cluster::CaMember> lost{{1, true, {2, 2}}, {2, false, {2, 1}}};  // no table: node 2 not up
	{  // the lead moves while the read runs, its table with it: nothing advances
		FakeLead f;
		CHECK(f.until_read());
		f.answer(r);  // node 2 up and not signed under G
		CHECK_EQ(f.advances, 0);
		CHECK(f.until_read());
		f.leads = false;
		f.full.reset();
		f.members = lost;
		f.answer(r);
		CHECK_EQ(f.advances, 0);
	}
	{  // a later election while the read runs: a new term, not yet full, decides nothing
		FakeLead f;
		CHECK(f.until_read());
		f.answer(r);
		CHECK(f.until_read());
		f.full = C::now() + std::chrono::hours(1);
		f.members = lost;
		f.answer(r);
		CHECK_EQ(f.advances, 0);
		f.run_for(std::chrono::milliseconds(5));
		CHECK(!f.pending);            // before its full_at no read is issued
		CHECK(!f.d->status().known);  // and the earlier term's clock is gone
	}
	{  // a later election between two ticks: the step starts again at the new term's full_at
		FakeLead f;
		const auto first = *f.full;
		CHECK(f.until_read());
		f.answer(r);
		CHECK(f.d->status().start == first);
		const auto second = C::now() - std::chrono::milliseconds(1);
		f.full = second;
		CHECK(f.until_read());
		f.answer(r);
		CHECK(f.d->status().known);
		CHECK(f.d->status().start == second);
		CHECK_EQ(f.advances, 0);
	}
}

void test_driver() {
	using C = cluster::CaClock::Clock;
	using cluster::CaAdvance;
	using cluster::CaMember;
	const auto t0 = C::time_point(std::chrono::hours(1));
	const auto T = std::chrono::seconds(600);
	const auto B = std::chrono::seconds(35);  // the rotation bound: drain_by 30 s + one handshake 5 s
	cluster::CaClock k;
	k.observe(2, CaStep::trusting, t0);
	// Node 3 down and never reported: trusting waits for it.
	std::vector<CaMember> m{{1, true, {2, 1}}, {2, true, {2, 1}}, {3, false, {0, 0}}};
	auto d = k.decide(m, t0 + std::chrono::seconds(599), T, T, B);
	CHECK(d.advance == CaAdvance::none);
	CHECK(d.behind == (std::vector<std::uint64_t>{3}));
	d = k.decide(m, t0 + T, T, T, B);
	CHECK(d.advance == CaAdvance::resign);
	CHECK(d.deadline);
	CHECK(d.behind == (std::vector<std::uint64_t>{3}));
	// Every member trusting: at once, no deadline; a stale report (trusts 1) holds it.
	m[2] = {3, true, {1, 1}};
	CHECK(k.decide(m, t0, T, T, B).advance == CaAdvance::none);
	m[2] = {3, false, {2, 1}};  // reported trusting before it went down: its ca.pem holds [B, A] (Q8)
	d = k.decide(m, t0, T, T, B);
	CHECK(d.advance == CaAdvance::resign);
	CHECK(!d.deadline);
	// The same step observed again keeps its start; a new one restarts.
	k.observe(2, CaStep::trusting, t0 + std::chrono::seconds(300));
	CHECK(k.start() == t0);
	const auto t1 = t0 + std::chrono::seconds(10);
	k.observe(2, CaStep::resigning, t1);
	CHECK(k.start() == t1);
	CHECK(k.progress() == t1);
	// resigning: a down node is not waited for; progress moves the deadline.
	m = {{1, true, {2, 2}}, {2, true, {2, 1}}, {3, false, {2, 1}}};
	d = k.decide(m, t1 + std::chrono::seconds(500), T, T, B);
	CHECK(d.advance == CaAdvance::none);
	CHECK(d.behind == (std::vector<std::uint64_t>{2}));
	CHECK(k.progress() == t1 + std::chrono::seconds(500));  // node 1 seen signed under G
	CHECK(k.decide(m, t1 + std::chrono::seconds(1000), T, T, B).advance == CaAdvance::none);  // 500 s after the progress
	d = k.decide(m, t1 + std::chrono::seconds(1100), T, T, B);
	CHECK(d.advance == CaAdvance::settle);
	CHECK(d.deadline);
	CHECK(k.progress() == t1 + std::chrono::seconds(500));  // a node seen once moves it once
	// Every up member signed: settle waits the rotation bound after the last first sight (F4), the
	// old links' life; node 2, first seen at 1101 s, moves it there.
	m[1].report.signed_by = 2;
	const auto last = t1 + std::chrono::seconds(1101);
	d = k.decide(m, last, T, T, B);
	CHECK(d.advance == CaAdvance::none);
	CHECK(d.behind.empty());
	CHECK(k.progress() == last);
	CHECK(k.decide(m, last + B - std::chrono::milliseconds(1), T, T, B).advance == CaAdvance::none);
	d = k.decide(m, last + B, T, T, B);
	CHECK(d.advance == CaAdvance::settle);
	CHECK(!d.deadline);
	// A new leader (an election clears the clock) counts the bound from its own first sight of each report.
	{
		cluster::CaClock n;
		const auto t2 = last + std::chrono::seconds(20);
		n.observe(2, CaStep::resigning, t2);
		const auto seen = t2 + std::chrono::seconds(3);
		CHECK(n.decide(m, seen, T, T, B).advance == CaAdvance::none);
		CHECK(n.progress() == seen);
		CHECK(n.decide(m, seen + B - std::chrono::milliseconds(1), T, T, B).advance == CaAdvance::none);
		CHECK(n.decide(m, seen + B, T, T, B).advance == CaAdvance::settle);
	}
	// The deadline row holds with a bound longer than it: a behind member settles at the deadline.
	{
		cluster::CaClock n;
		n.observe(2, CaStep::resigning, t1);
		std::vector<CaMember> one{{1, true, {2, 2}}, {2, true, {2, 1}}};
		const auto short_deadline = std::chrono::seconds(20);
		CHECK(n.decide(one, t1 + std::chrono::seconds(1), short_deadline, short_deadline, B).advance == CaAdvance::none);
		d = n.decide(one, t1 + std::chrono::seconds(21), short_deadline, short_deadline, B);
		CHECK(d.advance == CaAdvance::settle);
		CHECK(d.deadline);
	}
	// settled: nothing to drive.
	k.observe(2, CaStep::settled, t1);
	CHECK(k.decide(m, t1 + std::chrono::hours(9), T, T, B).advance == CaAdvance::none);
	driver_terms();
}

// D11's CA file checks, by message; a generated CA is a fresh key.
// Each check that fails leaves the thread's OpenSSL error queue as it found it: a transport loop's next
// would-block SSL_read would otherwise read the stale error as fatal and end its link (F1).
void test_errors() {
	const Fixture f;
	const auto clean = [](std::string_view what) {
		const bool empty = ERR_peek_error() == 0;
		if (!empty)
			std::fprintf(stderr, "  %s left an OpenSSL error\n", std::string(what).c_str());
		ERR_clear_error();
		return empty;
	};
	ERR_clear_error();
	const std::vector<std::string> both{f.b.certificate, f.a.certificate};
	const auto a = cluster::pem_certificate(f.under_a.certificate);
	CHECK(cluster::issuer_index(a.get(), both) == std::optional<std::size_t>(1));  // fails B first
	CHECK(clean("issuer_index under the second CA"));
	CHECK(!cluster::issuer_index(a.get(), {f.b.certificate}));
	CHECK(clean("issuer_index under none"));
	CHECK(!cluster::pem_certificate("not a certificate"));
	CHECK(clean("pem_certificate"));
	CHECK(has(refusal([] { (void)cluster::split_bundle("-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n", "x"); }), "not a sequence"));
	CHECK(clean("split_bundle"));
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_errors." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	write(dir / "node.key", f.under_a.key);
	write(dir / "ca.pem", f.b.certificate + f.a.certificate);
	write(dir / "node.pem", f.under_a.certificate);
	(void)cluster::save_joined(dir, f.under_a, f.cluster, 2, both);  // chains to A after failing B
	CHECK(clean("save_joined"));
	CHECK(has(refusal([&] { (void)cluster::save_joined(dir, f.under_b, f.cluster, 2, {f.a.certificate}); }), "does not chain"));
	CHECK(clean("save_joined refused"));
	cluster::ClusterRecord r;
	r.cas = {{f.a.certificate, f.a.key}};
	r.ca_generation = 1;
	write(dir / "ca-file.pem", f.b.certificate + f.a.key);
	CHECK(!cluster::new_ca(f.cluster, cluster::read_ca_file(dir / "ca-file.pem").file, r, std::chrono::seconds(86400)).refusal.empty());
	CHECK(clean("new_ca refused"));
	ERR_raise(ERR_LIB_X509, X509_R_CERT_ALREADY_IN_HASH_TABLE);  // an error from before is kept
	(void)cluster::issuer_index(a.get(), both);
	CHECK(ERR_peek_error() != 0);
	ERR_clear_error();
	std::filesystem::remove_all(dir);
}

void test_newca() {
	const auto dir = std::filesystem::current_path() / ("test_ca_replace_newca." + std::to_string(::getpid()));
	std::filesystem::create_directories(dir);
	const auto cluster_id = ct::fresh_identity();
	const auto a = ct::found_ca(cluster_id, "Xapiand cluster", std::chrono::hours(24 * 365));
	cluster::ClusterRecord r;
	r.cas = {{ct::certificate_pem(a.certificate.get()), ct::key_pem(a.key.get())}};
	r.ca_generation = 1;
	const auto day = std::chrono::seconds(86400);
	const auto made = cluster::new_ca(cluster_id, std::nullopt, r, day);
	CHECK(made.refusal.empty());
	CHECK(!made.entry.certificate.empty() && !made.entry.key.empty());
	CHECK(made.entry.certificate != r.cas[0].certificate);
	const auto refused = [&](const std::string& text, std::string_view why) {
		write(dir / "ca-file.pem", text);
		const auto got = cluster::new_ca(cluster_id, cluster::read_ca_file(dir / "ca-file.pem").file, r, day);
		CHECK(got.refusal.find(why) != std::string::npos);
		if (got.refusal.find(why) == std::string::npos)
			std::fprintf(stderr, "  refusal: %s (wanted %s)\n", got.refusal.c_str(), std::string(why).c_str());
		CHECK(got.entry.certificate.empty());
	};
	refused(r.cas[0].certificate + r.cas[0].key, "the key of a CA in the bundle");
	const auto b = ct::found_ca(cluster_id, "Xapiand cluster", std::chrono::hours(24 * 365));
	refused(ct::certificate_pem(b.certificate.get()) + r.cas[0].key, "the key is not the certificate's");
	refused(ct::certificate_pem(b.certificate.get()), "no one certificate and one private key");
	const auto short_lived = ct::found_ca(cluster_id, "Xapiand cluster", std::chrono::hours(1));
	refused(ct::certificate_pem(short_lived.certificate.get()) + ct::key_pem(short_lived.key.get()), "less than one certificate lifetime");
	write(dir / "ca-file.pem", ct::certificate_pem(b.certificate.get()) + ct::key_pem(b.key.get()));
	const auto ok = cluster::new_ca(cluster_id, cluster::read_ca_file(dir / "ca-file.pem").file, r, day);
	CHECK(ok.refusal.empty());
	CHECK_EQ(ok.entry.certificate, ct::certificate_pem(b.certificate.get()));
	// The route answers 400 with the refusal; nothing blocks the socket's thread or reads past the cap.
	const auto read_refusal = [](const std::filesystem::path& path, std::string_view why) {
		const auto got = cluster::read_ca_file(path);
		CHECK(!got.file);
		CHECK_EQ(got.refusal, path.string() + " " + std::string(why));
	};
	read_refusal(dir / "missing.pem", "does not read");
	read_refusal(dir, "is not a regular file");
	read_refusal("/dev/zero", "is not a regular file");
	const auto fifo = dir / "ca-fifo";
	CHECK(::mkfifo(fifo.c_str(), 0600) == 0);
	read_refusal(fifo, "is not a regular file");  // no writer: open would block without O_NONBLOCK
	write(dir / "ca-file.pem", std::string(cluster::ca_file_cap + 1, 'x'));
	read_refusal(dir / "ca-file.pem", "is larger than 64 KiB");
	write(dir / "ca-file.pem", std::string(cluster::ca_file_cap, 'x'));
	const auto at_cap = cluster::read_ca_file(dir / "ca-file.pem");
	CHECK(at_cap.file && at_cap.file->text.size() == cluster::ca_file_cap && at_cap.refusal.empty());
	std::filesystem::remove_all(dir);
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"record", test_record}, {"directory", test_directory}, {"keepalive", test_keepalive}, {"bundle", test_bundle},
						  {"save", test_save},	   {"sign", test_sign},			  {"founder", test_founder},	 {"rules", test_rules},
						  {"trust", test_trust},   {"renewal", test_renewal},		  {"cut", test_cut},		  {"driver", test_driver},	 {"newca", test_newca},
						  {"errors", test_errors}};
	for (const auto& c : cases) {
		if (argc > 1 && std::strcmp(argv[1], c.name) != 0)
			continue;
		std::printf("%s\n", c.name);
		c.run();
	}
	if (testh::failures) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
