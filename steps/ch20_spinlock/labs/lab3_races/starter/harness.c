// SPDX-License-Identifier: GPL-2.0
/*
 * Test bench and fake hardware. insmod mininic.ko step=N runs test N.
 *
 * The hw_*() calls are slow on a real card. The tests use them to hold one
 * context inside a function until another one has had its chance to come in,
 * so that a race happens every time and not once a month.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/irqflags.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/preempt.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/smp.h>

#include "mininic.h"

static int step;
module_param(step, int, 0444);

#define LEN		100
#define WAIT_US		(200 * USEC_PER_MSEC)
#define ROUNDS		20000
#define STRESS		200000

enum window { NONE, TX_TWO, RX_CPU, RX_IRQ, EV_LOCKED, CAP_PARK };

static enum window window;
static bool failed;

#define fail(fmt, ...)						\
do {								\
	WRITE_ONCE(failed, true);				\
	pr_warn("step %d: FAIL " fmt "\n", step, ##__VA_ARGS__);	\
} while (0)

/* Busy-wait until *v reaches want; usable with locks held and in interrupts. */
static bool wait_for(atomic_t *v, int want, unsigned int us)
{
	while (atomic_read_acquire(v) < want) {
		if (!us)
			return false;
		udelay(1);
		us--;
		cpu_relax();
	}
	return true;
}

/* ---------- a one-shot hard interrupt on this CPU ---------- */

static struct hrtimer irq_timer;
static void (*irq_body)(void);
static atomic_t irq_done;

/*
 * The tests use hrtimers to play the card's interrupt. A handler registered with
 * request_irq() runs in a thread on PREEMPT_RT and so may take a spinlock_t;
 * a hard hrtimer may not. This tells lockdep which of the two is meant.
 */
static void card_irq_enter(void)
{
	lockdep_hardirq_threaded();
}

static enum hrtimer_restart irq_fn(struct hrtimer *t)
{
	card_irq_enter();
	irq_body();
	atomic_inc_return_release(&irq_done);
	return HRTIMER_NORESTART;
}

static void raise_irq(void (*body)(void))
{
	irq_body = body;
	atomic_set(&irq_done, 0);
	hrtimer_start(&irq_timer, ns_to_ktime(1000),
		      HRTIMER_MODE_REL_PINNED_HARD);
}

static void nothing(void)
{
}

/* ---------- threads ---------- */

struct worker {
	struct completion done;
	struct task_struct *task;
	int (*fn)(void *arg);
	void *arg;
};

static int worker_fn(void *data)
{
	struct worker *w = data;

	w->fn(w->arg);
	kthread_complete_and_exit(&w->done, 0);	/* never back into the module */
}

static void start_on(struct worker *w, int cpu, int (*fn)(void *), void *arg)
{
	init_completion(&w->done);
	w->fn = fn;
	w->arg = arg;
	w->task = kthread_create(worker_fn, w, "mininic/%d", cpu);
	if (IS_ERR(w->task)) {
		fail("kthread");
		complete(&w->done);
		return;
	}
	kthread_bind(w->task, cpu);
	wake_up_process(w->task);
}

/* Two threads meet here; neither goes on before both have arrived. */
static void meet(atomic_t *count)
{
	int n = atomic_inc_return(count);
	int want = (n + 1) & ~1;

	while (atomic_read_acquire(count) < want) {
		cpu_relax();
		cond_resched();
	}
}

/* ---------- a delay left in the code under test ---------- */

#define SLOW_US		(40 * USEC_PER_MSEC)

/*
 * The lab asks you to widen a suspected window yourself, with mdelay(50). The
 * full-speed runs would then never end, so they look for such a delay first:
 * three uncontended calls, the fastest counts.
 */
static bool widened(void (*call)(void))
{
	s64 best = S64_MAX;
	int i;

	for (i = 0; i < 3; i++) {
		ktime_t start = ktime_get();

		call();
		best = min(best, ktime_us_delta(ktime_get(), start));
	}
	return best > SLOW_US;
}

/* ---------- step 1: send slots ---------- */

static struct tx_ring tx;
static atomic_t in_desc, desc_writes, sent, arrived;

void hw_write_desc(void)
{
	atomic_inc(&desc_writes);
	if (READ_ONCE(window) == TX_TWO) {
		atomic_inc_return_release(&in_desc);
		wait_for(&in_desc, 2, WAIT_US);
	}
}

static int send_once(void *unused)
{
	if (!tx_send(&tx))
		atomic_inc(&sent);
	return 0;
}

static int send_rounds(void *first)
{
	int i;

	for (i = 0; i < ROUNDS; i++) {
		meet(&arrived);
		send_once(NULL);
		meet(&arrived);
		if (first) {
			if (atomic_read(&sent) != 1 && !READ_ONCE(failed))
				fail("tx_stress sent=%d round=%d",
				     atomic_read(&sent), i);
			atomic_set(&sent, 0);
			tx_init(&tx, 1);
		}
		meet(&arrived);
	}
	return 0;
}

static void complete_one(void)
{
	tx_complete(&tx);
}

static void send_alone(void)
{
	tx_init(&tx, 1);
	tx_send(&tx);
}

static void test_tx(void)
{
	struct worker a, b;

	tx_init(&tx, 1);
	WRITE_ONCE(window, TX_TWO);
	start_on(&a, 0, send_once, NULL);
	start_on(&b, 1, send_once, NULL);
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
	WRITE_ONCE(window, NONE);

	if (atomic_read(&sent) != 1 || tx_free_slots(&tx) != 0)
		fail("tx_window sent=%d free=%d", atomic_read(&sent),
		     tx_free_slots(&tx));
	else if (atomic_read(&desc_writes) != 1)
		fail("tx_desc writes=%d", atomic_read(&desc_writes));
	if (failed)
		return;

	raise_irq(complete_one);
	wait_for(&irq_done, 1, WAIT_US);
	if (tx_free_slots(&tx) != 1) {
		fail("tx_complete free=%d", tx_free_slots(&tx));
		return;
	}
	if (widened(send_alone)) {
		fail("tx_delay");
		return;
	}
	tx_init(&tx, 1);

	atomic_set(&sent, 0);
	start_on(&a, 0, send_rounds, &tx);
	start_on(&b, 1, send_rounds, NULL);
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
}

/* ---------- step 2: statistics ---------- */

static struct rx_stats stats;
static atomic_t rx_go, rx_other_done, irq_packets;
static struct task_struct *rx_victim;
static bool rx_would_hang;

static void account_one(void)
{
	rx_account(&stats);
}

u32 hw_read_len(void)
{
	if (!in_task() || current != READ_ONCE(rx_victim))
		return LEN;

	switch (READ_ONCE(window)) {
	case RX_CPU:
		/* let the thread on the other CPU count a packet now */
		atomic_inc_return_release(&rx_go);
		wait_for(&rx_other_done, 1, WAIT_US);
		break;
	case RX_IRQ:
		if (preempt_count() && !irqs_disabled()) {
			/* a real interrupt here would hang the machine */
			WRITE_ONCE(rx_would_hang, true);
			fail("rx_lock_irq_on");
			break;
		}
		raise_irq(account_one);
		wait_for(&irq_done, 1, 5 * USEC_PER_MSEC);
		break;
	default:
		break;
	}
	return LEN;
}

static int account_victim(void *unused)
{
	WRITE_ONCE(rx_victim, current);
	rx_account(&stats);
	WRITE_ONCE(rx_victim, NULL);
	return 0;
}

static int account_other(void *unused)
{
	wait_for(&rx_go, 1, WAIT_US);
	rx_account(&stats);
	atomic_inc_return_release(&rx_other_done);
	return 0;
}

/* no help from the bench: both simply start at the same moment */
static int account_together(void *unused)
{
	meet(&arrived);
	rx_account(&stats);
	return 0;
}

static int account_many(void *unused)
{
	int i;

	meet(&arrived);
	for (i = 0; i < STRESS; i++) {
		rx_account(&stats);
		if (!(i % 1024))
			cond_resched();
	}
	return 0;
}

static struct hrtimer noise_timer;

static enum hrtimer_restart noise_fn(struct hrtimer *t)
{
	card_irq_enter();
	rx_account(&stats);
	atomic_inc(&irq_packets);
	hrtimer_forward_now(t, ns_to_ktime(100 * NSEC_PER_USEC));
	return HRTIMER_RESTART;
}

static bool check_rx(const char *what, u64 want)
{
	u64 p = rx_packets(&stats), b = rx_bytes(&stats);

	if (p == want && b == want * LEN)
		return true;
	fail("%s packets=%llu bytes=%llu expected=%llu", what, p, b, want);
	return false;
}

static void test_rx(void)
{
	struct worker a, b;

	/* another CPU counts in the middle of rx_account() */
	rx_init(&stats);
	WRITE_ONCE(window, RX_CPU);
	start_on(&b, 1, account_other, NULL);
	start_on(&a, 0, account_victim, NULL);
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
	check_rx("rx_cpu", 2);

	/* an interrupt counts in the middle of rx_account() */
	rx_init(&stats);
	WRITE_ONCE(window, RX_IRQ);
	start_on(&a, 0, account_victim, NULL);
	wait_for_completion(&a.done);
	WRITE_ONCE(window, NONE);
	/*
	 * After rx_lock_irq_on an interrupt that calls rx_account() would hang
	 * the machine, so stop here. Otherwise go on even after a failure: the
	 * full-speed run is where KCSAN gets to see the accesses.
	 */
	if (READ_ONCE(rx_would_hang))
		return;
	wait_for(&irq_done, 1, WAIT_US);
	check_rx("rx_irq", 2);

	/* two calls at once: enough if you have widened the gap yourself */
	rx_init(&stats);
	atomic_set(&arrived, 0);
	start_on(&a, 0, account_together, NULL);
	start_on(&b, 1, account_together, NULL);
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
	check_rx("rx_together", 2);
	if (widened(account_one)) {
		if (!READ_ONCE(failed))
			fail("rx_delay");
		return;
	}

	/* both at full speed */
	rx_init(&stats);
	atomic_set(&arrived, 0);
	hrtimer_start(&noise_timer, 0, HRTIMER_MODE_REL_HARD);
	start_on(&a, 0, account_many, NULL);
	start_on(&b, 1, account_many, NULL);
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
	hrtimer_cancel(&noise_timer);
	check_rx("rx_stress", 2 * STRESS + atomic_read(&irq_packets));
}

/* ---------- step 3: events ---------- */

static struct ev_fifo fifo;
static u32 next_ev;

static void event_in_irq(void)
{
	ev_irq(&fifo, ++next_ev);
}

/* The card's interrupt may just as well arrive on another CPU. */
static atomic_t remote_done;
static bool remote_sent;

static void remote_event(void *unused)
{
	card_irq_enter();
	ev_irq(&fifo, ++next_ev);
	atomic_inc_return_release(&remote_done);
}

static call_single_data_t remote_csd = CSD_INIT(remote_event, NULL);

void hw_ack_event(void)
{
	if (READ_ONCE(window) != EV_LOCKED)
		return;
	if (!preempt_count()) {
		fail("ev_no_lock");
		return;
	}
	/* does an interrupt get in while the caller holds the lock? */
	raise_irq(nothing);
	if (wait_for(&irq_done, 1, 5 * USEC_PER_MSEC)) {
		fail("ev_irq_on");
		return;
	}
	/* and can ev_irq() on another CPU change the fifo meanwhile? */
	atomic_set(&remote_done, 0);
	remote_sent = true;
	smp_call_function_single_async(cpumask_any_but(cpu_online_mask,
						       smp_processor_id()),
				       &remote_csd);
	if (wait_for(&remote_done, 1, 5 * USEC_PER_MSEC))
		fail("ev_other_cpu");
}

/* let the interrupt on the other CPU finish before the next round */
static void remote_wait(void)
{
	if (remote_sent)
		wait_for(&remote_done, 1, WAIT_US);
	remote_sent = false;
}

static int read_events(void *unused)
{
	unsigned long flags;
	u32 ev = 0;

	WRITE_ONCE(window, EV_LOCKED);
	if (ev_read(&fifo, &ev) || ev != 1)
		fail("ev_order got=%u", ev);
	remote_wait();

	local_irq_save(flags);
	if (ev_read(&fifo, &ev) || ev != 2)
		fail("ev_order got=%u", ev);
	if (!irqs_disabled())
		fail("ev_irqs_enabled");
	local_irq_restore(flags);
	remote_wait();
	WRITE_ONCE(window, NONE);
	return 0;
}

static void test_events(void)
{
	struct worker a;
	int i;

	ev_init(&fifo);
	for (i = 0; i < 2; i++) {
		raise_irq(event_in_irq);
		wait_for(&irq_done, 1, WAIT_US);
	}
	start_on(&a, 0, read_events, NULL);
	wait_for_completion(&a.done);
}

/* ---------- step 4: capture ---------- */

static struct capture cap;
static atomic_t parked, freed, samples, live_bufs;
static bool used_after_free;
static int parked_cpu;
static void *parked_buf;

void *hw_alloc(size_t size)
{
	void *p = kzalloc(size, GFP_KERNEL);

	if (p)
		atomic_inc(&live_bufs);
	return p;
}

void hw_free(void *p)
{
	if (!p)
		return;
	if (atomic_read_acquire(&parked) == 1 && p == READ_ONCE(parked_buf))
		used_after_free = true;	/* printing now would take too long */
	atomic_dec(&live_bufs);
	kfree(p);
	atomic_inc_return_release(&freed);
}

void hw_sample(u32 *slot)
{
	int n = atomic_inc_return(&samples);

	/* a buffer pointer that is already NULL: report it instead of crashing */
	if ((unsigned long)slot < PAGE_SIZE) {
		fail("cap_null");
		return;
	}
	if (READ_ONCE(window) == CAP_PARK && !atomic_read(&parked)) {
		WRITE_ONCE(parked_cpu, smp_processor_id());
		WRITE_ONCE(parked_buf, cap.buf);
		atomic_set_release(&parked, 1);
		/* the interrupt stays here while the other CPU stops capture */
		wait_for(&freed, 1, 500 * USEC_PER_MSEC);
		/* time for capture_stop() to get on with what comes next */
		mdelay(5);
		WRITE_ONCE(*slot, n);
		atomic_set_release(&parked, 2);
		return;
	}
	WRITE_ONCE(*slot, n);
}

/*
 * One of these waits on each CPU. The one on the CPU that is not busy in the
 * interrupt calls capture_stop(), while the interrupt is still in hw_sample().
 */
static int stop_capture(void *unused)
{
	int i;

	for (i = 0; i < 2000 && !atomic_read_acquire(&parked); i++)
		usleep_range(1000, 2000);
	if (atomic_read_acquire(&parked) && smp_processor_id() != READ_ONCE(parked_cpu))
		capture_stop(&cap);
	return 0;
}

static void test_capture(void)
{
	struct worker a, b;
	int before;

	WRITE_ONCE(window, CAP_PARK);
	/* the two stoppers must be waiting before the first interrupt comes */
	start_on(&a, 0, stop_capture, NULL);
	start_on(&b, 1, stop_capture, NULL);
	if (capture_start(&cap))
		fail("cap_start");
	wait_for_completion(&a.done);
	wait_for_completion(&b.done);
	if (!atomic_read(&parked)) {
		fail("cap_no_irq");
		if (cap.buf)
			capture_stop(&cap);
		return;
	}

	if (used_after_free)
		fail("cap_uaf");
	before = atomic_read(&samples);
	msleep(50);
	if (atomic_read(&samples) != before)
		fail("cap_still_running");
	if (atomic_read(&live_bufs))
		fail("cap_leak");
	/* never leave a timer behind for rmmod */
	hrtimer_cancel(&cap.timer);
}

static int __init mininic_init(void)
{
	static void (*const tests[])(void) = {
		test_tx, test_rx, test_events, test_capture,
	};

	if (step < 1 || step > ARRAY_SIZE(tests))
		return -EINVAL;
	if (num_online_cpus() < 2)
		return -ENODEV;
	hrtimer_setup(&irq_timer, irq_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL_HARD);
	hrtimer_setup(&noise_timer, noise_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL_HARD);
	tests[step - 1]();
	hrtimer_cancel(&irq_timer);
	if (!failed)
		pr_info("step %d: PASS\n", step);
	return 0;
}

static void __exit mininic_exit(void)
{
}

module_init(mininic_init);
module_exit(mininic_exit);
MODULE_DESCRIPTION("lab 20/3: four races to find");
MODULE_LICENSE("GPL");
