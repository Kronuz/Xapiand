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

// The cluster record (docs/design/cluster-membership.md M1, M4), kept in the root directory
// record's attributes: the cluster's name, its CAs (docs/design/ca-replace.md D2) and the join tokens, of which the root keeps
// only each secret's SHA-256 (docs/mechanisms/cluster-membership.md, "Joining with a token").

#pragma once

#include <chrono>    // for std::chrono::milliseconds
#include <cstdint>   // for std::uint64_t, std::uint32_t, std::int64_t
#include <optional>  // for std::optional
#include <string>    // for std::string
#include <stdexcept>  // for std::runtime_error
#include <string_view>
#include <vector>    // for std::vector

#include <consensus/transport/hello.h>  // for Fingerprint

namespace cluster {

using kronuz::consensus::transport::Fingerprint;

struct JoinTokenRecord {
	std::uint64_t id = 0;
	Fingerprint digest{};      // the secret's SHA-256
	std::int64_t expires = 0;  // Unix milliseconds; 0: never
	bool limited = false;      // `uses` counts the joins left
	std::uint32_t uses = 0;
	bool revoked = false;
	std::int64_t ended = 0;    // when it was revoked or used up
	bool operator==(const JoinTokenRecord&) const = default;
};

// A member of the root group (A10): its incarnation, its node and its role (consensus's
// MemberRole: 0 voter, 1 learner, 2 witness).
struct RootMember {
	std::uint64_t incarnation = 0, node = 0;
	std::uint8_t role = 0;
	bool operator==(const RootMember&) const = default;
};

// A replacement's step (docs/design/ca-replace.md D1): settled with one CA; trusting with two and
// both keys, signing with the older; resigning with two and the newer's key alone.
enum class CaStep : std::uint8_t { settled, trusting, resigning };
const char* name(CaStep s) noexcept;

// A CA of the record: its certificate and key, PEM; the key empty once a replacement dropped it.
struct CaEntry {
	std::string certificate, key;
	bool operator==(const CaEntry&) const = default;
};

struct ClusterRecord {
	std::string name;
	std::vector<CaEntry> cas;          // newest first: one when settled, two mid-replacement (M8: the root's replicas hold them)
	std::uint64_t ca_generation = 0;   // the newest CA's: 1 at founding, one more each replacement; 0 only with no CA
	std::int64_t ca_since = 0;         // Unix ms the step committed at, by its leader's clock: display only
	std::uint64_t next_token = 1;
	std::vector<JoinTokenRecord> tokens;
	std::vector<RootMember> root;  // the root group's membership as its leader last recorded it, by incarnation
	bool operator==(const ClusterRecord&) const = default;
	// Derived from the CAs and keys, so no record states a step its keys contradict.
	CaStep step() const noexcept;
	// The CA that signs now: the older while trusting, else the newest; null with no CA.
	const CaEntry* signer() const noexcept;
	// The certificates, newest first, never a key (the directory's and ca.pem's bundle).
	std::vector<std::string> bundle() const;
};

// Tokens a cluster keeps, a mint past them refused: 1,024 at about 80 bytes each. Dead ones
// (expired, revoked, used up) stay a day, so a joiner holding one hears why, then go at a mint.
inline constexpr std::size_t max_join_tokens = 1024;
inline constexpr std::chrono::hours dead_token_kept{24};
inline constexpr std::chrono::hours default_token_ttl{24};

// Empty bytes are the empty record (a root no founding wrote yet). Throws std::runtime_error,
// naming the field, for bytes that are no version 3 cluster record: past two CAs, a generation
// without a CA (or a CA without one), a lone CA without its key, two CAs with the newer's key
// empty, one CA twice, or an entry that is not one certificate.
std::string encode(const ClusterRecord& r);
ClusterRecord decode_cluster_record(std::string_view bytes);

// Why a token joins no node: `token` (no token has the secret), `expired`, `revoked`, `used`.
enum class TokenVerdict : std::uint8_t { ok, token, expired, revoked, used };
const char* name(TokenVerdict v) noexcept;

// The reason of a join the root refused because the node's name is another node's in the cluster
// (compared without case; a retired node's is free).
inline constexpr std::string_view join_name_taken = "name";
// A join refused for it, as the joiner's start ends (EX_CONFIG).
struct NameTaken : std::runtime_error {
	using std::runtime_error::runtime_error;
};

struct TokenCheck {
	TokenVerdict verdict = TokenVerdict::token;
	std::uint64_t id = 0;  // the token's, unless `token`
};
// Compares `secret` with every token's digest in constant time each; `now` in Unix milliseconds.
TokenCheck check_token(const ClusterRecord& r, std::string_view secret, std::int64_t now);

// Adds a token with a fresh 32-byte secret, returned (the root keeps its digest only): `ttl` none
// never expires, `uses` 0 is unlimited. Drops tokens dead for dead_token_kept first; throws
// std::length_error past max_join_tokens.
struct MintedToken {
	std::uint64_t id = 0;
	std::string secret;
};
MintedToken mint_token(ClusterRecord& r, std::int64_t now, std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses);

// A join spent token `id`: one use fewer when limited. False when no such token.
bool spend_token(ClusterRecord& r, std::uint64_t id, std::int64_t now);
// False when no such token.
bool revoke_token(ClusterRecord& r, std::uint64_t id, std::int64_t now);

} // namespace cluster
