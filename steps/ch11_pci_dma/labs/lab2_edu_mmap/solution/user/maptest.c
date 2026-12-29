// SPDX-License-Identifier: GPL-2.0
/*
 * Tests /dev/edumap0.
 *   maptest regs       map the registers
 *   maptest buf        map the DMA buffer and move data through the card
 *   maptest irq        one interrupt per transfer
 *   maptest async      submit, poll(), read()
 *   maptest teardown   unbind the driver while the device is mapped and busy
 *   maptest hold       map both regions and sleep, to look at /proc/PID/smaps
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "edumap.h"

#define DEV	"/dev/edumap0"
#define ADDR	"0000:00:05.0"
#define SYS	"/sys/bus/pci/devices/" ADDR
#define UNBIND	"/sys/bus/pci/drivers/edumap/unbind"

#define R_ID		(0x00 / 4)
#define R_LIVENESS	(0x04 / 4)
#define R_IRQ_STATUS	(0x24 / 4)
#define R_DMA_CMD	(0x98 / 4)

static long page;
static int fd;

#define FAIL(...) do { printf("    " __VA_ARGS__); printf("\n"); exit(1); } while (0)

static void *try_map(size_t len, int prot, int flags, long pgoff)
{
	return mmap(NULL, len, prot, flags, fd, pgoff * page);
}

static void *must_map(const char *what, int prot, long pgoff)
{
	void *p = try_map(page, prot, MAP_SHARED, pgoff);

	if (p == MAP_FAILED)
		FAIL("mmap of %s: %s", what, strerror(errno));
	return p;
}

static volatile unsigned int *map_regs(void)
{
	return must_map("the registers", PROT_READ, EDUM_PGOFF_REGS);
}

static unsigned char *map_buf(void)
{
	return must_map("the buffer", PROT_READ | PROT_WRITE, EDUM_PGOFF_BUF);
}

static void refuse_map(const char *what, size_t len, int prot, int flags,
		       long pgoff, int err)
{
	void *p = try_map(len, prot, flags, pgoff);

	if (p != MAP_FAILED)
		FAIL("mmap %s: expected %s, but it worked", what, strerror(err));
	if (errno != err)
		FAIL("mmap %s: expected \"%s\", got \"%s\"", what,
		     strerror(err), strerror(errno));
}

static int xfer(unsigned long cmd, int dir, unsigned int buf_off,
		unsigned int card_off, unsigned int len)
{
	struct edum_xfer x = {
		.dir = dir, .buf_off = buf_off,
		.card_off = card_off, .len = len,
	};

	return ioctl(fd, cmd, &x) ? -errno : 0;
}

static void must_xfer(unsigned long cmd, int dir, unsigned int buf_off,
		      unsigned int card_off, unsigned int len)
{
	int ret = xfer(cmd, dir, buf_off, card_off, len);

	if (ret)
		FAIL("%s of %u bytes: %s",
		     cmd == EDUM_IOC_XFER ? "EDUM_IOC_XFER" : "EDUM_IOC_SUBMIT",
		     len, strerror(-ret));
}

static void fill(unsigned char *p, int len, int seed)
{
	for (int i = 0; i < len; i++)
		p[i] = seed + i * 13;
}

static void compare(const unsigned char *p, int len, int seed, const char *what)
{
	for (int i = 0; i < len; i++)
		if (p[i] != (unsigned char)(seed + i * 13))
			FAIL("%s: wrong data at byte %d: expected 0x%02x, got 0x%02x",
			     what, i, (unsigned char)(seed + i * 13), p[i]);
}

/* Runs one access in a child process; returns the signal that killed it. */
static int signal_of(void (*access)(volatile unsigned int *), volatile unsigned int *p)
{
	int status;
	pid_t pid = fork();

	if (!pid) {
		access(p);
		_exit(0);
	}
	waitpid(pid, &status, 0);
	return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
}

static void do_write(volatile unsigned int *p)
{
	*p = 0x1234;
}

static void regs(void)
{
	volatile unsigned int *r = map_regs();
	unsigned int before;

	if (r[R_ID] != 0x010000ed)
		FAIL("ID through the mapping: expected 0x010000ed, got 0x%08x", r[R_ID]);

	refuse_map("of two pages of registers", 2 * page, PROT_READ, MAP_SHARED,
		   EDUM_PGOFF_REGS, EINVAL);
	refuse_map("at an unknown offset", page, PROT_READ, MAP_SHARED, 2, EINVAL);
	refuse_map("of the registers, private", page, PROT_READ, MAP_PRIVATE,
		   EDUM_PGOFF_REGS, EINVAL);
	refuse_map("of the registers, writable", page, PROT_READ | PROT_WRITE,
		   MAP_SHARED, EDUM_PGOFF_REGS, EPERM);
	refuse_map("of the registers, executable", page, PROT_READ | PROT_EXEC,
		   MAP_SHARED, EDUM_PGOFF_REGS, EPERM);

	before = r[R_LIVENESS];
	if (!mprotect((void *)r, page, PROT_READ | PROT_WRITE))
		FAIL("mprotect() made the register page writable");
	if (signal_of(do_write, &r[R_LIVENESS]) != SIGSEGV)
		FAIL("a write to the registers did not raise SIGSEGV");
	if (r[R_LIVENESS] != before)
		FAIL("a write from user space reached the card");
}

static void buf(void)
{
	unsigned char *b = map_buf();
	static const struct {
		int dir;
		unsigned int buf_off, card_off, len;
		const char *what;
	} bad[] = {
		{ 2, 0, 0, 16, "dir 2" },
		{ 0, 0, 0, 0, "len 0" },
		{ 0, 0, 0, 4097, "len 4097" },
		{ 1, 4000, 0, 100, "buf_off 4000, len 100" },
		{ 0, 0, 4000, 100, "card_off 4000, len 100" },
		{ 1, 0xfffffff0, 0, 32, "buf_off 0xfffffff0 (the sum wraps)" },
		{ 0, 0, 0xfffffff0, 32, "card_off 0xfffffff0 (the sum wraps)" },
	};

	refuse_map("of two pages of buffer", 2 * page, PROT_READ, MAP_SHARED,
		   EDUM_PGOFF_BUF, EINVAL);
	refuse_map("of the buffer, private", page, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE, EDUM_PGOFF_BUF, EINVAL);

	fill(b, EDUM_SIZE, 7);
	must_xfer(EDUM_IOC_XFER, EDUM_TO_CARD, 0, 0, EDUM_SIZE);
	memset(b, 0, EDUM_SIZE);
	must_xfer(EDUM_IOC_XFER, EDUM_FROM_CARD, 0, 0, EDUM_SIZE);
	compare(b, EDUM_SIZE, 7, "4096 bytes to the card and back");

	/* different offsets on the two sides */
	memset(b, 0, EDUM_SIZE);
	fill(b + 100, 200, 99);
	must_xfer(EDUM_IOC_XFER, EDUM_TO_CARD, 100, 3000, 200);
	must_xfer(EDUM_IOC_XFER, EDUM_FROM_CARD, 2000, 3000, 200);
	compare(b + 2000, 200, 99, "200 bytes with offsets");
	if (b[1999] || b[2200])
		FAIL("the card wrote outside the 200 bytes");

	for (unsigned int i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		int ret = xfer(EDUM_IOC_XFER, bad[i].dir, bad[i].buf_off,
			       bad[i].card_off, bad[i].len);

		if (ret != -EINVAL)
			FAIL("xfer with %s: expected EINVAL, got %s", bad[i].what,
			     ret ? strerror(-ret) : "success");
	}
}

static long irq_count(void)
{
	long n = -1;
	FILE *f = fopen("/sys/class/misc/edumap0/device/irqs", "r");

	if (!f || fscanf(f, "%ld", &n) != 1)
		FAIL("cannot read the sysfs file irqs");
	fclose(f);
	return n;
}

static void irq(void)
{
	volatile unsigned int *r = map_regs();
	unsigned char *b = map_buf();
	long before = irq_count(), n;

	for (int i = 0; i < 5; i++) {
		fill(b, 256, i);
		must_xfer(EDUM_IOC_XFER, EDUM_TO_CARD, 0, 0, 256);
		if (r[R_DMA_CMD] & 1)
			FAIL("EDUM_IOC_XFER returned while the card is still busy");
	}
	n = irq_count() - before;
	if (n != 5)
		FAIL("5 transfers: expected 5 interrupts, got %ld", n);
	if (r[R_IRQ_STATUS])
		FAIL("interrupt status is still 0x%x: the handler does not acknowledge",
		     r[R_IRQ_STATUS]);
	memset(b, 0, 256);
	must_xfer(EDUM_IOC_XFER, EDUM_FROM_CARD, 0, 0, 256);
	compare(b, 256, 4, "after the 5 transfers");
}

static int poll_one(int ms)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };

	if (poll(&p, 1, ms) < 0)
		FAIL("poll: %s", strerror(errno));
	return p.revents;
}

static unsigned int read_seq(const char *what)
{
	unsigned int seq = 0;
	ssize_t n = read(fd, &seq, sizeof(seq));

	if (n != sizeof(seq))
		FAIL("read %s: expected 4 bytes, got %zd %s", what, n,
		     n < 0 ? strerror(errno) : "");
	return seq;
}

static void expect_nothing(const char *when)
{
	unsigned int seq;
	ssize_t n = read(fd, &seq, sizeof(seq));
	int ev;

	if (n)
		FAIL("read %s: expected 0 (nothing submitted), got %zd %s", when,
		     n, n < 0 ? strerror(errno) : "");
	ev = poll_one(0);
	if (ev)
		FAIL("poll %s: expected no event, got 0x%x", when, ev);
}

static void async(void)
{
	volatile unsigned int *r = map_regs();
	unsigned char *b = map_buf();
	long before = irq_count();
	unsigned int seq, first = 0;
	int running = 0;

	expect_nothing("before any submit");
	fcntl(fd, F_SETFL, O_NONBLOCK);
	/* a transfer takes 100 ms; a busy machine may still miss it once */
	for (int try = 0; try < 5 && !running; try++) {
		ssize_t n;

		fill(b, EDUM_SIZE, 20 + try);
		must_xfer(EDUM_IOC_SUBMIT, EDUM_TO_CARD, 0, 0, EDUM_SIZE);
		if (r[R_DMA_CMD] & 1) {
			n = read(fd, &seq, sizeof(seq));
			if (n != -1 || errno != EAGAIN)
				FAIL("nonblocking read while busy: expected EAGAIN, got %zd %s",
				     n, n < 0 ? strerror(errno) : "");
			if (xfer(EDUM_IOC_SUBMIT, EDUM_TO_CARD, 0, 0, 16) != -EBUSY)
				FAIL("a second submit during a transfer: expected EBUSY");
			running = 1;
		}
		if (!(poll_one(5000) & POLLIN))
			FAIL("poll: no POLLIN within 5 s after submit");
		first = read_seq("after poll");
		expect_nothing("after the result was read");
	}
	if (!running)
		FAIL("EDUM_IOC_SUBMIT only returns when the transfer is over");

	fcntl(fd, F_SETFL, 0);
	memset(b, 0, EDUM_SIZE);
	must_xfer(EDUM_IOC_SUBMIT, EDUM_FROM_CARD, 0, 0, EDUM_SIZE);
	seq = read_seq("(blocking)");
	if (seq != first + 1)
		FAIL("read returned number %u, expected %u", seq, first + 1);
	if (r[R_DMA_CMD] & 1)
		FAIL("blocking read returned before the transfer was over");
	if (irq_count() - before < 2)
		FAIL("no interrupts were counted");
}

static sigjmp_buf out_of_fault;

static void on_sigbus(int sig)
{
	siglongjmp(out_of_fault, 1);
}

static int raises_sigbus(volatile const void *p)
{
	if (sigsetjmp(out_of_fault, 1))
		return 1;
	(void)*(volatile const unsigned int *)p;
	return 0;
}

static void teardown(void)
{
	volatile unsigned int *r = map_regs(), *raw;
	unsigned char *b = map_buf();
	int res, sys, bad = 0, ev;
	unsigned int running, seq;
	void *p;

	fill(b, EDUM_SIZE, 55);
	must_xfer(EDUM_IOC_XFER, EDUM_TO_CARD, 0, 0, EDUM_SIZE);
	/* the registers once more, past our driver, to watch the card later */
	res = open(SYS "/resource0", O_RDONLY | O_SYNC);
	raw = mmap(NULL, page, PROT_READ, MAP_SHARED, res, 0);
	sys = open(UNBIND, O_WRONLY);
	if (res < 0 || raw == MAP_FAILED || sys < 0)
		FAIL("cannot open resource0 or unbind: %s", strerror(errno));

	must_xfer(EDUM_IOC_SUBMIT, EDUM_FROM_CARD, 0, 0, EDUM_SIZE);
	if (write(sys, ADDR, strlen(ADDR)) < 0)
		FAIL("unbind: %s", strerror(errno));
	running = raw[R_DMA_CMD] & 1;

	if (running) {
		printf("    unbind returned while the card was still doing DMA\n");
		bad = 1;
	}
	signal(SIGBUS, on_sigbus);
	if (!raises_sigbus(r)) {
		printf("    the registers are still mapped after unbind\n");
		bad = 1;
	}
	if (!raises_sigbus(b)) {
		printf("    the buffer is still mapped after unbind: it is freed memory\n");
		bad = 1;
	}
	if (bad)
		exit(1);

	if (xfer(EDUM_IOC_XFER, EDUM_TO_CARD, 0, 0, 16) != -ENODEV)
		FAIL("ioctl after unbind: expected ENODEV");
	p = try_map(page, PROT_READ, MAP_SHARED, EDUM_PGOFF_BUF);
	if (p != MAP_FAILED || errno != ENODEV)
		FAIL("mmap after unbind: expected ENODEV");
	ev = poll_one(0);
	if (!(ev & (POLLERR | POLLHUP)))
		FAIL("poll after unbind: expected POLLERR or POLLHUP, got 0x%x", ev);
	if (read(fd, &seq, sizeof(seq)) != sizeof(seq))
		FAIL("read after unbind: the transfer remove() waited for never completed;\n"
		     "    could its interrupt still arrive while remove() was waiting?");
}

static void hold(void)
{
	volatile unsigned int *r = map_regs();
	unsigned char *b = map_buf();

	printf("pid %d: registers at %p (ID 0x%08x), buffer at %p\n",
	       getpid(), (void *)r, r[R_ID], (void *)b);
	pause();
}

int main(int argc, char **argv)
{
	static const struct {
		const char *name;
		void (*run)(void);
	} tests[] = {
		{ "regs", regs }, { "buf", buf }, { "irq", irq },
		{ "async", async }, { "teardown", teardown }, { "hold", hold },
	};

	setvbuf(stdout, NULL, _IONBF, 0);
	page = sysconf(_SC_PAGESIZE);
	fd = open(DEV, O_RDWR);
	if (fd < 0)
		FAIL("open " DEV ": %s", strerror(errno));
	for (unsigned int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (argc > 1 && !strcmp(argv[1], tests[i].name)) {
			tests[i].run();
			return 0;
		}
	}
	FAIL("usage: maptest regs|buf|irq|async|teardown|hold");
}
