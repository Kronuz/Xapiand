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

#include <exception>  // for std::exception_ptr
#include <future>     // for std::promise
#include <optional>   // for std::optional
#include <type_traits>  // for std::is_void_v
#include <utility>    // for std::move

#include "task.hh"  // for task::task, task::scheduler_ref, task::spawn

namespace cluster {

// Runs `work` on `on` and blocks the calling thread, which must not be `on`'s, until it ends, rethrowing its error.
template <class T> T blocking(task::scheduler_ref on, task::task<T> work) {
	std::promise<T> p;
	auto f = p.get_future();
	if constexpr (std::is_void_v<T>) {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e) { e ? p.set_exception(e) : p.set_value(); });
	} else {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e, std::optional<T> v) {
			e ? p.set_exception(e) : p.set_value(std::move(*v));
		});
	}
	return f.get();
}

}  // namespace cluster
