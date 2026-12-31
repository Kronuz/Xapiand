/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2019 Dubalu LLC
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

#include "config.h"                               // for XAPIAND_LUA, XAPIAND_UUID...

#include <algorithm>                              // for std::min
#include <chrono>                                 // for std::chrono::
#include <clocale>                                // for std::setlocale, LC_CTYPE
#include <csignal>                                // for sigaction, sigemptyset
#include <cstdlib>                                // for std::size_t, std::atoi, std::getenv, std::exit, std::setenv
#include <cstring>                                // for std::strcmp
#include <errno.h>                                // for errno
#include <fcntl.h>                                // for O_RDWR, O_CREAT
#include <grp.h>                                  // for getgrgid, group, getgrnam, gid_t
#include <limits.h>                               // for PATH_MAX
#include <memory>                                 // for std::make_unique
#include <pwd.h>                                  // for passwd, getpwnam, getpwuid
#include <sys/stat.h>                             // for stat, umask
#include <signal.h>                               // for NSIG, sigaction, signal, SIG_IGN, SIGHUP
#include <sys/resource.h>                         // for rlimit
#include <sysexits.h>                             // for EX_NOUSER, EX_OK, EX_USAGE, EX_OSFILE
#include <unistd.h>                               // for unlink, STDERR_FILENO, chdir
#include <vector>                                 // for vector

#if defined(__APPLE__)
#include <mach-o/dyld.h>                          // for _NSGetExecutablePath
#elif defined(__FreeBSD__)
#include <sys/types.h>                            // for sysctl's types
#include <sys/sysctl.h>                           // for sysctl, CTL_KERN, KERN_PROC_PATHNAME
#endif

#ifdef HAVE_SYS_PRCTL_H
#ifdef HAVE_SYS_CAPABILITY_H
#include <sys/capability.h>
#include <sys/prctl.h>
#endif
#endif

#ifdef XAPIAND_LUA
#include <lua.h>                                  // for LUA_VERSION_MAJOR, LUA_VERSION_MINOR
#endif

#include "database/handler.h"                     // for DatabaseHandler
#include "database/pool.h"                        // for DatabasePool::set_control
#include "engine/sync.h"                          // for engine::sync_wait
#include "database/schema.h"                      // for default_spc
#include "endpoint.h"                             // for Endpoint, Endpoint::cwd
#include "error.hh"                               // for error::name, error::description
#include "xapian_data_guard.h"                     // for xapian_guard::find
#include "xapiand_exception.h"                            // for SystemExit
#include "fs.hh"                                  // for mkdirs
#include "hashes.hh"                              // for fnv1ah32
#include "io.hh"                                  // for io::dup2, io::open, io::close, io::write
#include "log.h"                                  // for L_INFO, L_CRIT, L_NOTICE
#include "logger.h"                               // for Logging
#include "manager.h"                              // for XapiandManager
#include "nanosleep.h"                            // for nanosleep
#include "opts.h"                                 // for opts_t
#include "package.h"                              // for Package::
#include "xapiand_strings.hh"                             // for strings::format, strings::center
#include "system.hh"                              // for get_max_files_per_proc, get_open_files_system_wide
#include "traceback.h"                            // for traceback::{backtrace, traceback, collect_callstack_sig_handler}
#include "tls.h"                                  // for tls_setup

#if defined(__linux__) && !defined(__GLIBC__)
#include <pthread.h>                              // for pthread_attr_t, pthread_setattr_default_np
#endif


#define FDS_RESERVED     50             // Is there a better approach?
#define FDS_PER_CLIENT    2             // KQUEUE + IPv4
#define FDS_PER_DATABASE  7             // Writable~=7, Readable~=5


opts_t opts;

static const bool is_tty = isatty(STDERR_FILENO) != 0;


template<typename T, std::size_t N>
static ssize_t write(int fildes, T (&&buf)[N]) {
	return write(fildes, buf, N - 1);
}

static ssize_t write(int fildes, std::string_view str) {
	return write(fildes, str.data(), str.size());
}


template <std::size_t N>
class signals_t {
	static constexpr int signals = N;

	std::array<std::string, signals> tty_messages;
	std::array<std::string, signals> messages;
	std::array<std::string, signals> names;

public:
	signals_t() {
		for (std::size_t signum = 0; signum < signals; ++signum) {
#if defined(__linux__)
				const char* sig_str = strsignal(signum);
#elif defined(__APPLE__) || defined(__FreeBSD__)
				const char* sig_str = sys_signame[signum];
#endif
			switch (signum) {
				case SIGQUIT:
				case SIGILL:
				case SIGTRAP:
				case SIGABRT:
#if defined(__APPLE__) || defined(__FreeBSD__)
				case SIGEMT:
#endif
				case SIGFPE:
				case SIGBUS:
				case SIGSEGV:
				case SIGSYS:
					// create core image
					tty_messages[signum] = strings::format(LIGHT_RED + "Signal received: {}" + CLEAR_COLOR + "\n", sig_str);
					messages[signum] = strings::format("Signal received: {}\n", sig_str);
					names[signum] = sig_str;
					break;
				case SIGHUP:
				case SIGINT:
				case SIGKILL:
				case SIGPIPE:
				case SIGALRM:
				case SIGTERM:
				case SIGXCPU:
				case SIGXFSZ:
				case SIGVTALRM:
				case SIGPROF:
				case SIGUSR1:
				case SIGUSR2:
#if defined(__linux__)
				case SIGSTKFLT:
#endif
					// terminate process
					tty_messages[signum] = strings::format(BROWN + "Signal received: {}" + CLEAR_COLOR + "\n", sig_str);
					messages[signum] = strings::format("Signal received: {}\n", sig_str);
					names[signum] = sig_str;
					break;
				case SIGSTOP:
				case SIGTSTP:
				case SIGTTIN:
				case SIGTTOU:
					// stop process
					tty_messages[signum] = strings::format(SADDLE_BROWN + "Signal received: {}" + CLEAR_COLOR + "\n", sig_str);
					messages[signum] = strings::format("Signal received: {}\n", sig_str);
					names[signum] = sig_str;
					break;
				case SIGURG:
				case SIGCONT:
				case SIGCHLD:
				case SIGIO:
				case SIGWINCH:
#if defined(__APPLE__) || defined(__FreeBSD__)
				case SIGINFO:
#endif
					// discard signal

					tty_messages[signum] = strings::format(STEEL_BLUE + "Signal received: {}" + CLEAR_COLOR + "\n", sig_str);
					messages[signum] = strings::format("Signal received: {}\n", sig_str);
					names[signum] = sig_str;
					break;
				default:
					tty_messages[signum] = strings::format(STEEL_BLUE + "Signal received: {}" + CLEAR_COLOR + "\n", sig_str);
					messages[signum] = strings::format("Signal received: {}\n", sig_str);
					names[signum] = sig_str;
					break;
			}
		}
	}

	void write(int fildes, int signum) {
		if (is_tty) {
			::write(fildes, tty_messages[(signum >= 0 && signum < signals) ? signum : signals - 1]);
		} else {
			::write(fildes, messages[(signum >= 0 && signum < signals) ? signum : signals - 1]);
		}
	}

	const std::string& name(int signum) {
		return names[(signum >= 0 && signum < signals) ? signum : signals - 1];
	}
};

static signals_t<NSIG> signals;


// Xapiand's runtime info-hook bitmask (declared extern in logger_fwd.h). Defined here,
// the TU that toggles it. It was undefined in the tree -- LTO dead-code-eliminated the
// atomic (its only effect is local to this file), which masked the missing definition;
// a non-LTO link surfaces it as an undefined symbol.
std::atomic<uint64_t> logger_info_hook{0};


void toggle_hooks(int /*unused*/) {
	if (logger_info_hook != 0u) {
		logger_info_hook = 0;
		if (is_tty) {
			::write(STDERR_FILENO, STEEL_BLUE + "Info hooks disabled!" + CLEAR_COLOR + "\n");
		} else {
			::write(STDERR_FILENO, "Info hooks disabled!\n");
		}
	} else {
		logger_info_hook = fnv1ah32::hash("");
		if (is_tty) {
			::write(STDERR_FILENO, STEEL_BLUE + "Info hooks enabled!" + CLEAR_COLOR + "\n");
		} else {
			::write(STDERR_FILENO, "Info hooks enabled!\n");
		}
	}
}


void sig_handler(int signum) {
	int old_errno = errno; // save errno because write will clobber it

	signals.write(STDERR_FILENO, signum);

	if (signum == SIGTERM || signum == SIGINT) {
		int null = ::open("/dev/null", O_RDONLY);
		if (null == -1) {
			exit(EX_OSFILE);
		}
		::dup2(null, STDIN_FILENO);
	}

	// #if defined(__APPLE__) || defined(__FreeBSD__)
	// if (signum == SIGINFO) {
	// 	toggle_hooks(signum);
	// }
	// #endif

	auto manager = XapiandManager::manager();
	if (manager && !manager->is_deinited()) {
		manager->signal_sig(signum);
	} else {
		if (signum == SIGTERM || signum == SIGINT) {
			exit(EX_SOFTWARE);
		}
	}

	errno = old_errno;
}


void backtrace_sig_handler(int signum)
{
	// print traceback
	auto tb = traceback::traceback(signals.name(signum).c_str(), nullptr, 0, traceback::backtrace(), 4);
	if (is_tty) {
		::write(STDERR_FILENO, DEBUG_COL);
		::write(STDERR_FILENO, tb);
		::write(STDERR_FILENO, CLEAR_COLOR + "\n");
	} else {
		::write(STDERR_FILENO, tb);
		::write(STDERR_FILENO, "\n");
	}

	// restore default handler, and continue
	signal(signum, SIG_DFL);
    kill(getpid(), signum);
}


void setup_signal_handlers() {
	signal(SIGHUP, SIG_IGN);            // Ignore terminal line hangup
	signal(SIGPIPE, SIG_IGN);           // Ignore write on a pipe with no reader

	struct sigaction sa;

	sigemptyset(&sa.sa_mask);

	sa.sa_flags = SA_RESTART;           // If restarting works we save iterations
	sa.sa_handler = sig_handler;

	sigaction(SIGTERM, &sa, nullptr);   // On software termination signal
	sigaction(SIGINT, &sa, nullptr);    // On interrupt program (Ctrl-C)
#if defined(__APPLE__) || defined(__FreeBSD__)
	sigaction(SIGINFO, &sa, nullptr);   // On status request from keyboard (Ctrl-T)
#endif
	sigaction(SIGUSR1, &sa, nullptr);

#ifdef XAPIAND_TRACEBACKS
	sa.sa_handler = backtrace_sig_handler;
	sigaction(SIGQUIT, &sa, nullptr);
	sigaction(SIGILL, &sa, nullptr);
	sigaction(SIGTRAP, &sa, nullptr);
	sigaction(SIGABRT, &sa, nullptr);
#if defined(__APPLE__) || defined(__FreeBSD__)
	sigaction(SIGEMT, &sa, nullptr);
#endif
	sigaction(SIGFPE, &sa, nullptr);
	sigaction(SIGBUS, &sa, nullptr);
	sigaction(SIGSEGV, &sa, nullptr);
	sigaction(SIGSYS, &sa, nullptr);
#endif

	sa.sa_flags |= SA_SIGINFO;
	sa.sa_sigaction = traceback::collect_callstack_sig_handler;
	sigaction(SIGUSR2, &sa, nullptr);
}


/*
 * From https://github.com/antirez/redis/blob/b46239e58b00774d121de89e0e033b2ed3181eb0/src/server.c#L1496
 *
 * This function will try to raise the max number of open files accordingly to
 * the configured max number of clients. It also reserves a number of file
 * descriptors for extra operations of persistence, listening sockets, log files and so forth.
 *
 * If it will not be possible to set the limit accordingly to the configured
 * max number of clients, the function will do the reverse setting
 * to the value that we can actually handle.
 */
void adjustOpenFilesLimit()
{
	// Try getting the currently available number of files (-10%):
	ssize_t available_files_system_wide = get_max_files_system_wide() - get_open_files_system_wide();
	ssize_t aprox_available_files_system_wide = (available_files_system_wide * 8) / 10;

	// Try calculating minimum and recommended number of files:
	ssize_t new_database_pool_size;
	ssize_t new_max_clients;
	ssize_t files = 1;
	ssize_t recommended_files = 1;

	ssize_t open_files_per_proc = get_open_files_per_proc();

	// The least that holds one database and one client; a smaller pool and fewer clients than configured start with it.
	ssize_t minimum_files = open_files_per_proc + FDS_RESERVED + 3 * FDS_PER_DATABASE + 2 * FDS_PER_CLIENT;

	while (true) {
		ssize_t used_files = open_files_per_proc + FDS_RESERVED;

		used_files += FDS_PER_DATABASE;
		new_database_pool_size = (files - used_files) / FDS_PER_DATABASE;
		if (new_database_pool_size > opts.database_pool_size) {
			new_database_pool_size = opts.database_pool_size;
		}
		used_files += (new_database_pool_size + 1) * FDS_PER_DATABASE;

		used_files += FDS_PER_CLIENT;
		new_max_clients = (files - used_files) / FDS_PER_CLIENT;
		if (new_max_clients > opts.max_clients) {
			new_max_clients = opts.max_clients;
		}
		used_files += (new_max_clients + 1) * FDS_PER_CLIENT;

		if (new_database_pool_size < 1 || new_max_clients < 1) {
			files = used_files;
		} else if (new_database_pool_size < opts.database_pool_size || new_max_clients < opts.max_clients) {
			files = recommended_files = used_files;
		} else {
			break;
		}
	}


	ssize_t max_files_per_proc = get_max_files_per_proc();
	ssize_t available_files = max_files_per_proc - open_files_per_proc;


	// Calculate max_files (from configuration, recommended and available numbers):
	ssize_t max_files = opts.max_files;
	if (max_files != 0) {
		if (max_files > aprox_available_files_system_wide) {
			L_WARNING_ONCE("The requested open files limit of {} {} the system-wide currently available number of files: {}", max_files, max_files > available_files ? "exceeds" : "almost exceeds", available_files);
		}
	} else {
		max_files = recommended_files;
		if (max_files > aprox_available_files_system_wide) {
			L_WARNING_ONCE("The minimum recommended open files limit of {} {} the system-wide currently available number of files: {}", max_files, max_files > available_files ? "exceeds" : "almost exceeds", available_files);
		}
	}


	// Set the the max number of files:
	// Increase if the current limit is not enough for our needs or
	// decrease if the user requests it.
	if (opts.max_files != 0 || available_files < max_files) {
		bool increasing = available_files < max_files;

		const ssize_t step = 16;
		int setrlimit_errno = 0;

		// Try to set the file limit to match 'max_files' or at least to the higher value supported less than max_files.
		ssize_t new_max_files = max_files;
		while (new_max_files != available_files) {
			struct rlimit rl;
			rl.rlim_cur = static_cast<rlim_t>(new_max_files);
			rl.rlim_max = static_cast<rlim_t>(new_max_files);
			if (setrlimit(RLIMIT_NOFILE, &rl) != -1) {
				if (increasing) {
					L_INFO("Increased maximum number of open files to {} (it was originally set to {})", new_max_files, (std::size_t)available_files);
				} else {
					L_INFO("Decresed maximum number of open files to {} (it was originally set to {})", new_max_files, (std::size_t)available_files);
				}
				break;
			}

			// We failed to set file limit to 'new_max_files'. Try with a smaller limit decrementing by a few FDs per iteration.
			setrlimit_errno = errno;
			if (!increasing || new_max_files < step) {
				// Assume that the limit we get initially is still valid if our last try was even lower.
				new_max_files = available_files;
				break;
			}
			new_max_files -= step;
		}

		if (setrlimit_errno != 0) {
			L_ERR("Server can't set maximum open files to {} because of OS error: {} ({}): {}", max_files, error::name(setrlimit_errno), setrlimit_errno, error::description(setrlimit_errno));
		}
		max_files = new_max_files;
	} else {
		max_files = available_files;
	}


	// Calculate database_pool_size and max_clients from current max_files:
	files = max_files;
	ssize_t used_files = FDS_RESERVED;
	used_files += FDS_PER_DATABASE;
	// The pool leaves room for one client: the spare database and two clients' descriptors are counted below.
	new_database_pool_size = (files - used_files - FDS_PER_DATABASE - 2 * FDS_PER_CLIENT) / FDS_PER_DATABASE;
	if (new_database_pool_size > opts.database_pool_size) {
		new_database_pool_size = opts.database_pool_size;
	}
	used_files += (new_database_pool_size + 1) * FDS_PER_DATABASE;
	used_files += FDS_PER_CLIENT;
	new_max_clients = (files - used_files) / FDS_PER_CLIENT;
	if (new_max_clients > opts.max_clients) {
		new_max_clients = opts.max_clients;
	}


	// Refuse a limit that cannot hold one database and one client, before any reduction is reported:
	if (max_files < minimum_files) {
		L_CRIT("Your open files limit of {} is not enough for the server to start. Please increase your system-wide open files limit to at least {}",
			max_files,
			minimum_files);
		L_WARNING_ONCE("If you need to increase your system-wide open files limit use 'ulimit -n'");
		throw SystemExit(EX_OSFILE);
	}


	// Warn about changes to the configured database_pool_size or max_clients:
	if (new_database_pool_size > 0 && new_database_pool_size < opts.database_pool_size) {
		L_WARNING_ONCE("You requested a database_pool_size of {} requiring at least {} max file descriptors", opts.database_pool_size, (opts.database_pool_size + 1) * FDS_PER_DATABASE  + FDS_RESERVED);
		L_WARNING_ONCE("Current maximum open files is {} so database_pool_size has been reduced to {} to compensate for low limit.", max_files, new_database_pool_size);
	}
	if (new_max_clients > 0 && new_max_clients < opts.max_clients) {
		L_WARNING_ONCE("You requested max_clients of {} requiring at least {} max file descriptors", opts.max_clients, (opts.max_clients + 1) * FDS_PER_CLIENT + FDS_RESERVED);
		L_WARNING_ONCE("Current maximum open files is {} so max_clients has been reduced to {} to compensate for low limit.", max_files, new_max_clients);
	}


	// Warn about the recommended size:
	if (max_files < recommended_files) {
		L_WARNING_ONCE("Your current max_files of {} is not enough. Please increase your system-wide open files limit to at least {}",
			max_files,
			recommended_files);
		L_WARNING_ONCE("If you need to increase your system-wide open files limit use 'ulimit -n'");
	}


	// Set new values:
	opts.max_files = max_files;
	opts.database_pool_size = new_database_pool_size;
	// A search holds open at most the batch it reads, which cannot exceed what the pool holds open.
	opts.concurrent_search_indexes = std::min<ssize_t>(opts.concurrent_search_indexes, new_database_pool_size);
	opts.max_clients = new_max_clients;
}


void demote(const char* username, const char* group) {
	// lose root privileges if we have them
	uid_t uid = getuid();

	if (
		uid == 0
		#ifdef HAVE_SETRESUID
		// Get full root privileges. Normally being effectively root is enough,
		// but some security modules restrict actions by processes that are only
		// effectively root. To make sure we don't hit those problems, we try
		// to switch to root fully.
		|| setresuid(0, 0, 0) == 0
		#endif
		|| geteuid() == 0
	) {
		if (username == nullptr || *username == '\0') {
			L_CRIT("Can't run as root without the --uid switch");
			throw SystemExit(EX_USAGE);
		}

		// Get the target user:
		struct passwd *pw;
		if ((pw = getpwnam(username)) == nullptr) {
			uid = std::atoi(username);
			if ((uid == 0u) || (pw = getpwuid(uid)) == nullptr) {
				L_CRIT("Can't find the user {} to switch to", username);
				throw SystemExit(EX_NOUSER);
			}
		}
		uid = pw->pw_uid;
		gid_t gid = pw->pw_gid;
		username = pw->pw_name;

		// Get the target group:
		struct group *gr;
		if ((group != nullptr) && (*group != 0)) {
			if ((gr = getgrnam(group)) == nullptr) {
				gid = std::atoi(group);
				if ((gid == 0u) || (gr = getgrgid(gid)) == nullptr) {
					L_CRIT("Can't find the group {} to switch to", group);
					throw SystemExit(EX_NOUSER);
				}
			}
			gid = gr->gr_gid;
			group = gr->gr_name;
		} else {
			if ((gr = getgrgid(gid)) == nullptr) {
				L_CRIT("Can't find the group id {}", gid);
				throw SystemExit(EX_NOUSER);
			}
			group = gr->gr_name;
		}

		#ifdef HAVE_SYS_PRCTL_H
		#ifdef HAVE_SYS_CAPABILITY_H
		// Create an empty set of capabilities.
		cap_t capabilities = cap_init();

		// Capabilities have three subsets:
		//      INHERITABLE:    Capabilities permitted after an execv()
		//      EFFECTIVE:      Currently effective capabilities
		//      PERMITTED:      Limiting set for the two above.
		// See man 7 capabilities for details, Thread Capability Sets.
		//
		// We need the following capabilities:
		//      CAP_SYS_NICE    For nice(2), setpriority(2),
		//                      sched_setscheduler(2), sched_setparam(2),
		//                      sched_setaffinity(2), etc.
		//      CAP_SETUID      For setuid(), setresuid()
		// in the last two subsets. We do not need to retain any capabilities
		// over an exec().
		cap_value_t root_caps[2] = { CAP_SYS_NICE, CAP_SETUID };
		if (cap_set_flag(capabilities, CAP_PERMITTED, sizeof root_caps / sizeof root_caps[0], root_caps, CAP_SET) ||
			cap_set_flag(capabilities, CAP_EFFECTIVE, sizeof root_caps / sizeof root_caps[0], root_caps, CAP_SET)) {
			L_CRIT("Cannot manipulate capability data structure as root: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}

		// Above, we just manipulated the data structure describing the flags,
		// not the capabilities themselves. So, set those capabilities now.
		if (cap_set_proc(capabilities)) {
			L_CRIT("Cannot set capabilities as root: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}

		// We wish to retain the capabilities across the identity change,
		// so we need to tell the kernel.
		if (prctl(PR_SET_KEEPCAPS, 1L)) {
			L_CRIT("Cannot keep capabilities after dropping privileges: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}
		#endif
		#endif

		// Drop extra privileges (aside from capabilities) by switching
		// to the target group and user:
		if (setgid(gid) < 0 || setuid(uid) < 0) {
			L_CRIT("Failed to assume identity of {}:{}", username, group);
			throw SystemExit(EX_OSERR);
		}

		#ifdef HAVE_SYS_PRCTL_H
		#ifdef HAVE_SYS_CAPABILITY_H
		// We can still switch to a different user due to having the CAP_SETUID
		// capability. Let's clear the capability set, except for the CAP_SYS_NICE
		// in the permitted and effective sets.
		if (cap_clear(capabilities)) {
			L_CRIT("Cannot clear capability data structure: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}

		cap_value_t user_caps[1] = { CAP_SYS_NICE };
		if (cap_set_flag(capabilities, CAP_PERMITTED, sizeof user_caps / sizeof user_caps[0], user_caps, CAP_SET) ||
			cap_set_flag(capabilities, CAP_EFFECTIVE, sizeof user_caps / sizeof user_caps[0], user_caps, CAP_SET)) {
			L_CRIT("Cannot manipulate capability data structure as user: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}

		// Apply modified capabilities.
		if (cap_set_proc(capabilities)) {
			L_CRIT("Cannot set capabilities as user: {} ({}) {}", error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSERR);
		}
		#endif
		#endif

		L_NOTICE("Running as {}:{}", username, group);
	}
}


void detach() {
	pid_t pid = fork();
	if (pid != 0) {
		std::exit(EX_OK); /* parent exits */
	}
	setsid(); /* create a new session */

	/* Every output goes to /dev/null */
	int fd;
	if ((fd = io::open("/dev/null", O_RDWR, 0)) != -1) {
		io::dup2(fd, STDIN_FILENO);
		io::dup2(fd, STDOUT_FILENO);
		io::dup2(fd, STDERR_FILENO);
		if (fd > STDERR_FILENO) { io::close(fd); }
	}
}


void writepid(const char* pidfile) {
	/* Try to write the pid file in a best-effort way. */
	int fd = io::open(pidfile, O_RDWR | O_CREAT, 0644);
	if (fd != -1) {
		auto pid = strings::format("{}\n", (unsigned long)getpid());
		io::write(fd, pid.data(), pid.size());
		io::close(fd);
	}
}


void usedir(std::string_view path, bool force) {
	if (path.empty()) {
		L_CRIT("The data directory must not be empty (-D, --database)");
		throw SystemExit(EX_USAGE);
	}
	auto directory = normalize_path(path);
	if (strings::endswith(directory, "/.xapiand")) {
		directory.resize(directory.size() - 9);
	}
	auto xapiand_directory = directory + "/.xapiand";

	if (auto xapian_file = xapian_guard::find(directory); !xapian_file.empty()) {
		L_CRIT("Data directory holds a Xapian index: {}\n"
			"This data is from a Xapian-based release (1.0.0-alpha.10 or earlier), which this release does not read. "
			"Export it with that release (DUMP, or --dump) and restore it into a new, empty data directory here (RESTORE, or --restore). "
			"See {}", repr(xapian_file), xapian_guard::UPGRADE_DOC);
		throw SystemExit(EX_DATAERR);
	}

	// No release wrote `.xapiand/journal` (one host per shard group, pre shard-group-host): refused before any group opens.
	if (struct stat st; ::stat((xapiand_directory + "/journal").c_str(), &st) == 0) {
		L_CRIT("Data directory holds {}, a journal layout no release wrote and this one does not read. "
			"Export its indexes with the build that wrote it (DUMP, or --dump) and restore them into a new, empty data directory here (RESTORE, or --restore).",
			repr(xapiand_directory + "/journal"));
		throw SystemExit(EX_DATAERR);
	}

	if (force) {
		if (!mkdirs(xapiand_directory)) {
			L_ERR("Cannot create working directory: {}: {} ({}): {}", repr(directory), error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSFILE);
		}
	} else {
		if (!mkdir(directory) || !mkdir(xapiand_directory)) {
			L_ERR("Cannot create working directory: {}: {} ({}): {}", repr(directory), error::name(errno), errno, error::description(errno));
			throw SystemExit(EX_OSFILE);
		}

		DIR *dirp = opendir(xapiand_directory);
		if (dirp) {
			bool empty = true;
			struct dirent *ent;
			while ((ent = readdir(dirp)) != nullptr) {
				const char *s = ent->d_name;
				if (ent->d_type == DT_DIR) {
					continue;
				}
				if (ent->d_type == DT_REG) {
					if (
						std::strcmp(s, "node") == 0
					) {
						empty = true;
						break;
					}
				}
				empty = false;
			}
			closedir(dirp);
			if (!empty) {
				L_CRIT("Working directory must be empty or a valid Xapiand database: {}", directory);
				throw SystemExit(EX_DATAERR);
			}
		}
	}

	if (chdir(directory.c_str()) == -1) {
		L_CRIT("Cannot change current working directory to {}", directory);
		throw SystemExit(EX_OSFILE);
	}

	char buffer[PATH_MAX + 1];
	if (getcwd(buffer, sizeof(buffer)) == nullptr) {
		L_CRIT("Cannot get current working directory");
		throw SystemExit(EX_OSFILE);
	}
	Endpoint::cwd = normalize_path(buffer, true);  // Endpoint::cwd must always end with slash
	L_NOTICE("Changed current working directory to {}", Endpoint::cwd);
}


Endpoints
resolve_index_endpoints(const Endpoint& endpoint) {
	// This function tries to resolve endpoints the "right" way (using XapiandManager)
	// but if it fails, it tries to get all available shard directories directly,
	// otherwise it uses the passed endpoint as single endpoint.
	auto endpoints = engine::sync_wait(XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested));   // the command line's: no request waits on it
	if (endpoints.empty()) {
		auto base_path = endpoint.path + "/";
		DIR *dirp = ::opendir(base_path.c_str());
		if (dirp != nullptr) {
			struct dirent *ent;
			while ((ent = ::readdir(dirp)) != nullptr) {
				const char *n = ent->d_name;
				if (ent->d_type == DT_DIR) {
					if (n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) {
						continue;
					}
					// This is a valid directory
					if (n[0] == '.' && n[1] == '_' && n[2] == '_') {
						endpoints.add(Endpoint(base_path + n));
					}
				}
			}
			::closedir(dirp);
		}

		if (endpoints.empty()) {
			endpoints.add(endpoint);
		}
	}
	return endpoints;
}


void banner() {
	set_thread_name("MAIN");

	std::vector<std::string> values({
#ifdef XAPIAND_LUA
			strings::format("Lua v{}.{}", LUA_VERSION_MAJOR, LUA_VERSION_MINOR),
#endif
	});

	if (Logging::config.log_level >= LOG_NOTICE) {
		constexpr auto outer = rgb(0, 128, 0);
		constexpr auto inner = rgb(144, 238, 144);
		constexpr auto top = rgb(255, 255, 255);
		L(-LOG_NOTICE, NO_COLOR,
			"\n\n" +
			outer + "       _       "                                                       + rgb(255, 255, 255) + "      ___\n" +
			outer + "   _-´´" +      top + "_" + outer  + "``-_   "                         + rgb(255, 255, 255) + " __  /  /          _                 _\n" +
			outer + " .´ " +       top + "_-´ `-_" + outer + " `. "                         + rgb(224, 224, 224) + " \\ \\/  /__ _ _ __ (_) __ _ _ __   __| |\n" +
			outer + " | " +       top + "`-_   _-´" + outer + " | "                         + rgb(192, 192, 192) + "  \\   // _` | '_ \\| |/ _` | '_ \\ / _` |\n" +
			outer + " | " +     inner + "`-_" + top + "`-´" + inner + "_-´" + outer + " | " + rgb(160, 160, 160) + "  /   \\ (_| | |_) | | (_| | | | | (_| |\n" +
			outer + " | " +     inner + "`-_`-´_-´" + outer + " | "                         + rgb(128, 128, 128) + " / /\\__\\__,_| .__/|_|\\__,_|_| |_|\\__,_|\n" +
			outer + "  `-_ " +     inner + "`-´" + outer + " _-´  "                         + rgb(96, 96, 96)    + "/_/" + rgb(144, 238, 144) + "{:^9}" + rgb(96, 96, 96) + "|_|" + rgb(0, 128, 0) + " {}" + "\n" +
			outer + "     ``-´´  " + rgb(0, 128, 0) + "{:>42}" + "\n" +
			                         rgb(0, 96, 0)  + "{:>54}" + "\n\n",
			Package::HASH,
			"v" + Package::VERSION,
			Package::BUGREPORT,
			values.empty() ? "" : "Using " + strings::join(values, ", ", " and "));
	}

	L(-LOG_NOTICE, WHITE, "{} (pid:{})", Package::STRING, getpid());
}


void setup() {
	std::vector<std::string> modes;
	if (opts.strict) {
		modes.emplace_back("strict");
	}
	if (!modes.empty()) {
		L_INFO("Activated " + strings::join(modes, ", ", " and ") + ((modes.size() == 1) ? " mode by default." : " modes by default."));
	}

	adjustOpenFilesLimit();

	usedir(opts.database, opts.force);
}


// Destroys the manager on the main thread when its scope ends, on every path: nothing of it is left to exit(), which
// destroys the main thread's thread-locals before its atexit handlers run. Its join runs while the manager is reachable.
struct ManagerScope {
	ManagerScope() = default;
	ManagerScope(const ManagerScope&) = delete;
	ManagerScope& operator=(const ManagerScope&) = delete;
	~ManagerScope() {
		try {
			if (const auto& manager = XapiandManager::manager()) {
				manager->join();
			}
		} catch (...) {
			L_EXC("The manager's join failed");
		}
		XapiandManager::reset();
	}
};


void server(std::chrono::steady_clock::time_point process_start) {
	if (opts.detach) {
		L_NOTICE("Xapiand is done with all work here. Daemon on process ID [{}] taking over!", getpid());
	}

	nanosleep(100000000);  // sleep for 100 milliseconds

	setup();

	ManagerScope scope;
	auto& manager = XapiandManager::make(process_start);
	manager->run();

	long managers = manager.use_count() - 1;
	if (managers == 0) {
		L(-LOG_NOTICE, NOTICE_COL, "Xapiand is cleanly done with all work!");
	} else {
		L(-LOG_WARNING, WARNING_COL, "Xapiand is uncleanly done with all work ({})!\n{}", managers, manager->__repr__());
	}
}


// The index named on the command line, or a usage error when it is not strictly inside the data directory.
static Endpoint cli_endpoint(std::string_view name) {
	try {
		return Endpoint(name);
	} catch (const ClientError& exc) {
		L_CRIT("{}", exc.get_message());
		throw SystemExit(EX_USAGE);
	}
}


// A command's manager: the command runs no control loop, so the work the pool posts to one (a settings flight, a
// detached chore) runs where the command awaits it, under its sync_wait, instead of waiting on a loop nobody runs.
static void make_command_manager() {
	XapiandManager::make();
	XapiandManager::manager()->database_pool->set_control(nullptr);
}


void dump_documents() {
	int fd = opts.filename.empty() ? STDOUT_FILENO : io::open(opts.filename.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd != -1) {
		ManagerScope scope;
		try {
			setup();
			make_command_manager();
			DatabaseHandler db_handler(cluster::unrequested);   // the command line's dump
			auto endpoint = cli_endpoint(opts.dump_documents);
			auto endpoints = resolve_index_endpoints(endpoint);
			L_INFO("Dumping database: {}", repr(endpoints.to_string()));
			db_handler.reset(endpoints, DB_OPEN);
			auto sha256 = engine::sync_wait(db_handler.dump_documents(fd));
			L(-LOG_NOTICE, NOTICE_COL, "Dump sha256 = {}", sha256);
			XapiandManager::manager()->join();   // a join that fails is the command's failure
		} catch (...) {
			if (fd != STDOUT_FILENO) {
				io::close(fd);
			}
			throw;
		}
		if (fd != STDOUT_FILENO) {
			io::close(fd);
		}
	} else {
		L_CRIT("Cannot open file: {}", opts.filename);
		throw SystemExit(EX_OSFILE);
	}
}


void restore_documents() {
	int fd = (opts.filename.empty() || opts.filename == "-") ? STDIN_FILENO : io::open(opts.filename.c_str(), O_RDONLY);
	if (fd != -1) {
		ManagerScope scope;
		try {
			setup();
			make_command_manager();
			auto endpoint = cli_endpoint(opts.restore_documents);
			std::string sha256;
			try {
				sha256 = engine::sync_wait(DatabaseHandler::restore_documents(endpoint, fd));
			} catch (const ClientError& exc) {   // the file is not a dump
				L_CRIT("{}", exc.get_message());
				throw SystemExit(EX_DATAERR);
			}
			L(-LOG_NOTICE, NOTICE_COL, "Restore sha256 = {}", sha256);
			XapiandManager::manager()->join();   // a join that fails is the command's failure
		} catch (...) {
			if (fd != STDIN_FILENO) {
				io::close(fd);
			}
			throw;
		}
		if (fd != STDIN_FILENO) {
			io::close(fd);
		}
	} else {
		L_CRIT("Cannot open file: {}", opts.filename);
		throw SystemExit(EX_OSFILE);
	}
}


// A manager alive at exit escaped its ManagerScope (an exit() mid-run): the process says so and ends here, with the
// status it holds, without its join or destructor, which would run on the main thread's destroyed thread-locals.
void
cleanup_manager()
{
	if (const auto& manager = XapiandManager::manager()) {
		::write(STDERR_FILENO, "The manager is still alive at exit: ending without its join or destructor\n");
		const int sig = manager->atom_sig.load();
		_Exit(sig < 0 ? -sig : EX_SOFTWARE);
	}
}


// Resolve the data directory (which holds stopwords/ and mime.types) relative to
// the running executable, so an uninstalled build (e.g. build/bin/xapiand) finds
// its data files instead of silently falling back to the compile-time install
// prefix (XAPIAND_DATA_PATH) and no-op'ing stopword filtering and MIME detection.
// An explicit XAPIAND_DATA_PATH in the environment always wins; if nothing is
// found we leave it unset and the loaders keep their compiled-default behavior
// (and warn), so this is strictly additive.
static std::string get_executable_path(const char* argv0) {
	char buffer[PATH_MAX + 1];
#if defined(__APPLE__)
	std::uint32_t size = sizeof(buffer);
	if (_NSGetExecutablePath(buffer, &size) == 0) {
		char resolved[PATH_MAX + 1];
		if (realpath(buffer, resolved) != nullptr) {
			return resolved;
		}
		return buffer;
	}
#elif defined(__linux__)
	ssize_t len = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
	if (len > 0) {
		buffer[len] = '\0';
		return buffer;
	}
#elif defined(__FreeBSD__)
	int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
	std::size_t len = sizeof(buffer) - 1;
	if (::sysctl(mib, 4, buffer, &len, nullptr, 0) == 0 && len > 1) {
		buffer[len] = '\0';
		return buffer;
	}
#endif
	if (argv0 != nullptr && realpath(argv0, buffer) != nullptr) {
		return buffer;
	}
	return argv0 != nullptr ? std::string(argv0) : std::string();
}


static void setup_data_path(const char* argv0) {
	if (::getenv("XAPIAND_DATA_PATH") != nullptr) {
		return;  // explicit override always wins
	}
	auto exe = get_executable_path(argv0);
	auto slash = exe.find_last_of('/');
	if (slash == std::string::npos) {
		return;
	}
	auto exedir = exe.substr(0, slash);
	// Candidate data roots relative to the executable, most-specific first:
	//   <exedir>/../share/xapiand  -- installed layout (bin/ + share/ siblings)
	//   <exedir>/../..             -- uninstalled build tree (build/bin -> repo root)
	//   <exedir>/..                -- fallback
	// A root is accepted when it carries one of the sentinel data files that
	// getStopper()/load_mime_types() read.
	for (const auto* sub : {"/../share/xapiand", "/../..", "/.."}) {
		char resolved[PATH_MAX + 1];
		if (realpath((exedir + sub).c_str(), resolved) == nullptr) {
			continue;
		}
		std::string root(resolved);
		if (::access((root + "/mime.types").c_str(), R_OK) == 0 ||
			::access((root + "/stopwords").c_str(), R_OK) == 0) {
			::setenv("XAPIAND_DATA_PATH", root.c_str(), 1);
			return;
		}
	}
}


int main(int argc, char **argv) {

	int exit_code = EX_OK;

	auto process_start = std::chrono::steady_clock::now();

	// Nothing the process creates is group or other writable, whatever the umask it inherits: the journal refuses
	// a shared-writable directory (docs/mechanisms/state-directories.md). The inherited bits stay.
	::umask(::umask(0) | 022);

#if defined(__linux__) && !defined(__GLIBC__)
	pthread_attr_t a;
	memset(&a, 0, sizeof(pthread_attr_t));
	pthread_attr_setstacksize(&a, 8*1024*1024);  // 8MB as GLIBC
	pthread_attr_setguardsize(&a, 4096);  // one page
	pthread_setattr_default_np(&a);
#endif

	try {

		opts = parseOptions(argc, argv);

		// Point XAPIAND_DATA_PATH at the executable's data dir before anything
		// chdir's or lazily loads stopwords/mime.types (must run pre-detach).
		setup_data_path(argv[0]);

		if (opts.detach) {
			detach();
		}
		if (!opts.pidfile.empty()) {
			writepid(opts.pidfile.c_str());
		}

		atexit(cleanup_manager);

		// Initialize options:
		setup_signal_handlers();
		std::setlocale(LC_CTYPE, "");

		// Logging thread must be created after fork the parent process
		auto& handlers = Logging::handlers;
		if (opts.logfile.compare("syslog") == 0) {
			handlers.push_back(std::make_unique<SysLog>());
		} else if (!opts.logfile.empty()) {
			handlers.push_back(std::make_unique<StreamLogger>(opts.logfile.c_str()));
		}
		if (!opts.detach || handlers.empty()) {
			handlers.push_back(std::make_unique<StderrLogger>());
		}

		Logging::config.log_level += opts.verbosity;

		// Color: --color=<mode>, already normalized in opts (it folds in the
		// deprecated --colors / --no-colors / --no-color). In automatic mode the
		// logger/term-color handle the tty check and NO_COLOR; always + an explicit
		// tier force color and override NO_COLOR. `stacked` emits the full portable
		// stack and lets the terminal resolve it (undocumented power mode).
		if (opts.color == "never" || opts.color == "off") {
			Logging::config.color = LogColorMode::never;
		} else if (opts.color == "always" || opts.color == "on") {
			Logging::config.color = LogColorMode::always;
			Logging::config.color_depth = LogColorDepth::automatic;
		} else if (opts.color == "truecolor" || opts.color == "24bit") {
			Logging::config.color = LogColorMode::always;
			Logging::config.color_depth = LogColorDepth::truecolor;
		} else if (opts.color == "256" || opts.color == "256color") {
			Logging::config.color = LogColorMode::always;
			Logging::config.color_depth = LogColorDepth::ansi256;
		} else if (opts.color == "16" || opts.color == "ansi") {
			Logging::config.color = LogColorMode::always;
			Logging::config.color_depth = LogColorDepth::ansi16;
		} else if (opts.color == "stacked") {
			Logging::config.color = LogColorMode::always;
			Logging::config.color_depth = LogColorDepth::stacked;
		} else {  // "auto"
			Logging::config.color = LogColorMode::automatic;
			Logging::config.color_depth = LogColorDepth::automatic;
		}

		// Timestamp: format + sub-second precision from the existing opts, with
		// Xapiand's long-standing grey gradient. Defaults (no flags) reproduce the
		// compact YYYYMMDDHHMMSS ramp.
		Logging::config.with_timestamp = !opts.log_timeless;
		Logging::config.timestamp = opts.log_iso8601 ? LogTimestamp::iso8601
			: opts.log_epoch ? LogTimestamp::epoch
			: LogTimestamp::datetime;
		Logging::config.precision = opts.log_microseconds ? LogPrecision::microseconds
			: opts.log_milliseconds ? LogPrecision::milliseconds
			: LogPrecision::seconds;
		Logging::config.timestamp_gradient = true;
		Logging::config.with_threads = opts.log_threads;
		Logging::config.with_location = opts.log_location;

		// Wire the extracted logger's pluggable hooks to Xapiand's richer
		// implementations: exception description (incl. engine errors), thread
		// names, and the in-tree traceback() (atos file:line + crash-dumper).
		Logging::hooks.describe_exception = [](std::exception_ptr eptr) -> std::string {
			try {
				std::rethrow_exception(eptr);
			} catch (const engine::Error& exc) {
				return exc.description();
			} catch (const BaseException& exc) {
				auto msg = exc.get_message();
				return (msg != nullptr && *msg != 0) ? std::string(msg) : std::string("Unknown BaseException");
			} catch (const std::exception& exc) {
				return exc.what();
			} catch (...) {
				return "Unknown exception!";
			}
		};
		Logging::hooks.thread_name = [](std::thread::id id) -> std::string {
			return get_thread_name(id);
		};
		Logging::hooks.backtrace = []() -> std::string {
			return traceback::traceback(nullptr, nullptr, 0);
		};

		// HTTPS: the key is read and checked while the process can still read it, before
		// demote() and before any service or discovery starts (transport-security D1.6).
		if (!opts.tls_cert.empty()) {
			try {
				tls_setup(opts.tls_cert, opts.tls_key, opts.tls_max_connections);
			} catch (const std::exception& exc) {
				L_CRIT("Cannot serve HTTPS: {}", exc.what());
				throw SystemExit(EX_CONFIG);
			}
		}

		demote(opts.uid.c_str(), opts.gid.c_str());

		if (opts.strict) {
			default_spc.flags.strict = true;
		}

		banner();

		try {
			if (!opts.dump_documents.empty()) {
				dump_documents();
			} else if (!opts.restore_documents.empty()) {
				restore_documents();
			} else {
				server(process_start);
			}
		} catch (const SystemExit& exc) {
			exit_code = exc.code;
		} catch (const BaseException& exc) {
			L_CRIT("Uncaught exception: {}", *exc.get_context() ? exc.get_context() : "Unkown BaseException!");
			exit_code = EX_SOFTWARE;
		} catch (const engine::Error& exc) {
			L_CRIT("Uncaught exception: {}", exc.description());
			exit_code = EX_SOFTWARE;
		} catch (const std::exception& exc) {
			L_CRIT("Uncaught exception: {}", *exc.what() ? exc.what() : "Unkown std::exception!");
			exit_code = EX_SOFTWARE;
		} catch (...) {
			L_CRIT("Uncaught exception!");
			exit_code = EX_SOFTWARE;
		}

	} catch (const SystemExit& exc) {
		exit_code = exc.code;
	} catch (...) {
		L_CRIT("Uncaught exception!!");
		exit_code = EX_SOFTWARE;
	}

	if (!opts.pidfile.empty()) {
		L_INFO("Removing the pid file.");
		unlink(opts.pidfile.c_str());
	}

	Logging::finish();
	Logging::join();

	return exit_code;
}
