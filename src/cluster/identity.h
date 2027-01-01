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

// A node's identity in its state directory (docs/design/cluster-membership.md M1, M2, M4): the
// files consensus's Joined::save writes, node.key, ca.pem and node.pem, whose certificate names
// spiffe://<cluster id: 32 hex digits>/xapiand/node/<node id>. A node without them founds a cluster
// of one, or joins with a token (docs/mechanisms/cluster-membership.md, "Joining with a token").

#pragma once

#include <chrono>      // for std::chrono::milliseconds
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <memory>      // for std::shared_ptr
#include <optional>    // for std::optional
#include <string>      // for std::string
#include <string_view> // for std::string_view
#include <vector>      // for std::vector

#include <asio/ssl/context.hpp>
#include <consensus/transport/admission_join.h>  // for JoinToken, JoinRefused
#include <consensus/transport/resolve.h>         // for PeerAddress
#include <consensus/transport/seeds.h>           // for SeedOptions

#include "cluster/tokens.h"  // for ClusterRecord

namespace cluster {

using kronuz::consensus::Identity;
using kronuz::consensus::NodeId;
using kronuz::consensus::transport::JoinRefused;
using kronuz::consensus::transport::PeerAddress;

struct NodeIdentity {
	NodeId node = 0;
	Identity cluster{};
	std::shared_ptr<asio::ssl::context> tls;  // its certificate and key, trusting the cluster CA
};

// The certificates' URI prefix for `cluster`: spiffe://<32 hex digits>/xapiand/node/.
std::string node_prefix(const Identity& cluster);
std::string hex(const Identity& cluster);

// The node and cluster a certificate's URI names, or why not (`what` names it in the message).
struct CertificateNames {
	NodeId node = 0;
	Identity cluster{};
	std::string error;
};
CertificateNames certificate_names(const X509* cert, const std::string& what);

// The identity saved in `dir`: nullopt without node.pem; throws std::runtime_error naming what is
// wrong with the files.
std::optional<NodeIdentity> load_identity(const std::filesystem::path& dir);

// M7: the admission number this directory last saved (`admission`, decimal, then a crc32c seal),
// 0 for none; saved by replacing the file, synced, before the number is presented. A damaged file
// throws naming it.
std::uint64_t load_admission(const std::filesystem::path& dir);
void save_admission(const std::filesystem::path& dir, std::uint64_t number);

// A10: the other members' cluster addresses (`peers`, one host:port a line) as the last applied
// directory named them, replaced by rename, synced; dialed as seeds at the next start besides
// --seed, so members find each other with any seed gone. None when absent.
std::vector<std::string> load_peers(const std::filesystem::path& dir);
void save_peers(const std::filesystem::path& dir, const std::vector<std::string>& peers);
// M5: the retired nodes the applied directories named (`removed`, one id a line, ascending, then a crc32c seal), saved
// as `peers`; a start removes them from its own pins before it serves, so a restart never trusts one on first use, and
// never serves them on (S7). None when absent; a damaged file throws naming it.
std::vector<NodeId> load_removed(const std::filesystem::path& dir);
void save_removed(const std::filesystem::path& dir, const std::vector<NodeId>& nodes);

// M6: the marker a node that left saves in its state directory (`retired`, replaced by rename,
// synced) before it asks to be retired; a directory holding it never runs (resolve_identity).
void save_retired(const std::filesystem::path& dir, NodeId node, const Identity& cluster);
bool is_retired(const std::filesystem::path& dir);
// M6: a retired node's data deleted, everything under `data` but the marker in `state`.
void erase_retired(const std::filesystem::path& data, const std::filesystem::path& state);

// Founds a cluster of one in `dir`: a random id, a P-256 CA for ten years, and node 1's key and
// certificate, which the CA signs as any join's; the CA key is saved as ca.key (0600) until the
// root's cluster record holds it. Returns the identity and the record the root starts from.
struct Founded {
	NodeIdentity identity;
	ClusterRecord record;
};
Founded found_cluster(const std::filesystem::path& dir, std::string name);
// A10: a founder's ca.key deleted once the root's cluster record holds the CA (the directory
// synced); from then the key is in the root's records alone.
void erase_ca_key(const std::filesystem::path& dir);
// The cluster record a founder's ca.key and ca.pem make, for a root that holds none yet (a crash
// between founding and the root's first write); nullopt without ca.key. Throws naming the file when
// ca.pem is not self-signed or ca.key is not its key.
std::optional<ClusterRecord> founder_record(const std::filesystem::path& dir, std::string name);

// M8: the validity a signing process (the founder, a root leader) gives node certificates: 365
// days; in a test build (XAPIAND_CLUSTER_TEST_SWITCHES), XAPIAND_CLUSTER_CERT_LIFETIME seconds.
std::chrono::seconds certificate_lifetime();
// M8: the issuer's retry window for `lifetime`, min(10 min, lifetime / 12): a renewal, at least
// 7/12 of a lifetime after the last issue, is never answered with the certificate it replaces.
std::chrono::seconds issuer_retry(std::chrono::seconds lifetime);

// M8: when a certificate of validity L (notAfter - notBefore) renews: notBefore + 2/3 L - j, j =
// `jitter` (in [0, 1)) times L/12; past `warn`, notBefore + 5/6 L, a failed renewal warns. nullopt
// for a certificate whose times do not read.
struct RenewalTimes {
	std::chrono::system_clock::time_point begins, renew, warn, expires;
};
std::optional<RenewalTimes> renewal_times(const X509* certificate, double jitter);

// docs/design/ca-replace.md D5: the CAs `dir`'s ca.pem holds, newest first, one PEM entry each.
// Throws naming the file for none, past max_bundle, one CA twice, or anything but certificates.
std::vector<std::string> read_bundle(const std::filesystem::path& dir);

// M8: what a renewal sends, read from `dir`: the saved key, and the pins of every CA of the saved
// bundle (ca-replace.md D5, D6), with no secret: the root's admission answers it by the key's pin
// alone. Throws naming the file.
struct RenewalRequest {
	Identity cluster{};
	std::vector<kronuz::consensus::transport::Fingerprint> pins;
	std::string key;  // PEM
};
RenewalRequest renewal_request(const std::filesystem::path& dir, const Identity& cluster);

// A join's or a renewal's exchange with the member at `at` (consensus's `join` over `pins`, with
// `secret`, bounded by `limit`), asking to be `node` (0: a new node); throws std::runtime_error when
// an asked node gets another.
task::task<kronuz::consensus::transport::Joined> join_exchange(asio::any_io_executor executor, task::scheduler_ref loop,
															   asio::ip::tcp::endpoint at, Identity cluster,
															   std::vector<kronuz::consensus::transport::Fingerprint> pins, std::string secret,
															   std::string key, std::string detail, NodeId node = 0,
															   std::chrono::milliseconds limit = std::chrono::milliseconds(10000));

// ca-replace.md D7, every path's one save: `joined`'s certificate saved with `bundle` as ca.pem
// (Joined::save: node.pem last) and loaded back. Refuses, saving nothing, a bundle bundle_pins
// refuses, a certificate that does not chain to a CA of `bundle` on this node's clock, whose key
// is not the saved node.key's, or that names another cluster, or another node than `node` when one
// is given. The caller picks `bundle`: the applied directory's, else the saved ca.pem, else the
// offer's (Joined::ca).
NodeIdentity save_joined(const std::filesystem::path& dir, const kronuz::consensus::transport::Joined& joined, const Identity& cluster,
						 NodeId node, const std::vector<std::string>& bundle);

// ca-replace.md D5, a trust write: `dir`'s ca.key erased first (the directory synced; a failed
// erase throws, ca.pem untouched), then `bundle` published as ca.pem (crash-whole by rename), then
// the identity loaded back with it. Throws naming the refusal: a bundle bundle_pins refuses, none.
NodeIdentity save_trust(const std::filesystem::path& dir, const std::vector<std::string>& bundle);

// M8's issue from the root's copy: node `node`'s certificate for its saved key (`key_pem`), signed in process by
// `record`'s signer (ClusterRecord::signer) through the Issuer a root leader uses, for certificate_lifetime(). The
// caller has admitted the key as `node` (RootRecords::issue_from_copy). The answer holds the certificate alone, no CA:
// its save checks it against the node's own bundle (ca-replace.md D7). Throws naming what failed.
kronuz::consensus::transport::Joined sign_renewal(const ClusterRecord& record, const Identity& cluster, NodeId node, const std::string& key_pem);

// The reason prefix of a join refusal that is no verdict on the token: the member knows no root
// leader, or the leader did not answer or issue. The joiner waits and asks again.
inline constexpr std::string_view join_unavailable = "unavailable: ";

// A token join's multicast seeds (docs/mechanisms/cluster-discovery.md): the members' announcements of `service`,
// heard with `options`.
struct JoinMulticast {
	kronuz::consensus::transport::SeedOptions options;
	std::string service;
};
// SeedOptions' defaults (D141's group and port); in a test build, XAPIAND_CLUSTER_MULTICAST=ADDRESS:PORT puts the
// group's port at PORT and the interface at ADDRESS, TTL 0, so a test's announcements stay on that interface.
kronuz::consensus::transport::SeedOptions multicast_options();
// `limit`; in a test build, XAPIAND_CLUSTER_JOIN_LIMIT_MS milliseconds when set.
std::chrono::milliseconds join_limit(std::chrono::milliseconds limit);

// Joins with `token` (its text) through the first of `seeds` that answers, or of the members
// `multicast` hears, saving the key before the first request so a retry is the same node; waits
// between rounds, 100 ms doubling to 5 s (listening, with `multicast`), telling `waiting` the
// cluster id it waits on, until `limit`, also after a `join_unavailable` refusal. A heard seed is a
// hint: any failure there but a member's answer after it proved the token's CA is skipped, told to
// `waiting`, and asked again after Seeds' backoff. A refusal of the name draws another with
// `rename` (a generated name) and asks again, up to 16 times; `named`, when given, holds the name
// the join used. Throws JoinRefused for any other refusal (malformed or another version's token
// included, the name when `rename` is empty or its draws are all taken), std::runtime_error with no
// seed to ask or past `limit`.
NodeIdentity join_cluster(const std::filesystem::path& dir, const std::string& token, const std::vector<PeerAddress>& seeds,
						  std::string detail, std::chrono::milliseconds limit,
						  std::function<void(const std::string&)> waiting = {},
						  std::function<std::string()> rename = {}, std::string* named = nullptr,
						  const std::optional<JoinMulticast>& multicast = std::nullopt);

// The identity a run starts as, by its state directory and `token` (empty: none), as the table in
// docs/design/cluster-membership.md ("Commands and directory states") reads: a saved identity runs,
// ignoring a token of its own cluster; nothing founds without a token and joins with one (through
// `seeds` and the members `multicast` hears: join_cluster); a saved key alone needs the token; a retired marker refuses either way (`retired`). A torn founding
// (ca.key and no node.pem) is discarded first, ca.key last (docs/mechanisms/cluster-identity.md). Throws
// std::runtime_error naming the refusal, in `name (detail)` form:
// `cluster` (another cluster's token), `token` (a key and no token), or the join's (`malformed`,
// `expired`, `revoked`, `used`, `token`, `ca`, `cluster`). No message holds the token's secret.
struct Resolved {
	NodeIdentity identity;
	bool founded = false;  // founded now, named `cluster`: the root starts from founder_record's
	bool joined = false;   // joined now with the token, its join detail `node`
	std::string name;      // the name a join recorded: `node`, or the one `rename` drew
};
Resolved resolve_identity(const std::filesystem::path& dir, const std::string& token, const std::vector<PeerAddress>& seeds,
						  const std::string& node, const std::string& cluster, std::chrono::milliseconds limit,
						  std::function<void(const std::string&)> waiting = {}, std::function<std::string()> rename = {},
						  const std::optional<JoinMulticast>& multicast = std::nullopt);

} // namespace cluster
