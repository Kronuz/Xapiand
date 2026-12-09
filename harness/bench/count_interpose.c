// Heap allocations by call site and data syncs, counted in a running server (macOS, DYLD_INSERT_LIBRARIES).
//   clang -O2 -dynamiclib -o count_interpose.dylib count_interpose.c
//   COUNT_CTL=DIR DYLD_INSERT_LIBRARIES=.../count_interpose.dylib xapiand ...
// Touching DIR/reset zeroes every counter; touching DIR/dump writes DIR/counts.txt (then removes DIR/dump):
//   image <load address of the main executable>
//   alloc <calls> <bytes> <site> <caller>     per pair of the first two return addresses in the main executable
//   sync <kind> <fd> <start ns> <duration ns> <site>   per fsync, fdatasync, F_FULLFSYNC or F_BARRIERFSYNC
//   writes <calls> <bytes>                    write, pwrite, writev, pwritev
// Allocations are malloc, calloc, realloc and the aligned forms (operator new goes through malloc); mmap is not.
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach_time.h>
#include <malloc/malloc.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

extern int fdatasync(int);  // in libSystem, undeclared in macOS headers

#define INTERPOSE(replacement, replacee)                                                         \
	__attribute__((used)) static struct {                                                        \
		const void* r;                                                                           \
		const void* e;                                                                           \
	} interpose_##replacee __attribute__((section("__DATA,__interpose"))) = {(const void*)&replacement, \
	                                                                         (const void*)&replacee}

#define SITES (1u << 17)
struct site {
	_Atomic uint64_t key;
	uintptr_t a, b;
	_Atomic uint64_t calls, bytes;
};
static struct site sites[SITES];
static _Atomic uint64_t lost_sites;

#define SYNCS (1u << 16)
struct sync_event {
	int kind, fd;
	uint64_t start, duration;
	uintptr_t site;
};
static struct sync_event syncs[SYNCS];
static _Atomic uint32_t n_syncs;
static _Atomic uint64_t write_calls, write_bytes;

static uintptr_t text_lo, text_hi, image_base;
static uint64_t epoch;
static mach_timebase_info_data_t timebase;

static uint64_t now_ns(void) { return (mach_absolute_time() - epoch) * timebase.numer / timebase.denom; }

// The first `n` return addresses inside the main executable, walking the frame-pointer chain.
static int main_frames(uintptr_t* out, int n) {
	int got = 0;
	uintptr_t* fp = (uintptr_t*)__builtin_frame_address(0);
	for (int depth = 0; fp && depth < 24 && got < n; ++depth) {
		uintptr_t ret = fp[1];
		if (ret >= text_lo && ret < text_hi) { out[got++] = ret; }
		uintptr_t* next = (uintptr_t*)fp[0];
		if (next <= fp || (uintptr_t)next - (uintptr_t)fp > (1u << 20)) { break; }
		fp = next;
	}
	return got;
}

static void note_alloc(size_t n) {
	if (!text_hi) { return; }
	uintptr_t f[2] = {0, 0};
	main_frames(f, 2);
	uint64_t key = (f[0] * 0x9E3779B97F4A7C15ull) ^ (f[1] * 0xC2B2AE3D27D4EB4Full) ^ 1;
	for (uint32_t i = 0, h = (uint32_t)(key >> 40) & (SITES - 1); i < 64; ++i, h = (h + 1) & (SITES - 1)) {
		uint64_t cur = atomic_load_explicit(&sites[h].key, memory_order_acquire);
		if (cur == 0) {
			uint64_t zero = 0;
			if (atomic_compare_exchange_strong(&sites[h].key, &zero, key)) {
				sites[h].a = f[0];
				sites[h].b = f[1];
				cur = key;
			} else {
				cur = zero;
			}
		}
		if (cur == key) {
			atomic_fetch_add_explicit(&sites[h].calls, 1, memory_order_relaxed);
			atomic_fetch_add_explicit(&sites[h].bytes, n, memory_order_relaxed);
			return;
		}
	}
	atomic_fetch_add_explicit(&lost_sites, 1, memory_order_relaxed);
}

static void note_sync(int kind, int fd, uint64_t start) {
	uint64_t end = now_ns();
	uint32_t i = atomic_fetch_add_explicit(&n_syncs, 1, memory_order_relaxed);
	if (i >= SYNCS) { return; }
	uintptr_t f[1] = {0};
	main_frames(f, 1);
	syncs[i] = (struct sync_event){kind, fd, start, end - start, f[0]};
}

static void* my_malloc(size_t n) { note_alloc(n); return malloc(n); }
static void* my_calloc(size_t a, size_t b) { note_alloc(a * b); return calloc(a, b); }
static void* my_realloc(void* p, size_t n) { note_alloc(n); return realloc(p, n); }
static int my_posix_memalign(void** out, size_t align, size_t n) { note_alloc(n); return posix_memalign(out, align, n); }
static void* my_aligned_alloc(size_t align, size_t n) { note_alloc(n); return aligned_alloc(align, n); }
static void* my_malloc_zone_malloc(malloc_zone_t* z, size_t n) { note_alloc(n); return malloc_zone_malloc(z, n); }
INTERPOSE(my_malloc, malloc);
INTERPOSE(my_calloc, calloc);
INTERPOSE(my_realloc, realloc);
INTERPOSE(my_posix_memalign, posix_memalign);
INTERPOSE(my_aligned_alloc, aligned_alloc);
INTERPOSE(my_malloc_zone_malloc, malloc_zone_malloc);

static int my_fsync(int fd) { uint64_t t = now_ns(); int r = fsync(fd); note_sync(0, fd, t); return r; }
static int my_fdatasync(int fd) { uint64_t t = now_ns(); int r = fdatasync(fd); note_sync(1, fd, t); return r; }
static int my_fcntl(int fd, int cmd, ...) {
	va_list ap;
	va_start(ap, cmd);
	void* arg = va_arg(ap, void*);
	va_end(ap);
	if (cmd != F_FULLFSYNC && cmd != F_BARRIERFSYNC) { return fcntl(fd, cmd, arg); }
	uint64_t t = now_ns();
	int r = fcntl(fd, cmd, arg);
	note_sync(cmd == F_FULLFSYNC ? 2 : 3, fd, t);
	return r;
}
INTERPOSE(my_fsync, fsync);
INTERPOSE(my_fdatasync, fdatasync);
INTERPOSE(my_fcntl, fcntl);

static void note_write(ssize_t r) {
	if (r > 0) {
		atomic_fetch_add_explicit(&write_calls, 1, memory_order_relaxed);
		atomic_fetch_add_explicit(&write_bytes, (uint64_t)r, memory_order_relaxed);
	}
}
static ssize_t my_write(int fd, const void* b, size_t n) { ssize_t r = write(fd, b, n); note_write(r); return r; }
static ssize_t my_pwrite(int fd, const void* b, size_t n, off_t o) { ssize_t r = pwrite(fd, b, n, o); note_write(r); return r; }
static ssize_t my_writev(int fd, const struct iovec* v, int c) { ssize_t r = writev(fd, v, c); note_write(r); return r; }
static ssize_t my_pwritev(int fd, const struct iovec* v, int c, off_t o) { ssize_t r = pwritev(fd, v, c, o); note_write(r); return r; }
INTERPOSE(my_write, write);
INTERPOSE(my_pwrite, pwrite);
INTERPOSE(my_writev, writev);
INTERPOSE(my_pwritev, pwritev);

static char ctl[1024];

static void reset(void) {
	for (uint32_t i = 0; i < SITES; ++i) {
		atomic_store(&sites[i].calls, 0);
		atomic_store(&sites[i].bytes, 0);
	}
	atomic_store(&n_syncs, 0);
	atomic_store(&write_calls, 0);
	atomic_store(&write_bytes, 0);
	atomic_store(&lost_sites, 0);
	epoch = mach_absolute_time();
}

static void dump(void) {
	char path[1100], line[256];
	snprintf(path, sizeof path, "%s/counts.tmp", ctl);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { return; }
	int n = snprintf(line, sizeof line, "image %#lx\nlost %llu\nwrites %llu %llu\n", (unsigned long)image_base,
	                 (unsigned long long)lost_sites, (unsigned long long)write_calls, (unsigned long long)write_bytes);
	write(fd, line, (size_t)n);
	for (uint32_t i = 0; i < SITES; ++i) {
		uint64_t c = atomic_load(&sites[i].calls);
		if (!c) { continue; }
		n = snprintf(line, sizeof line, "alloc %llu %llu %#lx %#lx\n", (unsigned long long)c,
		             (unsigned long long)atomic_load(&sites[i].bytes), (unsigned long)sites[i].a, (unsigned long)sites[i].b);
		write(fd, line, (size_t)n);
	}
	uint32_t ns = atomic_load(&n_syncs);
	for (uint32_t i = 0; i < ns && i < SYNCS; ++i) {
		n = snprintf(line, sizeof line, "sync %d %d %llu %llu %#lx\n", syncs[i].kind, syncs[i].fd,
		             (unsigned long long)syncs[i].start, (unsigned long long)syncs[i].duration, (unsigned long)syncs[i].site);
		write(fd, line, (size_t)n);
	}
	close(fd);
	char done[1100];
	snprintf(done, sizeof done, "%s/counts.txt", ctl);
	rename(path, done);
}

static void* control(void* unused) {
	(void)unused;
	char r[1100], d[1100];
	snprintf(r, sizeof r, "%s/reset", ctl);
	snprintf(d, sizeof d, "%s/dump", ctl);
	for (;;) {
		struct stat st;
		if (stat(r, &st) == 0) { reset(); unlink(r); }
		if (stat(d, &st) == 0) { dump(); unlink(d); }
		usleep(20000);
	}
	return NULL;
}

__attribute__((constructor)) static void start(void) {
	mach_timebase_info(&timebase);
	epoch = mach_absolute_time();
	const struct mach_header_64* mh = (const struct mach_header_64*)_dyld_get_image_header(0);
	unsigned long size = 0;
	uint8_t* text = getsectiondata(mh, "__TEXT", "__text", &size);
	image_base = (uintptr_t)mh;
	text_lo = (uintptr_t)text;
	text_hi = (uintptr_t)text + size;
	const char* dir = getenv("COUNT_CTL");
	if (!dir) { return; }
	strlcpy(ctl, dir, sizeof ctl);
	pthread_t th;
	pthread_create(&th, NULL, control, NULL);
	pthread_detach(th);
}
