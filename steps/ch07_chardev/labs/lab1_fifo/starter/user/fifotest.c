// SPDX-License-Identifier: GPL-2.0
/*
 * Tests for /dev/fifo0. Usage: fifotest basic|fifo|stress|ioctl
 * Exit status 0 means pass; otherwise the failing expectation is printed.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "fifo_ioctl.h"

#define DEV		"/dev/fifo0"
#define CAPACITY	64

#define EXPECT(what, got, want) do {					\
	long g_ = (got), w_ = (want);					\
	int e_ = errno;							\
	if (g_ != w_) {							\
		printf("    %s: expected %ld, got %ld", what, w_, g_);	\
		if (g_ < 0)						\
			printf(" (%s)", strerror(e_));			\
		printf("\n");						\
		exit(1);						\
	}								\
} while (0)

/* the call must fail with this errno */
#define EXPECT_ERR(what, call, err) do {				\
	long r_ = (call);						\
	int e_ = errno;							\
	if (r_ != -1 || e_ != (err)) {					\
		printf("    %s: expected %s, got %ld (%s)\n", what,	\
		       #err, r_, r_ < 0 ? strerror(e_) : "success");	\
		exit(1);						\
	}								\
} while (0)

static int dev_open(void)
{
	int fd = open(DEV, O_RDWR);

	if (fd < 0) {
		printf("    open %s: %s\n", DEV, strerror(errno));
		exit(1);
	}
	return fd;
}

/* one write() through its own open file */
static long put(const void *data, size_t len)
{
	int fd = dev_open();
	long n = write(fd, data, len);
	int e = errno;

	close(fd);
	errno = e;
	return n;
}

/* one read() through its own open file */
static long get(void *data, size_t len)
{
	int fd = dev_open();
	long n = read(fd, data, len);
	int e = errno;

	close(fd);
	errno = e;
	return n;
}

/* read until "end of file", so the next check starts from an empty device */
static void drain(void)
{
	char buf[CAPACITY];
	int fd = dev_open();
	int i;

	for (i = 0; i < 100; i++) {
		if (read(fd, buf, sizeof(buf)) <= 0) {
			close(fd);
			return;
		}
	}
	printf("    read() never returns 0: the data has no end\n");
	exit(1);
}

/* an address that is inside user space but cannot be accessed */
static void *bad_pointer(void)
{
	void *p = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (p == MAP_FAILED) {
		perror("mmap");
		exit(1);
	}
	return p;
}

static void test_basic(void)
{
	char buf[256], big[100];
	void *bad = bad_pointer();
	int fd;

	drain();
	EXPECT("write of 10 bytes", put("0123456789", 10), 10);
	fd = dev_open();
	EXPECT("read(4)", read(fd, buf, 4), 4);
	EXPECT("first 4 bytes", memcmp(buf, "0123", 4), 0);
	EXPECT("read(100) when 6 bytes are left", read(fd, buf, 100), 6);
	EXPECT("last 6 bytes", memcmp(buf, "456789", 6), 0);
	EXPECT("read at the end", read(fd, buf, 100), 0);
	close(fd);

	drain();
	EXPECT("write of 8 bytes", put("abcdefgh", 8), 8);
	EXPECT_ERR("read into a bad pointer", get(bad, 8), EFAULT);
	drain();
	EXPECT_ERR("write from a bad pointer", put(bad, 8), EFAULT);

	drain();
	memset(big, 'x', sizeof(big));
	fd = dev_open();
	EXPECT("write of 100 bytes (short write)", write(fd, big, 100), CAPACITY);
	EXPECT_ERR("write when full", write(fd, big, 1), ENOSPC);
	close(fd);
	drain();
}

static void fill(unsigned char *p, int n, unsigned int *seq)
{
	while (n--)
		*p++ = (*seq)++ % 251;
}

static void test_fifo(void)
{
	unsigned char out[256], in[256];
	unsigned int ws = 0, rs = 0;
	void *bad = bad_pointer();
	int round;

	drain();
	EXPECT("write abc", put("abc", 3), 3);
	EXPECT("write def", put("def", 3), 3);
	EXPECT("read after two writes", get(in, 100), 6);
	EXPECT("order of the bytes", memcmp(in, "abcdef", 6), 0);
	EXPECT("second read: data is gone", get(in, 100), 0);

	fill(out, 100, &ws);		/* bytes 0..99 */
	EXPECT("write 40", put(out, 40), 40);
	EXPECT("read 30", get(in, 30), 30);
	EXPECT("bytes 0..29", memcmp(in, out, 30), 0);
	EXPECT("write 60 when 54 are free", put(out + 40, 60), 54);
	EXPECT("read everything", get(in, 100), 64);
	EXPECT("bytes 30..93 across the end of the buffer",
	       memcmp(in, out + 30, 64), 0);

	ws = 0;
	for (round = 0; round < 1000; round++) {
		fill(out, 37, &ws);
		EXPECT("write 37 (many rounds)", put(out, 37), 37);
		EXPECT("read 37 (many rounds)", get(in, 100), 37);
		fill(out, 37, &rs);
		EXPECT("data of a round", memcmp(in, out, 37), 0);
	}

	EXPECT("write 5", put("12345", 5), 5);
	EXPECT_ERR("read into a bad pointer", get(bad, 5), EFAULT);
	EXPECT("a failed read must not eat data", get(in, 100), 5);
}

/* ---- several writers and readers at the same time ---- */

#define WRITERS		4
#define READERS		4
#define PER_WRITER	(64 * 1024)

static atomic_long bytes_read, sum_read;
static atomic_long per_value[256];
static atomic_int writers_done;

static void *writer(void *arg)
{
	int id = (long)arg;
	unsigned char buf[16];
	long sent = 0;
	int fd = dev_open();

	/* writer i only sends the byte value 'A' + i */
	memset(buf, 'A' + id, sizeof(buf));
	while (sent < PER_WRITER) {
		long want = 1 + (sent + id) % sizeof(buf);
		long n;

		if (want > PER_WRITER - sent)
			want = PER_WRITER - sent;
		n = write(fd, buf, want);
		if (n > 0 && n <= want) {
			sent += n;
		} else if (n < 0 && errno == ENOSPC) {
			sched_yield();
		} else {
			printf("    write(%ld) returned %ld (%s)\n", want, n,
			       n < 0 ? strerror(errno) : "nonsense");
			exit(1);
		}
	}
	close(fd);
	return NULL;
}

static void *reader(void *arg)
{
	unsigned char buf[24];
	int fd = dev_open();

	for (;;) {
		int done = atomic_load(&writers_done);
		long i, n = read(fd, buf, sizeof(buf));

		if (n < 0 || n > (long)sizeof(buf)) {
			printf("    read returned %ld (%s)\n", n,
			       n < 0 ? strerror(errno) : "nonsense");
			exit(1);
		}
		if (n == 0) {
			if (done)
				break;
			sched_yield();
			continue;
		}
		for (i = 0; i < n; i++) {
			atomic_fetch_add(&per_value[buf[i]], 1);
			atomic_fetch_add(&sum_read, buf[i]);
		}
		if (atomic_fetch_add(&bytes_read, n) > 2L * WRITERS * PER_WRITER) {
			static atomic_flag said = ATOMIC_FLAG_INIT;

			/* one thread reports and ends the process, the others wait */
			if (atomic_flag_test_and_set(&said))
				pause();
			printf("    read far more bytes than were written\n");
			_exit(1);
		}
	}
	close(fd);
	return NULL;
}

static void test_stress(void)
{
	pthread_t w[WRITERS], r[READERS];
	long i, want_sum = 0;
	char name[32];

	drain();
	alarm(120);		/* a broken FIFO must not hang the test */
	for (i = 0; i < READERS; i++)
		pthread_create(&r[i], NULL, reader, NULL);
	for (i = 0; i < WRITERS; i++)
		pthread_create(&w[i], NULL, writer, (void *)i);
	for (i = 0; i < WRITERS; i++)
		pthread_join(w[i], NULL);
	atomic_store(&writers_done, 1);
	for (i = 0; i < READERS; i++)
		pthread_join(r[i], NULL);

	EXPECT("total bytes read", bytes_read, (long)WRITERS * PER_WRITER);
	for (i = 0; i < WRITERS; i++) {
		want_sum += (long)('A' + i) * PER_WRITER;
		snprintf(name, sizeof(name), "bytes of writer %ld", i);
		EXPECT(name, per_value['A' + i], PER_WRITER);
	}
	EXPECT("checksum", sum_read, want_sum);
	printf("    %d writers, %d readers: %ld bytes, checksum %ld\n",
	       WRITERS, READERS, (long)bytes_read, (long)sum_read);
}

static void test_ioctl(void)
{
	int fd = dev_open();
	int len = -1;
	char buf[64];

	drain();
	EXPECT("GET_LEN ioctl", ioctl(fd, FIFO_IOC_GET_LEN, &len), 0);
	EXPECT("length of an empty FIFO", len, 0);
	EXPECT("write 10", put("0123456789", 10), 10);
	EXPECT("GET_LEN ioctl", ioctl(fd, FIFO_IOC_GET_LEN, &len), 0);
	EXPECT("length after writing 10", len, 10);
	EXPECT("CLEAR ioctl", ioctl(fd, FIFO_IOC_CLEAR), 0);
	EXPECT("GET_LEN ioctl", ioctl(fd, FIFO_IOC_GET_LEN, &len), 0);
	EXPECT("length after CLEAR", len, 0);
	EXPECT("read after CLEAR", get(buf, sizeof(buf)), 0);
	EXPECT_ERR("GET_LEN with a bad pointer",
		   ioctl(fd, FIFO_IOC_GET_LEN, bad_pointer()), EFAULT);
	EXPECT_ERR("unknown command", ioctl(fd, _IO(FIFO_IOC_MAGIC, 99)), ENOTTY);
	EXPECT_ERR("command of another driver", ioctl(fd, _IO('z', 1)), ENOTTY);
	close(fd);
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";

	setvbuf(stdout, NULL, _IONBF, 0);
	if (!strcmp(what, "basic")) {
		test_basic();
	} else if (!strcmp(what, "fifo")) {
		test_fifo();
	} else if (!strcmp(what, "stress")) {
		test_stress();
	} else if (!strcmp(what, "ioctl")) {
		test_ioctl();
	} else {
		fprintf(stderr, "usage: %s basic|fifo|stress|ioctl\n", argv[0]);
		return 2;
	}
	return 0;
}
