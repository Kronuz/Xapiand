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

#pragma once

// Exploration probe (explore/xapiand/root-write-retry): one line per root write step, appended to the file
// XAPIAND_ROOT_WRITE_TRACE names; nothing when it is unset.

#include <chrono>   // for std::chrono::system_clock
#include <cstdio>   // for std::FILE, std::fopen, std::fputs
#include <cstdlib>  // for std::getenv
#include <sstream>  // for std::ostringstream
#include <unistd.h> // for getpid

namespace cluster::trace {

inline std::FILE*
root_write_file()
{
	static std::FILE* file = [] {
		const char* path = std::getenv("XAPIAND_ROOT_WRITE_TRACE");
		return path != nullptr && *path != '\0' ? std::fopen(path, "a") : nullptr;
	}();
	return file;
}

template <class... Args>
void
root_write(const Args&... args)
{
	auto* file = root_write_file();
	if (file == nullptr) {
		return;
	}
	const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	std::ostringstream out;
	out << ms << " pid=" << ::getpid() << ' ';
	(out << ... << args);
	out << '\n';
	const auto line = out.str();
	std::fwrite(line.data(), 1, line.size(), file);   // one write per line: the file is opened for appending
	std::fflush(file);
}

}  // namespace cluster::trace
