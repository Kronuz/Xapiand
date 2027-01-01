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

// A stored blob's read while an install's activation renames a staged volume over the replica's own (strata
// install.hh `activate`, docs/mechanisms/blob-volume-reads.md): the read answers the record's bytes, or a retryable
// engine::Error (a 503) when the name kept moving (completion's ESTALE), never completion's refusal of the inode the
// rename took the name from (a 500). An absent volume (ENOENT) keeps its logged 500. The group marker's read beside
// write_file's rename answers the marker's bytes.

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unistd.h>

#include "completion/posix.h"           // for kronuz::journal::PosixIO
#include "database/data.h"              // for Locator
#include "database/shard_group.h"       // for read_stored, volume_name, read_file, write_file
#include "engine/error.h"               // for engine::Error, engine::errc
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "http_parser.h"                // for HTTP_STATUS_SERVICE_UNAVAILABLE
#include "logger.h"                     // for Logger, Logging
#include "server/http_utils.h"          // for catch_http_errors

namespace {

constexpr std::size_t RECORD = 4096;
constexpr auto STORED = static_cast<std::uint8_t>(Locator::Type::stored);

std::string record(unsigned seed = 0) {
	std::string out(RECORD, '\0');
	for (std::size_t i = 0; i < out.size(); ++i) {
		out[i] = static_cast<char>((i * 131 + i / 7 + seed) & 0xff);
	}
	return out;
}

void put(kronuz::journal::IO& io, const std::string& name, const std::string& bytes) {
	auto file = io.create_exclusive(name);
	for (std::size_t at = 0; at < bytes.size();) {
		at += file->write_at(at, std::string_view(bytes).substr(at));
	}
}

std::filesystem::path fresh(const char* name) {
	const std::filesystem::path dir = name;
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	return dir;
}

// Counts the HTTP error path's logged exceptions (catch_http_errors' L_EXC, at LOG_CRIT).
std::atomic<int> dispatch_errors{0};

class DispatchErrors : public Logger {
public:
	void log(int priority, std::string_view str, bool, bool) override {
		if (priority == LOG_CRIT && str.find("ERROR: Dispatching HTTP request") != std::string_view::npos) {
			dispatch_errors.fetch_add(1);
		}
	}
};

// The status the request answers for what `read` threw, as the HTTP error path maps it.
int answered(const std::function<void()>& read) {
	return static_cast<int>(catch_http_errors([&] {
		read();
		return 0;
	}).error_code);
}

// The activation's step, repeated: a staged copy (`ia.` and the set's name) holding the replica's bytes replaces
// `app.vol-1` by rename, the old inode losing its only name, while reads by name run beside it.
void test_read_while_activation_replaces_the_volume() {
	const auto dir = fresh("blob_replaced.db");
	kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
	const auto bytes = record();
	const auto live = "app." + volume_name(1);
	const auto staged = "ia." + volume_name(1);
	put(io, live, bytes);

	std::atomic<bool> stop{false};
	std::atomic<std::uint64_t> replaced{0};
	std::thread activation([&] {
		while (!stop.load(std::memory_order_relaxed)) {
			put(io, staged, bytes);
			io.replace(staged, live);
			replaced.fetch_add(1, std::memory_order_relaxed);
		}
	});

	// Reads until 200 replacements ran under them and at least 20000 reads did, or 5 s pass.
	std::uint64_t reads = 0, wrong = 0, retryable = 0;
	std::map<std::string, std::uint64_t> refused;
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while ((reads < 20000 || replaced.load() < 200) && std::chrono::steady_clock::now() < until) {
		++reads;
		try {
			if (read_stored(io, STORED, 1, 0, RECORD) != bytes) {
				++wrong;
			}
		} catch (const engine::Error& exc) {
			if (exc.kind == engine::errc::not_available) {
				++retryable;
			} else {
				++refused[exc.description()];
			}
		} catch (const std::exception& exc) {
			++refused[exc.what()];
		}
	}
	stop.store(true);
	activation.join();

	std::uint64_t refusals = 0;
	for (const auto& [what, n] : refused) {
		std::fprintf(stderr, "  %llu reads refused: %s\n", static_cast<unsigned long long>(n), what.c_str());
		refusals += n;
	}
	std::printf("%llu reads under %llu replacements: %llu refused, %llu retryable, %llu wrong\n",
		static_cast<unsigned long long>(reads), static_cast<unsigned long long>(replaced.load()),
		static_cast<unsigned long long>(refusals), static_cast<unsigned long long>(retryable),
		static_cast<unsigned long long>(wrong));
	CHECK_GE(replaced.load(), 200u);
	CHECK_EQ(refusals, 0u);
	CHECK_EQ(wrong, 0u);
	std::filesystem::remove_all(dir);
}

// completion's seam after each openat: renames a new copy of the record over the opened name, `moves` times.
struct Mover {
	std::string bytes;
	int moves = 0;
	int opens = 0;
};

void move_the_name(int directory, const char* name, void* context) {
	auto& mover = *static_cast<Mover*>(context);
	++mover.opens;
	if (mover.moves == 0) {
		return;
	}
	--mover.moves;
	const int fd = ::openat(directory, "ia.seam", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0 || ::write(fd, mover.bytes.data(), mover.bytes.size()) != static_cast<ssize_t>(mover.bytes.size())) {
		throw std::runtime_error("the seam could not stage its copy");
	}
	::close(fd);
	if (::renameat(directory, "ia.seam", directory, name) != 0) {
		throw std::runtime_error("the seam could not rename its copy");
	}
}

// A name that moves under every open exhausts completion's reopens (17 opens, then ESTALE): the read throws the
// retryable engine::Error and the request answers 503. Moved under the first 16 only, the read answers the bytes.
void test_name_that_kept_moving_answers_503() {
	const auto dir = fresh("blob_moving.db");
	kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
	const auto bytes = record(3);
	put(io, "app." + volume_name(1), bytes);

	Mover mover{bytes, 1000};
	io.replace_opened(&move_the_name, &mover);
	std::optional<engine::errc> kind;
	try {
		read_stored(io, STORED, 1, 0, RECORD);
	} catch (const engine::Error& exc) {
		kind = exc.kind;
	} catch (const std::exception&) {
	}
	CHECK_EQ(mover.opens, 17);
	CHECK_TRUE(kind == engine::errc::not_available);
	mover = Mover{bytes, 1000};
	CHECK_EQ(answered([&] { read_stored(io, STORED, 1, 0, RECORD); }), HTTP_STATUS_SERVICE_UNAVAILABLE);

	mover = Mover{bytes, 16};
	CHECK_TRUE(read_stored(io, STORED, 1, 0, RECORD) == bytes);
	CHECK_EQ(mover.opens, 17);
	io.replace_opened(nullptr);
	std::filesystem::remove_all(dir);
}

// A locator naming a volume the file set does not hold is lost data: the open's ENOENT reaches the request, which
// answers 500 and logs it. A breach completion refuses (a second link to the volume) keeps its answer: a 500.
void test_missing_and_refused_volumes() {
	const auto dir = fresh("blob_refused.db");
	kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
	put(io, "app." + volume_name(1), record());

	std::optional<std::error_code> missing;
	try {
		read_stored(io, STORED, 2, 0, RECORD);
	} catch (const std::system_error& exc) {
		missing = exc.code();
	} catch (const engine::Error&) {
	} catch (const std::exception&) {
	}
	CHECK_TRUE(missing && *missing == std::errc::no_such_file_or_directory);
	Logging::add_handler(std::make_unique<DispatchErrors>());
	const int logged = dispatch_errors.load();
	CHECK_EQ(answered([&] { read_stored(io, STORED, 2, 0, RECORD); }), HTTP_STATUS_INTERNAL_SERVER_ERROR);
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (dispatch_errors.load() == logged && std::chrono::steady_clock::now() < until) {
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK_EQ(dispatch_errors.load(), logged + 1);

	std::filesystem::create_hard_link(dir / ("app." + volume_name(1)), dir / "second-link");
	bool breach = false;
	try {
		read_stored(io, STORED, 1, 0, RECORD);
	} catch (const std::system_error&) {
	} catch (const std::runtime_error&) {
		breach = true;
	}
	CHECK_TRUE(breach);
	CHECK_EQ(answered([&] { read_stored(io, STORED, 1, 0, RECORD); }), HTTP_STATUS_INTERNAL_SERVER_ERROR);
	std::filesystem::remove_all(dir);
}

// The group marker's writer (write_file: `<name>.tmp` renamed over the name) beside its reader (read_file): every
// read answers one whole version, never none and never a refusal.
void test_marker_read_while_write_file_replaces_it() {
	const auto dir = fresh("marker_replaced.db");
	kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
	const auto bytes = record(5);
	write_file(io, GROUP_MARKER, bytes);

	std::atomic<bool> stop{false};
	std::atomic<std::uint64_t> replaced{0};
	std::thread writer([&] {
		while (!stop.load(std::memory_order_relaxed)) {
			write_file(io, GROUP_MARKER, bytes);
			replaced.fetch_add(1, std::memory_order_relaxed);
		}
	});

	std::uint64_t reads = 0, wrong = 0, none = 0, refusals = 0;
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while ((reads < 20000 || replaced.load() < 200) && std::chrono::steady_clock::now() < until) {
		++reads;
		try {
			const auto got = read_file(io, GROUP_MARKER, RECORD + 1);
			if (!got) {
				++none;
			} else if (*got != bytes) {
				++wrong;
			}
		} catch (const std::exception& exc) {
			if (refusals++ == 0) {
				std::fprintf(stderr, "  marker read refused: %s\n", exc.what());
			}
		}
	}
	stop.store(true);
	writer.join();
	std::printf("%llu marker reads under %llu rewrites: %llu refused, %llu none, %llu wrong\n",
		static_cast<unsigned long long>(reads), static_cast<unsigned long long>(replaced.load()),
		static_cast<unsigned long long>(refusals), static_cast<unsigned long long>(none),
		static_cast<unsigned long long>(wrong));
	CHECK_GE(replaced.load(), 50u);
	CHECK_EQ(refusals, 0u);
	CHECK_EQ(none, 0u);
	CHECK_EQ(wrong, 0u);
	std::filesystem::remove_all(dir);
}

}  // namespace

TEST_MAIN(test_read_while_activation_replaces_the_volume, test_name_that_kept_moving_answers_503,
	test_missing_and_refused_volumes, test_marker_read_while_write_file_replaces_it)
