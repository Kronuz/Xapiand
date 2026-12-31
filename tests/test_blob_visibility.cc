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

// A stored blob is readable whenever the index that points at it is (Shard::storage_get_stored, the group's
// readable(); strata's replication-group.md, "Recovery"). A kill -9 after strata committed past the group's last
// bundle (P_H > P_b) leaves documents whose records recovery cuts from the volume (truncated to the bundle's
// lengths) until the replay rewrites them. A lone voter's reopen replays past P_H before it serves, and every blob
// reads back byte-equal. A replica that does not lead, which serves as soon as its open returns, needs a second live
// member: tests/test_blob_visibility_http.py.

#include "test_harness.h"

#include <cstdio>
#include <cstdlib>                       // for ::setenv
#include <filesystem>
#include <stdexcept>
#include <string>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cluster/groups.h"             // for cluster::Groups
#include "completion/posix.h"           // for kronuz::journal::PosixIO
#include "database/data.h"              // for Data, Locator, STORED_BLOB
#include "database/flags.h"
#include "database/pool.h"
#include "database/shard.h"
#include "database/shard_group.h"       // for checkpoint
#include "engine/document.h"
#include "engine/error.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/sync.h"
#include "length.h"                     // for unserialize_string_at
#include "pool_support.h"

struct PoolTestAccess {
	static ShardGroup* group(ShardEndpoint& entry) { return entry.group_.get(); }
};

namespace {

constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
constexpr const char* CT = "application/x-blob";
constexpr int BEFORE = 3;   // documents a bundle covers
constexpr int AFTER = 3;    // documents past it, in strata's durable head only

std::string fresh(const char* name) {
	std::string path = std::string("blob_visibility_") + name + ".db";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(path + ".deleted");
	return path;
}

std::string blob(int n) {
	std::string out(4096 + 97 * n, '\0');
	for (std::size_t i = 0; i < out.size(); ++i) {
		out[i] = static_cast<char>((i * 131 + n * 7 + i / 5) & 0xff);
	}
	return out;
}

void put(Shard& shard, int n) {
	Data data;
	data.update(ct_type_t(CT), -1, 0, 0, blob(n));
	data.flush();
	engine::Document doc;
	const auto key = "K" + std::to_string(n);
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data.serialize());
	engine::sync_wait(shard.replace_document_term(key, std::move(doc)));
}

// The locator of document `did`'s blob: the index entry a read finds.
Locator locator_of(Shard& shard, engine::docid did) {
	auto view = engine::sync_wait(shard.get_view(did));
	if (view == nullptr) {
		throw std::runtime_error("no document " + std::to_string(did));
	}
	const Data data(view->data());
	for (const auto& locator : data) {
		if (locator.ct_type.to_string() == CT) {
			return locator;
		}
	}
	throw std::runtime_error("no stored blob in document " + std::to_string(did));
}

// Phase 1, in a child: BEFORE documents, a checkpoint (its bundle at P_b), AFTER documents, strata committed past the
// bundle (P_H), then kill -9 with no close.
void write_and_kill(const std::string& journal, const std::string& path) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(60);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin_index(pool, path, WRITE);
		Shard shard = use_index(entry, WRITE);
		for (int n = 1; n <= BEFORE; ++n) {
			put(shard, n);
		}
		engine::sync_wait(checkpoint(*shard.group()));
		for (int n = BEFORE + 1; n <= BEFORE + AFTER; ++n) {
			put(shard, n);
		}
		// Strata committed at its applied head and no bundle published: a checkpoint whose publication the kill cut.
		::setenv("XAPIAND_COMMIT_PAST_BUNDLE", "1", 1);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		std::fflush(nullptr);
		::raise(SIGKILL);
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	REQUIRE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
}

// A kill past the bundle at a lone voter: the reopen leads, its ready point replays past P_H, and every blob reads back
// byte-equal.
void test_a_blob_reads_back_once_the_replay_passes_the_index() {
	const auto journal = fresh("journal");
	const auto path = fresh("index");
	write_and_kill(journal, path);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin_index(pool, path, WRITE);
		auto* group = PoolTestAccess::group(entry.entry());
		REQUIRE(group != nullptr);
		CHECK_GT(group->group.durable_head().index, group->group.recovered().position);
		CHECK_TRUE(group->group.readable());
		Shard shard = use_index(entry, DB_OPEN);
		for (int n = 1; n <= BEFORE + AFTER; ++n) {
			const auto stored = engine::sync_wait(shard.storage_get_stored(locator_of(shard, static_cast<engine::docid>(n))));
			CHECK(std::string(unserialize_string_at(STORED_BLOB, stored)) == blob(n));
		}
	}
	fresh("journal");
	fresh("index");
}

}  // namespace

TEST_MAIN(test_a_blob_reads_back_once_the_replay_passes_the_index)
