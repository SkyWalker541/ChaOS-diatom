/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "logstamp.h"
#include "logaddr.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

typedef struct { int fd; bool at_start;
               char held[17]; size_t nheld; } stamp_out;

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static stamp_out g_out[2];

static void put(int fd, const char *b, size_t n)
{
	while (n > 0) {
		ssize_t w = write(fd, b, n);

		if (w <= 0) return;   /* a log that can't be written isn't worth a hang */
		b += w;
		n -= (size_t)w;
	}
}

/* Text of a line, an address in it masked (logaddr.h). One printf comes here
 * in pieces, cut anywhere, so what could be the start of an address at the
 * end of one waits for the next: 64 of 600 addresses got through before. */
static void put_text(stamp_out *o, const char *b, size_t n)
{
	char copy[1024];

	while (n > 0) {
		size_t h = o->nheld, k = n < sizeof copy - h ? n : sizeof copy - h, t = h + k;

		memcpy(copy, o->held, h);
		memcpy(copy + h, b, k);
		b += k;
		n -= k;
		logaddr_mask(copy, t);
		for (h = 0; h < t && h < sizeof o->held; h++) {
			char c = copy[t - 1 - h];

			if (!isxdigit((unsigned char)c) && c != ':' && c != '_') break;
		}
		memcpy(o->held, copy + t - h, h);
		o->nheld = h;
		put(o->fd, copy, t - h);
	}
}

static void stamp(int fd)
{
	struct timespec up;
	time_t now = time(NULL);
	struct tm tm;
	struct timespec rt;
	char b[48];
	int n;

	clock_gettime(CLOCK_BOOTTIME, &up);
	clock_gettime(CLOCK_REALTIME, &rt);
	localtime_r(&now, &tm);
	n = snprintf(b, sizeof b, "[%02d:%02d:%02d.%03ld +%ld.%01lds] ",
	             tm.tm_hour, tm.tm_min, tm.tm_sec, rt.tv_nsec / 1000000,
	             (long)up.tv_sec, up.tv_nsec / 100000000);
	if (n > 0) put(fd, b, (size_t)n);
}

static ssize_t stamp_write(void *cookie, const char *buf, size_t size)
{
	stamp_out *o = cookie;
	size_t i = 0;

	pthread_mutex_lock(&g_mx);
	while (i < size) {
		const char *nl = memchr(buf + i, '\n', size - i);
		size_t len = nl ? (size_t)(nl - (buf + i)) + 1 : size - i;

		if (o->at_start) stamp(o->fd);
		put_text(o, buf + i, len);
		o->at_start = nl != NULL;
		i += len;
	}
	pthread_mutex_unlock(&g_mx);
	return (ssize_t)size;
}

void logstamp_install(void)
{
	static bool done;
	cookie_io_functions_t io = { .write = stamp_write };
	FILE *f;
	int k;

	if (done) return;
	done = true;
	for (k = 0; k < 2; k++) {
		g_out[k].fd = k + 1;   /* stdout, stderr */
		g_out[k].at_start = true;
		f = fopencookie(&g_out[k], "w", io);
		if (!f) continue;
		/* unbuffered: each printf reaches the file at once, as stderr's always did */
		setvbuf(f, NULL, _IONBF, 0);
		if (k == 0) stdout = f; else stderr = f;
	}
}
