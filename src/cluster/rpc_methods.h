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

/*
 * The shard RPC's envelopes (docs/mechanisms/shard-rpc.md, Messages): one MessagePack map per
 * message with short keys, decoded strictly. decode() throws Malformed, which a server answers
 * bad_request. Pre-release bytes (D87): format-freeze reviews them.
 */

#pragma once

#include <cstddef>      // for std::size_t
#include <cstdint>      // for std::uint8_t, std::uint16_t, std::uint64_t
#include <map>          // for std::map
#include <optional>     // for std::optional
#include <stdexcept>    // for std::runtime_error
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <utility>      // for std::pair
#include <vector>       // for std::vector

#include "cluster/rpc.h"  // for ServerCall, Status
#include "cluster/tokens.h"  // for RootMember
#include "msgpack.h"      // for MsgPack

namespace cluster::rpc {

class Malformed : public std::runtime_error {
  public:
	using std::runtime_error::runtime_error;
};

// forward_write and get: a request relayed to the node that serves it (D8), its body the payload.
struct Relayed {
	std::string verb, path, query, content_type, accept;
	std::uint64_t group = 0, incarnation = 0;  // the group the sender believes serves it; 0: by path
	std::uint8_t hops = 0;                     // relays so far; a node relays at most twice (D8)
	std::uint64_t streamed = 0;                // the body's length when it streams; 0: buffered
	std::string encode() const;
	static Relayed decode(std::string_view bytes);
	bool operator==(const Relayed&) const = default;
};
// Its answer, the response body the payload.
struct Answer {
	std::uint16_t status = 200;
	std::string content_type;
	std::vector<std::pair<std::string, std::string>> headers;
	std::string encode() const;
	static Answer decode(std::string_view bytes);
	bool operator==(const Answer&) const = default;
};

// stats: a search's statistics round (D10), per group, as prospect's supplied_statistics.
struct TermStats {
	std::uint64_t df = 0, cf = 0;
	bool operator==(const TermStats&) const = default;
};
struct StatsRequest {
	std::vector<std::uint64_t> groups;
	std::vector<std::pair<std::string, std::string>> terms;  // field, term
	std::string encode() const;
	static StatsRequest decode(std::string_view bytes);
	bool operator==(const StatsRequest&) const = default;
};
struct GroupStats {
	std::uint64_t group = 0, doc_count = 0, total_length = 0;
	std::map<std::string, std::map<std::string, TermStats>> terms;  // by field, then term
	bool operator==(const GroupStats&) const = default;
};
struct StatsAnswer {
	std::vector<GroupStats> groups;
	std::string encode() const;
	static StatsAnswer decode(std::string_view bytes);
	bool operator==(const StatsAnswer&) const = default;
};

// search_partial and count: a node's groups under one query. `query` and `params` are the
// request's DSL and options, `stats` the merged statistics (the stats answer's shape, one per
// index); the answer's `partial` is the engine's serialized partial result.
struct SearchRequest {
	std::vector<std::uint64_t> groups;
	MsgPack query, params, stats;
	std::string encode() const;
	static SearchRequest decode(std::string_view bytes);
};
struct SearchAnswer {
	std::string partial;
	std::uint64_t matches = 0;
	std::vector<std::uint64_t> failed;  // groups this node could not serve
	std::string encode() const;
	static SearchAnswer decode(std::string_view bytes);
	bool operator==(const SearchAnswer&) const = default;
};
struct CountAnswer {
	std::uint64_t count = 0;
	std::vector<std::uint64_t> failed;
	std::string encode() const;
	static CountAnswer decode(std::string_view bytes);
	bool operator==(const CountAnswer&) const = default;
};

// info: what a node holds of some groups (`:info`, health).
struct InfoRequest {
	std::vector<std::uint64_t> groups;
	std::string encode() const;
	static InfoRequest decode(std::string_view bytes);
	bool operator==(const InfoRequest&) const = default;
};
struct InfoAnswer {
	MsgPack info;  // by group id, as decimal strings
	std::string encode() const;
	static InfoAnswer decode(std::string_view bytes);
};

// keepalive: a node to the root leader every 500 ms (D6).
struct Keepalive {
	std::string name, http, peer;  // host:port each
	std::uint64_t boot = 0;        // random per process start: a restart is a new boot
	std::uint64_t groups = 0;      // groups this node holds
	bool admitting = false;        // M7: the boot presents `number`, not yet admitted (or refreshing)
	std::uint64_t number = 0;
	std::uint64_t root_known = 0;  // the root epoch this node's placement cache is at (schema-record.md, path invalidation)
	// docs/design/ca-replace.md D4, each once every loop loaded it: the CA generation of the bundle
	// this node trusts (0 before its first applied directory) and of the CA that signed its leaf.
	std::uint64_t trusts = 0, signed_by = 0;
	std::string encode() const;
	static Keepalive decode(std::string_view bytes);
	bool operator==(const Keepalive&) const = default;
};
// What a placement cache at one root epoch forgets on reaching another (docs/design/shard-group-host/schema-record.md,
// "Path invalidation"): the namespace paths the root's commands changed in between, or every record, and why: the
// epoch it is at is behind what the root leader's ring holds (`floor`, a new leader's empty ring too), more than
// RootChanges::PATHS paths changed (`paths`), the new epoch is lower (`back`: a new leader that applied less), or
// this node stopped leading the root (`lead`).
struct RootChange {
	enum class Whole : std::uint8_t { no = 0, floor, paths, back, lead };
	static constexpr std::size_t reasons = 5;
	static constexpr const char* names[reasons] = {"no", "floor", "paths", "back", "lead"};  // the metric's labels
	Whole whole = Whole::floor;
	std::vector<std::string> paths;  // with `no`
	bool operator==(const RootChange&) const = default;
};
struct KeepaliveAnswer {
	std::uint64_t leader = 0;  // the root leader the answering node knows, 0 when none
	std::uint64_t epoch = 0;   // the directory's version the answer reflects
	std::uint64_t root_epoch = 0;  // the root's applied index the answering node last heard: a placement cache's epoch
	// M7, from the root leader: what the boot's admission step got (`number`: the offer or the
	// record), or `duplicate`: another boot of this node is the admitted one and was heard.
	enum class Admission : std::uint8_t { none = 0, offer, admitted, stale, duplicate };
	Admission admission = Admission::none;
	std::uint64_t number = 0;
	// From the root leader: what changed in (the keepalive's root_known, root_epoch]; absent on the wire, a whole drop.
	RootChange change;
	std::string encode() const;
	static KeepaliveAnswer decode(std::string_view bytes);
	bool operator==(const KeepaliveAnswer&) const = default;
};

// directory: the node directory as the answering node applied it (M5), fetched when a keepalive
// answer names a newer version.
struct DirectoryRequest {
	std::uint64_t known = 0;  // the version the caller applied
	std::string encode() const;
	static DirectoryRequest decode(std::string_view bytes);
	bool operator==(const DirectoryRequest&) const = default;
};
using cluster::RootMember;
using cluster::CaStep;

// The cluster record's CAs as the directory carries them (docs/design/ca-replace.md D3): the
// certificates, newest first, never a key; the step crosses explicitly, since the keys it derives
// from stay at the root. None, at generation 0, before founding wrote the record.
struct DirectoryCa {
	std::vector<std::string> cas;  // PEM, one certificate each
	std::uint64_t generation = 0;
	CaStep step = CaStep::settled;
	bool operator==(const DirectoryCa&) const = default;
};

struct DirectoryAnswer {
	struct Member {
		std::uint64_t node = 0;
		std::string peer;  // host:port of its cluster port
		std::string pin;   // its certificate's SHA-256, 32 bytes (M5)
		std::uint64_t boot = 0;  // its admitted boot (M7), 0 for none
		std::string name;        // its keepalive's name, as its record holds it (`GET /`'s `nodes`)
		bool operator==(const Member&) const = default;
	};
	std::uint64_t version = 0;
	std::vector<Member> members;  // by node, each once, never node 0
	std::vector<RootMember> root;  // by incarnation, each once
	std::vector<std::uint64_t> retired;  // retired nodes, ascending: every member refuses them (M5)
	DirectoryCa ca;
	std::string encode() const;
	static DirectoryAnswer decode(std::string_view bytes);
	bool operator==(const DirectoryAnswer&) const = default;
};

// placement: the root's index records asked of the root leader by a node that does not lead it
// (docs/mechanisms/shard-groups.md, "The shard map from any node"). A node that does not lead
// answers not_leader naming the leader it knows.
struct PlacementRequest {
	enum class Op : std::uint8_t { record = 0, paths = 1, create = 2, attributes = 4, tombstones = 5 };
	Op op = Op::record;
	std::string path;              // record, create and attributes: the index; paths: the prefix (live indexes)
	std::uint64_t shards = 0;      // create's
	std::uint32_t rf = 0;          // create's
	std::uint64_t limit = 0;       // paths': at most this many, 0 for all
	// attributes': the record's stamp the caller read (version, first shard's group) and the new attributes; the
	// root replaces them only at that stamp (strata::placement::replace_attributes).
	std::uint64_t version = 0;
	std::uint64_t group = 0;
	std::string attributes;
	std::uint64_t node = 0;        // tombstones': the paths whose tombstone names this holder
	std::string encode() const;
	static PlacementRequest decode(std::string_view bytes);
	bool operator==(const PlacementRequest&) const = default;
};
struct PlacementAnswer {
	std::uint64_t root_epoch = 0;       // the leader's root epoch when it answered
	std::optional<std::string> record;  // record and create: strata::placement's namespace record bytes
	std::vector<std::string> paths;     // paths': sorted as strings
	bool done = false;                  // drop's: no record is left at the path
	std::uint64_t root_index = 0;       // record's: the root index the record was read at, present or absent
	std::uint64_t version = 0;          // the record's version, with `record`
	bool conflict = false;              // attributes': refused at the caller's stamp; `record` is the current one
	std::string encode() const;
	static PlacementAnswer decode(std::string_view bytes);
	bool operator==(const PlacementAnswer&) const = default;
};

// departure (M6, docs/mechanisms/cluster-membership.md "Leaving and removal"): the caller's state,
// leave and retire, or another node's removal, answered by the root leader; a node that does not
// lead answers not_leader naming the leader it knows.
struct DepartureRequest {
	enum class Op : std::uint8_t { state = 0, leave, retire, remove };
	Op op = Op::state;
	std::uint64_t node = 0;  // remove's; the others act on the caller its certificate names
	bool force = false;      // remove's: a node not down too
	std::string encode() const;
	static DepartureRequest decode(std::string_view bytes);
	bool operator==(const DepartureRequest&) const = default;
};
struct DepartureAnswer {
	enum class State : std::uint8_t { active = 0, leaving, drained, retired, refused };
	State state = State::refused;
	std::uint64_t groups = 0;  // leaving: the groups the node still holds
	std::string reason;        // refused: why, naming the root or the indexes
	std::string encode() const;
	static DepartureAnswer decode(std::string_view bytes);
	bool operator==(const DepartureAnswer&) const = default;
};
const char* name(DepartureAnswer::State s) noexcept;

// cold (M7, docs/mechanisms/cluster-membership.md "Root replicas"): a root voter's saved admission
// number, sent to each root peer while its replica knows no leader; the peer answers by
// cold_check against its own copy of the caller's record, or `wait` while it knows a leader.
struct ColdRequest {
	std::uint64_t boot = 0;    // the caller's boot, whose frames an `accepted` lets through
	std::uint64_t number = 0;  // the admission number its directory saved
	std::string encode() const;
	static ColdRequest decode(std::string_view bytes);
	bool operator==(const ColdRequest&) const = default;
};
struct ColdReply {
	enum class Answer : std::uint8_t { accepted = 0, stale, wait };
	Answer answer = Answer::wait;
	std::string encode() const;
	static ColdReply decode(std::string_view bytes);
	bool operator==(const ColdReply&) const = default;
};

// found, replica_join, leave and members (D5, docs/design/shard-group-host/join-leave.md, "The calls"): a shard
// group's replica founded, joined or left on the node called, and a group's committed membership asked of its
// leader, which answers not_leader naming the leader it knows. Each call is idempotent.
struct ShardMembership {
	std::uint64_t index = 0;                                       // the committed membership's log index
	std::vector<std::pair<std::uint64_t, std::uint64_t>> members;  // (member incarnation, node), each once
	std::uint64_t next_incarnation = 0;                            // the next member incarnation it gives
	bool operator==(const ShardMembership&) const = default;
};
struct FoundRequest {
	std::string path;              // the index, relative to the data directory
	std::uint64_t group = 0, incarnation = 0;  // the shard's group and incarnation, as the record names them
	std::uint64_t root_index = 0;  // the root index the caller read the record at
	std::string encode() const;
	static FoundRequest decode(std::string_view bytes);
	bool operator==(const FoundRequest&) const = default;
};
struct ReplicaJoinRequest {
	std::string path;
	std::uint64_t group = 0, incarnation = 0;
	std::uint64_t member = 0;      // the joiner's member incarnation: the membership's next_incarnation
	ShardMembership membership;    // the committed membership the caller read
	std::string encode() const;
	static ReplicaJoinRequest decode(std::string_view bytes);
	bool operator==(const ReplicaJoinRequest&) const = default;
};
struct LeaveRequest {
	std::uint64_t group = 0, member = 0;
	std::uint64_t index = 0;       // the committed membership's index that removed it
	std::string encode() const;
	static LeaveRequest decode(std::string_view bytes);
	bool operator==(const LeaveRequest&) const = default;
};
struct MembersRequest {
	std::uint64_t group = 0;
	std::string encode() const;
	static MembersRequest decode(std::string_view bytes);
	bool operator==(const MembersRequest&) const = default;
};
struct MembersAnswer {
	ShardMembership membership;
	std::string encode() const;
	static MembersAnswer decode(std::string_view bytes);
	bool operator==(const MembersAnswer&) const = default;
};
// found's, replica_join's and leave's answer: `ok` (founded or joined), `done` (left, or nothing to leave), or a
// refusal: `path` (another group's live marker there), `held` (a row for the group with no marker), `record` (the
// root's record does not name this node a voter at or past the index), `unknown` (no root answer), `member` (this
// node holds the group as another member the membership does not attest gone).
struct ReplicaAnswer {
	enum class Outcome : std::uint8_t { ok = 0, done, path, held, record, unknown, member };
	Outcome outcome = Outcome::unknown;
	std::string encode() const;
	static ReplicaAnswer decode(std::string_view bytes);
	bool operator==(const ReplicaAnswer&) const = default;
};
const char* name(ReplicaAnswer::Outcome o) noexcept;

// A served call's envelope as T, or nullopt once the call is answered bad_request.
template <class T> std::optional<T> request(ServerCall& call) {
	try {
		return T::decode(call.envelope());
	} catch (const Malformed& e) {
		call.fail(Status::bad_request, e.what());
		return std::nullopt;
	}
}

} // namespace cluster::rpc
