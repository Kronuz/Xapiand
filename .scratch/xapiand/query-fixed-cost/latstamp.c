/*
 * latstamp (query-fixed-cost): latclient with each timed request's start, CLOCK_MONOTONIC ns, after its bytes.
 * latclient: replays a request plan over one keep-alive HTTP/1.1 connection at concurrency 1 and times each request
 * with clock_gettime(CLOCK_MONOTONIC), from the first byte written to the last body byte read (D224; README.md).
 *
 * Usage: latclient -p PORT -i PLAN -o TIMES [-a HOST] [-w WARM_SECS] [-b BODIES] [-c] [-H HEADER]...
 *
 * PLAN holds records "KIND METHOD PATH CONTENT_TYPE BODY_LEN\n" followed by BODY_LEN bytes and "\n". KIND is W (warm-up,
 * untimed; the W records repeat until WARM_SECS have passed, at least once), T (timed) or P (a pause: METHOD is its
 * label; "P LABEL" goes to stdout and one line is read from stdin before the next record). TIMES gets one line per T
 * record, in order: "status ns bytes", with -c the client thread's CPU ns over the request, and the value of each -H
 * header ("-" when absent). BODIES gets each T record's
 * response as "status len\n" followed by its body and "\n". A request is formatted as Python's http.client sends it.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_HEADERS 8

struct rec {
	char kind;
	char *method, *path, *ctype;
	char *wire; /* the request as sent */
	size_t wire_len;
};

struct resp {
	int status;
	size_t body_len;
	char *hdr[MAX_HEADERS];
};

static const char *host = "127.0.0.1";
static int port;
static int sock = -1;
static const char *want[MAX_HEADERS];
static int nwant;
static char *buf; /* response bytes, grown as needed */
static size_t cap;

static void die(const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	fputs("latclient: ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
	exit(2);
}

static void *xmalloc(size_t n) {
	void *p = malloc(n ? n : 1);
	if (!p) die("out of memory");
	return p;
}

static int64_t now_ns(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int64_t cpu_ns(void) {
	struct timespec ts;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static void disconnect(void) {
	if (sock >= 0) close(sock);
	sock = -1;
}

static int connect_once(void) {
	char ports[16];
	struct addrinfo hints = {0}, *res, *ai;
	snprintf(ports, sizeof ports, "%d", port);
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, ports, &hints, &res) != 0) return -1;
	for (ai = res; ai; ai = ai->ai_next) {
		int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
		if (fd < 0) continue;
		if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
			int one = 1;
			setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
			sock = fd;
			break;
		}
		close(fd);
	}
	freeaddrinfo(res);
	return sock >= 0 ? 0 : -1;
}

static int write_all(const char *p, size_t n) {
	while (n) {
		ssize_t w = write(sock, p, n);
		if (w < 0 && errno == EINTR) continue;
		if (w <= 0) return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

/* Reads more bytes into buf[*len...]; 0 on progress, -1 on EOF or error. */
static int fill(size_t *len) {
	if (*len == cap) {
		cap = cap ? cap * 2 : 1 << 16;
		buf = realloc(buf, cap);
		if (!buf) die("out of memory");
	}
	for (;;) {
		ssize_t r = read(sock, buf + *len, cap - *len);
		if (r < 0 && errno == EINTR) continue;
		if (r <= 0) return -1;
		*len += (size_t)r;
		return 0;
	}
}

static char *find_crlf(char *p, char *end) {
	for (; p + 1 < end; p++)
		if (p[0] == '\r' && p[1] == '\n') return p;
	return NULL;
}

/* One response: status, the -H headers, the body (Content-Length or chunked) decoded at buf[0..body_len). The
 * connection closes after it when the server says so. 0, or -1 when the connection failed before a whole response. */
static int read_response(struct resp *out) {
	size_t len = 0, hend = 0, clen = 0;
	int chunked = 0, closes = 0, have_len = 0;
	for (;;) {
		char *e = NULL;
		if (len >= 4) {
			for (size_t i = 0; i + 3 < len; i++)
				if (!memcmp(buf + i, "\r\n\r\n", 4)) {
					e = buf + i;
					break;
				}
		}
		if (e) {
			hend = (size_t)(e - buf) + 4;
			break;
		}
		if (fill(&len) < 0) return -1;
	}
	out->status = 0;
	if (hend < 12 || memcmp(buf, "HTTP/1.", 7)) return -1;
	out->status = atoi(buf + 9);
	for (int i = 0; i < nwant; i++) {
		free(out->hdr[i]);
		out->hdr[i] = NULL;
	}
	for (char *line = find_crlf(buf, buf + hend) + 2; line < buf + hend - 2;) {
		char *eol = find_crlf(line, buf + hend);
		char *colon = memchr(line, ':', (size_t)(eol - line));
		if (colon) {
			size_t nlen = (size_t)(colon - line);
			char *v = colon + 1;
			while (v < eol && (*v == ' ' || *v == '\t')) v++;
			size_t vlen = (size_t)(eol - v);
			if (nlen == 14 && !strncasecmp(line, "Content-Length", 14)) {
				clen = (size_t)strtoull(v, NULL, 10);
				have_len = 1;
			} else if (nlen == 17 && !strncasecmp(line, "Transfer-Encoding", 17)) {
				chunked = vlen >= 7 && !strncasecmp(v, "chunked", 7);
			} else if (nlen == 10 && !strncasecmp(line, "Connection", 10)) {
				closes = vlen >= 5 && !strncasecmp(v, "close", 5);
			}
			for (int i = 0; i < nwant; i++)
				if (strlen(want[i]) == nlen && !strncasecmp(line, want[i], nlen)) {
					out->hdr[i] = xmalloc(vlen + 1);
					memcpy(out->hdr[i], v, vlen);
					out->hdr[i][vlen] = 0;
				}
		}
		line = eol + 2;
	}
	if (chunked) {
		/* Decode in place: the body moves to buf[0..), the wire stays ahead of it. */
		size_t rd = hend, wr = 0;
		for (;;) {
			char *eol;
			while (!(eol = find_crlf(buf + rd, buf + len)))
				if (fill(&len) < 0) return -1;
			size_t n = (size_t)strtoull(buf + rd, NULL, 16);
			rd = (size_t)(eol - buf) + 2;
			if (n == 0) {
				/* trailers end with an empty line */
				for (;;) {
					while (!(eol = find_crlf(buf + rd, buf + len)))
						if (fill(&len) < 0) return -1;
					int empty = eol == buf + rd;
					rd = (size_t)(eol - buf) + 2;
					if (empty) break;
				}
				break;
			}
			while (len < rd + n + 2)
				if (fill(&len) < 0) return -1;
			memmove(buf + wr, buf + rd, n);
			wr += n;
			rd += n + 2;
		}
		out->body_len = wr;
	} else if (have_len) {
		while (len < hend + clen)
			if (fill(&len) < 0) return -1;
		memmove(buf, buf + hend, clen);
		out->body_len = clen;
	} else if (out->status == 204 || out->status == 304 || out->status / 100 == 1) {
		out->body_len = 0;
	} else {
		while (fill(&len) == 0) {
		}
		memmove(buf, buf + hend, len - hend);
		out->body_len = len - hend;
		closes = 1;
	}
	if (closes) disconnect();
	return 0;
}

/* As Python's http.client: a failed call reconnects and tries once more; a second failure answers 599. */
static void call(const struct rec *r, struct resp *out) {
	for (int attempt = 0; attempt < 2; attempt++) {
		if (sock < 0 && connect_once() < 0) continue;
		if (write_all(r->wire, r->wire_len) == 0 && read_response(out) == 0) return;
		disconnect();
	}
	out->status = 599;
	out->body_len = 0;
}

static char *field(char **p) {
	char *s = *p, *e = strchr(s, ' ');
	if (!e) die("plan: short record");
	*e = 0;
	*p = e + 1;
	return s;
}

static struct rec *load_plan(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	if (!f) die("%s: %s", path, strerror(errno));
	size_t cnt = 0, rcap = 1024;
	struct rec *v = xmalloc(rcap * sizeof *v);
	char *line = NULL;
	size_t lcap = 0;
	ssize_t got;
	while ((got = getline(&line, &lcap, f)) > 0) {
		if (line[got - 1] == '\n') line[got - 1] = 0;
		char *p = line;
		struct rec r = {0};
		r.kind = *field(&p);
		r.method = strdup(field(&p));
		r.path = strdup(field(&p));
		r.ctype = strdup(field(&p));
		size_t blen = (size_t)strtoull(p, NULL, 10);
		char *body = xmalloc(blen + 1);
		if (fread(body, 1, blen, f) != blen || fgetc(f) != '\n') die("plan: short body");
		/* http.client: request line, Host (port unless 80), Accept-Encoding, Content-Length when a body goes,
		 * the caller's Content-Type, then the body in the same send. */
		char hostport[300];
		if (port == 80)
			snprintf(hostport, sizeof hostport, "%s", host);
		else
			snprintf(hostport, sizeof hostport, "%s:%d", host, port);
		char clen[64] = "";
		if (blen || !strcmp(r.method, "POST") || !strcmp(r.method, "PUT") || !strcmp(r.method, "PATCH"))
			snprintf(clen, sizeof clen, "Content-Length: %zu\r\n", blen);
		size_t hcap = strlen(r.method) + strlen(r.path) + strlen(hostport) + strlen(clen) + strlen(r.ctype) + 128;
		r.wire = xmalloc(hcap + blen);
		int h = snprintf(r.wire, hcap, "%s %s HTTP/1.1\r\nHost: %s\r\nAccept-Encoding: identity\r\n%sContent-Type: %s\r\n\r\n",
		                 r.method, r.path, hostport, clen, r.ctype);
		memcpy(r.wire + h, body, blen);
		r.wire_len = (size_t)h + blen;
		free(body);
		if (cnt == rcap) {
			rcap *= 2;
			v = realloc(v, rcap * sizeof *v);
			if (!v) die("out of memory");
		}
		v[cnt++] = r;
	}
	free(line);
	fclose(f);
	*n = cnt;
	return v;
}

int main(int argc, char **argv) {
	const char *plan = NULL, *times = NULL, *bodies = NULL;
	double warm_secs = 0;
	int c, thread_cpu = 0;
	while ((c = getopt(argc, argv, "a:p:i:o:w:b:cH:")) != -1) {
		switch (c) {
		case 'a': host = optarg; break;
		case 'p': port = atoi(optarg); break;
		case 'i': plan = optarg; break;
		case 'o': times = optarg; break;
		case 'w': warm_secs = atof(optarg); break;
		case 'b': bodies = optarg; break;
		case 'c': thread_cpu = 1; break;
		case 'H':
			if (nwant == MAX_HEADERS) die("at most %d -H", MAX_HEADERS);
			want[nwant++] = optarg;
			break;
		default: die("usage: latclient -p PORT -i PLAN -o TIMES [-a HOST] [-w SECS] [-b BODIES] [-c] [-H HEADER]...");
		}
	}
	if (!port || !plan || !times) die("usage: latclient -p PORT -i PLAN -o TIMES [-a HOST] [-w SECS] [-b BODIES] [-c] [-H HEADER]...");
	size_t n;
	struct rec *v = load_plan(plan, &n);
	FILE *bf = bodies ? fopen(bodies, "wb") : NULL;
	if (bodies && !bf) die("%s: %s", bodies, strerror(errno));
	size_t nt = 0;
	for (size_t i = 0; i < n; i++) nt += v[i].kind == 'T';
	struct row {
		int status;
		int64_t ns, cpu_ns, t0;
		size_t bytes;
		char *hdr[MAX_HEADERS];
	} *rows = xmalloc(nt * sizeof *rows);
	memset(rows, 0, nt * sizeof *rows);
	struct resp r = {0};
	if (connect_once() < 0) die("connect %s:%d: %s", host, port, strerror(errno));
	size_t t = 0, i = 0;
	while (i < n) {
		if (v[i].kind == 'W') {
			/* a block of warm-up records: once, then again until WARM_SECS from its start */
			size_t j = i;
			while (j < n && v[j].kind == 'W') j++;
			int64_t end = now_ns() + (int64_t)(warm_secs * 1e9);
			int warmed = 0;
			while (!warmed || now_ns() < end) {
				warmed = 1;
				for (size_t k = i; k < j; k++) call(&v[k], &r);
			}
			i = j;
			continue;
		}
		if (v[i].kind == 'P') {
			char ack[64];
			printf("P %s\n", v[i].method);
			fflush(stdout);
			if (!fgets(ack, sizeof ack, stdin)) die("pause %s: no answer on stdin", v[i].method);
			i++;
			continue;
		}
		int64_t c0 = thread_cpu ? cpu_ns() : 0;
		int64_t t0 = now_ns();
		call(&v[i], &r);
		int64_t t1 = now_ns();
		rows[t].cpu_ns = thread_cpu ? cpu_ns() - c0 : 0;
		rows[t].status = r.status;
		rows[t].ns = t1 - t0;
		rows[t].t0 = t0;
		rows[t].bytes = r.body_len;
		for (int k = 0; k < nwant; k++) {
			rows[t].hdr[k] = r.hdr[k];
			r.hdr[k] = NULL;
		}
		if (bf) {
			fprintf(bf, "%d %zu\n", r.status, r.body_len);
			fwrite(buf, 1, r.body_len, bf);
			fputc('\n', bf);
		}
		t++;
		i++;
	}
	disconnect();
	if (bf && fclose(bf)) die("%s: %s", bodies, strerror(errno));
	FILE *tf = fopen(times, "w");
	if (!tf) die("%s: %s", times, strerror(errno));
	for (size_t k = 0; k < nt; k++) {
		fprintf(tf, "%d %lld %zu %lld", rows[k].status, (long long)rows[k].ns, rows[k].bytes, (long long)rows[k].t0);
		if (thread_cpu) fprintf(tf, " %lld", (long long)rows[k].cpu_ns);
		for (int h = 0; h < nwant; h++) fprintf(tf, " %s", rows[k].hdr[h] ? rows[k].hdr[h] : "-");
		fputc('\n', tf);
	}
	if (fclose(tf)) die("%s: %s", times, strerror(errno));
	return 0;
}
