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

// TSan's built-in suppressions for the cluster test binaries (owner's B9 ruling): calls libcrypto
// makes into intercepted functions are not reported. Its lock-free shared state is invisible to TSan
// in an uninstrumented libcrypto; our code, OpenSSL's callbacks into it included, still reports.
// OpenSSL's socket BIO reads the link inside libcrypto, so TSan sees no happens-before through a TLS
// link: a test frees what loop threads use only after joining them.

#if defined(__SANITIZE_THREAD__)
#define XAPIAND_CLUSTER_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define XAPIAND_CLUSTER_TSAN 1
#endif
#endif

#ifdef XAPIAND_CLUSTER_TSAN
extern "C" const char* __tsan_default_suppressions() {
#ifdef __APPLE__
	return "called_from_lib:libcrypto.*.dylib\n";
#else
	return "called_from_lib:libcrypto.so\n";
#endif
}
#endif
