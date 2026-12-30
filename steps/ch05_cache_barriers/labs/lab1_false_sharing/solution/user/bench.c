// SPDX-License-Identifier: GPL-2.0
/*
 * The test bench. "bench N" runs step N. Nothing to change here.
 *
 * What a step checks is certain: counts, addresses, the shape of the chain.
 * What it times depends on the machine, so a time that does not show the
 * expected difference gets a note, never a failure.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "fs.h"

#define TIMES	10000000L
#define ROUNDS	3		/* the best of three: others use the machine too */

static int cpu[2] = { 0, -1 };
static int failed;

static void fail(const char *msg)
{
	printf("    %s\n", msg);
	failed = 1;
}

static double now_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e9 + t.tv_nsec;
}

/* The first hyper-thread sibling of a CPU names its physical core. */
static int core_of(int c)
{
	char path[128];
	int first = c;
	FILE *f;

	snprintf(path, sizeof(path),
		 "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", c);
	f = fopen(path, "r");
	if (f) {
		if (fscanf(f, "%d", &first) != 1)
			first = c;
		fclose(f);
	}
	return first;
}

/* Two CPUs we are allowed to use, on two different cores. */
static void choose_cpus(void)
{
	cpu_set_t set;
	int c;

	sched_getaffinity(0, sizeof(set), &set);
	cpu[0] = -1;
	for (c = 0; c < CPU_SETSIZE; c++) {
		if (!CPU_ISSET(c, &set))
			continue;
		if (cpu[0] < 0) {
			cpu[0] = c;
		} else if (core_of(c) != core_of(cpu[0])) {
			cpu[1] = c;
			break;
		}
	}
}

struct job {
	int cpu;
	uint64_t *counter;	/* count here ... */
	struct device *dev;	/* ... or, for the reader, read this */
	int pinned;
	double t0, t1;		/* taken by the thread itself */
	long times;
	uint64_t sum;
	int *stop;
};

static pthread_barrier_t start;

/* May the calling thread run on this CPU and on no other? */
static int pinned_to(int c)
{
	cpu_set_t set;

	sched_getaffinity(0, sizeof(set), &set);
	return CPU_COUNT(&set) == 1 && CPU_ISSET(c, &set);
}

static void *writer(void *arg)
{
	struct job *j = arg;

	pin_to_cpu(j->cpu);
	pthread_barrier_wait(&start);
	j->pinned = pinned_to(j->cpu);
	j->t0 = now_ns();
	count_up(j->counter, TIMES);
	j->t1 = now_ns();
	return NULL;
}

/* Adds 1, one call at a time, to a counter that both threads share. */
static void *adder(void *arg)
{
	struct job *j = arg;
	long i;

	pin_to_cpu(j->cpu);
	pthread_barrier_wait(&start);
	for (i = 0; i < j->times; i++)
		count_up(j->counter, 1);
	return NULL;
}

/* An addition that is not atomic loses counts here. */
static void check_atomic(uint64_t *c)
{
	struct job j[2] = {
		{ .cpu = cpu[0], .counter = c, .times = TIMES / 10 },
		{ .cpu = cpu[1], .counter = c, .times = TIMES / 10 },
	};
	pthread_t t[2];
	int i;

	*c = 0;
	pthread_barrier_init(&start, NULL, 2);
	for (i = 0; i < 2; i++)
		pthread_create(&t[i], NULL, adder, &j[i]);
	for (i = 0; i < 2; i++)
		pthread_join(t[i], NULL);
	if (*c != 2 * (TIMES / 10))
		fail("两个线程加同一个计数器，总数少了：count_up 里的加法要是原子的");
}

/* ns for one increment, with two threads counting at the same time */
static double run_pair(uint64_t *a, uint64_t *b)
{
	double best = 1e18;
	int r;

	for (r = 0; r < ROUNDS; r++) {
		struct job j[2] = {
			{ .cpu = cpu[0], .counter = a },
			{ .cpu = cpu[1], .counter = b },
		};
		pthread_t t[2];
		double ns;
		int i;

		*a = 0;
		*b = 0;
		pthread_barrier_init(&start, NULL, 3);
		for (i = 0; i < 2; i++)
			pthread_create(&t[i], NULL, writer, &j[i]);
		pthread_barrier_wait(&start);
		for (i = 0; i < 2; i++)
			pthread_join(t[i], NULL);
		/* from the first start to the last end: main may be preempted */
		ns = ((j[0].t1 > j[1].t1 ? j[0].t1 : j[1].t1) -
		      (j[0].t0 < j[1].t0 ? j[0].t0 : j[1].t0)) / TIMES;
		if (ns < best)
			best = ns;
		if (a != b && (*a != TIMES || *b != TIMES))
			fail("计数不对：每个计数器都应该正好等于循环次数（count_up 写了吗？）");
		if (!j[0].pinned || !j[1].pinned)
			fail("线程没有跑在指定的 CPU 上（pin_to_cpu 写了吗？）");
		if (failed)
			break;
	}
	return best;
}

static void compare(const char *what, double slow, double fast)
{
	printf("    %s：快 %.1f 倍\n", what, slow / fast);
	if (slow / fast < 1.5)
		printf("    说明：这台机器上几乎看不出差别。常见原因：两个 CPU 其实是同一个物理核的\n"
		       "    两个超线程（虚拟机里看不出来），或机器正忙。代码检查已通过，不算失败。\n");
}

static void *aligned(size_t size)
{
	void *p = aligned_alloc(4096, (size + 4095) / 4096 * 4096);

	if (!p) {
		perror("aligned_alloc");
		exit(2);
	}
	memset(p, 0, size);
	return p;
}

static void step1(void)
{
	uint64_t *buf = aligned(4096);
	double same = run_pair(&buf[0], &buf[1]);

	if (!failed)
		check_atomic(&buf[0]);
	if (!failed)
		printf("    两个线程（CPU %d 和 %d），计数器相邻：每次加一 %.1f ns\n",
		       cpu[0], cpu[1], same);
	free(buf);
}

static void step2(void)
{
	struct counters *c = aligned(4096);
	char *buf = aligned(4096);
	double same, apart;
	int d;

	if (offsetof(struct counters, b) / LINE == offsetof(struct counters, a) / LINE) {
		printf("    a 在偏移 %zu，b 在偏移 %zu：还在同一个 %d 字节的缓存行里\n",
		       offsetof(struct counters, a), offsetof(struct counters, b), LINE);
		failed = 1;
		return;
	}
	same = run_pair((uint64_t *)buf, (uint64_t *)(buf + 8));
	apart = run_pair(&c->a, &c->b);
	if (failed)
		return;
	printf("    同一行 %.1f ns，struct counters 里的 a、b %.1f ns\n", same, apart);
	compare("分开两行后", same, apart);
	printf("    两个计数器相距多少字节   每次加一的时间\n");
	for (d = 8; d <= 256; d *= 2)
		printf("    %22d   %.1f ns\n", d,
		       run_pair((uint64_t *)buf, (uint64_t *)(buf + d)));
}

static void *reader(void *arg)
{
	struct job *j = arg;
	uint64_t sum = 0;
	long i;

	pin_to_cpu(j->cpu);
	pthread_barrier_wait(&start);
	j->t0 = now_ns();
	for (i = 0; i < TIMES; i++)
		sum += __atomic_load_n(&j->dev->limit, __ATOMIC_RELAXED) &
		       __atomic_load_n(&j->dev->mask, __ATOMIC_RELAXED);
	j->t1 = now_ns();
	j->sum = sum;
	return NULL;
}

/* counts until the reader has finished */
static void *neighbour(void *arg)
{
	struct job *j = arg;

	pin_to_cpu(j->cpu);
	pthread_barrier_wait(&start);
	while (!__atomic_load_n(j->stop, __ATOMIC_RELAXED))
		count_up(j->counter, 1000);
	return NULL;
}

/* ns for one round of the reader, while the other thread counts into *hot */
static double run_reader(struct device *dev, uint64_t *hot)
{
	double best = 1e18;
	int r;

	for (r = 0; r < ROUNDS; r++) {
		int stop = 0;
		struct job rd = { .cpu = cpu[0], .dev = dev };
		struct job wr = { .cpu = cpu[1], .counter = hot, .stop = &stop };
		pthread_t a, b;
		double ns;

		pthread_barrier_init(&start, NULL, 3);
		pthread_create(&b, NULL, neighbour, &wr);
		pthread_create(&a, NULL, reader, &rd);
		pthread_barrier_wait(&start);
		pthread_join(a, NULL);
		ns = (rd.t1 - rd.t0) / TIMES;
		__atomic_store_n(&stop, 1, __ATOMIC_RELAXED);
		pthread_join(b, NULL);
		if (rd.sum != (uint64_t)TIMES * (dev->limit & dev->mask))
			fail("读者读到的值不对");
		if (ns < best)
			best = ns;
	}
	return best;
}

static int same_line(size_t a, size_t b)
{
	return a / LINE == b / LINE;
}

static void step3(void)
{
	struct device *dev = aligned(4096);
	uint64_t *elsewhere = aligned(4096);
	size_t l = offsetof(struct device, limit), m = offsetof(struct device, mask);
	size_t p = offsetof(struct device, packets);
	double other, own, before;

	printf("    偏移：limit %zu，mask %zu，packets %zu；结构体 %zu 字节\n",
	       l, m, p, sizeof(struct device));
	if (same_line(p, l) || same_line(p, m)) {
		printf("    packets 还和只读字段在同一行\n");
		failed = 1;
		return;
	}
	if (!same_line(l, m)) {
		printf("    limit 和 mask 总是一起读，应该留在同一行，不必浪费第三行\n");
		failed = 1;
		return;
	}
	dev->limit = 1500;
	dev->mask = 0xffff;
	other = run_reader(dev, elsewhere);
	own = run_reader(dev, &dev->packets);
	/* for comparison: the neighbour writes a word of the reader's own line */
	before = run_reader(dev, (uint64_t *)dev + 3);
	printf("    读者每轮读 limit 和 mask：\n");
	printf("      邻居写别的地方            %.1f ns\n", other);
	printf("      邻居写 dev->packets       %.1f ns\n", own);
	printf("      邻居写读者所在的那一行    %.1f ns\n", before);
	compare("不在同一行时比在同一行时", before, own);
}

/* ns for one step along the chain through "bytes" of memory */
static double chase(size_t bytes)
{
	size_t n = bytes / LINE, i, repeats = 0;
	ptrdiff_t stride = 0;
	void **slot = aligned(bytes), **p;
	long steps = 4000000, k;
	double t0, ns;
	char *seen;

	build_chain(slot, n, 1);
	seen = calloc(n, 1);
	p = slot;
	for (i = 0; i < n; i++) {
		size_t at = ((char *)p - (char *)slot) / LINE;

		if ((char *)p < (char *)slot || (char *)p >= (char *)slot + bytes ||
		    ((char *)p - (char *)slot) % LINE || seen[at]) {
			fail("链不对：要从任一格出发，走遍全部格子一次再回到起点（build_chain 写了吗？）");
			break;
		}
		seen[at] = 1;
		if ((char *)*p - (char *)p == stride)
			repeats++;
		stride = (char *)*p - (char *)p;
		p = (void **)*p;
	}
	if (!failed && p != slot)
		fail("链走完 n 步后没有回到起点");
	if (!failed && repeats > n / 2)
		fail("链的顺序太有规律（下一格总是隔同样远），预取器猜得到：要打乱");
	free(seen);
	if (failed) {
		free(slot);
		return 0;
	}
	t0 = now_ns();
	for (k = 0, p = slot; k < steps; k++)
		p = (void **)*p;
	ns = (now_ns() - t0) / steps;
	/* use the result, or the compiler removes the loop */
	if (!p)
		puts("");
	free(slot);
	return ns;
}

static void step4(void)
{
	size_t kib;
	double small = 0, big = 0;

	printf("    工作集大小     每次访问\n");
	for (kib = 4; kib <= 64 * 1024 && !failed; kib *= 4) {
		double ns = chase(kib * 1024);

		if (failed)
			return;
		if (kib == 16)
			small = ns;
		big = ns;
		printf("    %8zu KiB   %5.1f ns\n", kib, ns);
	}
	compare("16 KiB 比 64 MiB", big, small);
}

int main(int argc, char **argv)
{
	static void (*const steps[])(void) = { step1, step2, step3, step4 };
	int n = argc > 1 ? atoi(argv[1]) : 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (n < 1 || n > 4) {
		fprintf(stderr, "usage: %s 1..4\n", argv[0]);
		return 2;
	}
	choose_cpus();
	if (n < 4 && cpu[1] < 0) {
		printf("    只有一个物理核可用：伪共享测不出来，计时跳过\n");
		cpu[1] = cpu[0];
	}
	steps[n - 1]();
	return failed;
}
