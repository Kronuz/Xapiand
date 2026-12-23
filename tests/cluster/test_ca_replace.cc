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
//   xapiand_cluster_test_ca_replace [case]

#include "cluster/ca_replace.h"
#include "cluster/identity.h"
#include "cluster/rpc_methods.h"
#include "cluster/tokens.h"
#include "test_harness.h"

#include <cstring>     // for std::strcmp
#include <fstream>     // for std::ofstream, std::ifstream
#include <iterator>    // for std::istreambuf_iterator
#include <unistd.h>    // for getpid

#include <consensus/transport/founding.h>  // for found_ca, found_node, fresh_identity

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

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"record", test_record}, {"directory", test_directory}, {"keepalive", test_keepalive}, {"bundle", test_bundle},
						  {"save", test_save},	   {"sign", test_sign},			  {"founder", test_founder}};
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
