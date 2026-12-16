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

#include "cluster/tokens.h"

#include <algorithm>  // for std::copy
#include <stdexcept>  // for std::runtime_error, std::length_error
#include <vector>     // for std::erase_if

#include <consensus/transport/admission_join.h>  // for join_secret_digest, join_secret_matches
#include <openssl/rand.h>                         // for RAND_bytes

namespace cluster {

namespace {

namespace ct = kronuz::consensus::transport;

constexpr char record_version = 2;

void put64(std::string& out, std::uint64_t v) {
	for (int i = 0; i != 8; ++i)
		out += char(v >> (8 * i));
}
void put_bytes(std::string& out, std::string_view b) {
	put64(out, b.size());
	out += b;
}

struct Reader {
	std::string_view bytes;
	std::string_view take(std::size_t n) {
		if (bytes.size() < n)
			throw std::runtime_error("cluster record: short");
		auto r = bytes.substr(0, n);
		bytes.remove_prefix(n);
		return r;
	}
	std::uint64_t u64() {
		const auto b = take(8);
		std::uint64_t v = 0;
		for (int i = 0; i != 8; ++i)
			v |= std::uint64_t(static_cast<unsigned char>(b[i])) << (8 * i);
		return v;
	}
	std::string string() { return std::string(take(u64())); }
};

bool dead(const JoinTokenRecord& t, std::int64_t now) {
	return (t.ended && t.ended <= now) || (t.expires && t.expires <= now);
}

} // namespace

std::string encode(const ClusterRecord& r) {
	std::string out(1, record_version);
	put_bytes(out, r.name);
	put_bytes(out, r.ca);
	put_bytes(out, r.ca_key);
	put64(out, r.next_token);
	put64(out, r.tokens.size());
	for (const auto& t : r.tokens) {
		put64(out, t.id);
		out.append(reinterpret_cast<const char*>(t.digest.data()), t.digest.size());
		put64(out, std::uint64_t(t.expires));
		out += char(t.limited);
		put64(out, t.uses);
		out += char(t.revoked);
		put64(out, std::uint64_t(t.ended));
	}
	put64(out, r.root.size());
	for (const auto& m : r.root) {
		put64(out, m.incarnation);
		put64(out, m.node);
		out += char(m.role);
	}
	return out;
}

ClusterRecord decode_cluster_record(std::string_view bytes) {
	ClusterRecord r;
	if (bytes.empty())
		return r;
	Reader in{bytes};
	if (in.take(1)[0] != record_version)
		throw std::runtime_error("cluster record: version");
	r.name = in.string();
	r.ca = in.string();
	r.ca_key = in.string();
	r.next_token = in.u64();
	const auto n = in.u64();
	if (n > max_join_tokens + in.bytes.size())
		throw std::runtime_error("cluster record: token count");
	for (std::uint64_t i = 0; i != n; ++i) {
		JoinTokenRecord t;
		t.id = in.u64();
		const auto d = in.take(t.digest.size());
		std::copy(d.begin(), d.end(), t.digest.begin());
		t.expires = std::int64_t(in.u64());
		t.limited = in.take(1)[0] != 0;
		t.uses = std::uint32_t(in.u64());
		t.revoked = in.take(1)[0] != 0;
		t.ended = std::int64_t(in.u64());
		r.tokens.push_back(t);
	}
	const auto members = in.u64();
	if (members > in.bytes.size() / 17)
		throw std::runtime_error("cluster record: root member count");
	for (std::uint64_t i = 0; i != members; ++i) {
		RootMember m;
		m.incarnation = in.u64();
		m.node = in.u64();
		m.role = std::uint8_t(in.take(1)[0]);
		r.root.push_back(m);
	}
	if (!in.bytes.empty())
		throw std::runtime_error("cluster record: bytes past its end");
	return r;
}

const char* name(TokenVerdict v) noexcept {
	switch (v) {
		case TokenVerdict::ok: return "ok";
		case TokenVerdict::token: return "token";
		case TokenVerdict::expired: return "expired";
		case TokenVerdict::revoked: return "revoked";
		case TokenVerdict::used: return "used";
	}
	return "?";
}

TokenCheck check_token(const ClusterRecord& r, std::string_view secret, std::int64_t now) {
	TokenCheck found;
	for (const auto& t : r.tokens) {
		// Every digest is compared, so the time taken does not tell which token matched.
		if (!ct::join_secret_matches(t.digest, secret) || found.id)
			continue;
		found.id = t.id;
		found.verdict = t.revoked ? TokenVerdict::revoked
					  : t.expires && t.expires <= now ? TokenVerdict::expired
					  : t.limited && t.uses == 0 ? TokenVerdict::used
													 : TokenVerdict::ok;
	}
	return found;
}

MintedToken mint_token(ClusterRecord& r, std::int64_t now, std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses) {
	const auto kept = std::chrono::duration_cast<std::chrono::milliseconds>(dead_token_kept).count();
	std::erase_if(r.tokens, [&](const JoinTokenRecord& t) { return dead(t, now - kept); });
	if (r.tokens.size() >= max_join_tokens)
		throw std::length_error("cluster: " + std::to_string(max_join_tokens) + " live join tokens; revoke one first");
	MintedToken m{r.next_token++, std::string(ct::join_secret_bytes, '\0')};
	if (RAND_bytes(reinterpret_cast<unsigned char*>(m.secret.data()), int(m.secret.size())) != 1)
		throw std::runtime_error("cluster: a token's secret");
	r.tokens.push_back({m.id, ct::join_secret_digest(m.secret), ttl ? now + ttl->count() : 0, uses != 0, uses, false, 0});
	return m;
}

bool spend_token(ClusterRecord& r, std::uint64_t id, std::int64_t now) {
	for (auto& t : r.tokens)
		if (t.id == id) {
			if (t.limited && t.uses && !--t.uses)
				t.ended = now;
			return true;
		}
	return false;
}

bool revoke_token(ClusterRecord& r, std::uint64_t id, std::int64_t now) {
	for (auto& t : r.tokens)
		if (t.id == id) {
			if (!t.revoked)
				t.ended = now;
			t.revoked = true;
			return true;
		}
	return false;
}

} // namespace cluster
