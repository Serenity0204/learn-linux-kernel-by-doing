// SPDX-License-Identifier: GPL-2.0
/* Money moves between accounts; each account has its own lock. */
#include <linux/completion.h>
#include <linux/kthread.h>

#include "lab.h"

struct account {
	struct mutex lock;	/* protects balance */
	int balance;
};

static struct account accounts[2];

static noinline void transfer(struct account *from, struct account *to,
			      int amount)
{
	/* One order for everybody, whatever the direction: by address. */
	struct account *first = from < to ? from : to;
	struct account *second = from < to ? to : from;

	mutex_lock(&first->lock);
	between_locks();
	/* same lock class on purpose, one level deeper */
	mutex_lock_nested(&second->lock, SINGLE_DEPTH_NESTING);
	from->balance -= amount;
	to->balance += amount;
	mutex_unlock(&second->lock);
	mutex_unlock(&first->lock);
}

static DECLARE_COMPLETION(forward_done);
static DECLARE_COMPLETION(backward_done);

static int forward(void *unused)
{
	transfer(&accounts[0], &accounts[1], 10);
	complete(&forward_done);
	return 0;
}

static int backward(void *unused)
{
	transfer(&accounts[1], &accounts[0], 3);
	complete(&backward_done);
	return 0;
}

int part4_run(bool together)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(accounts); i++) {
		mutex_init(&accounts[i].lock);
		accounts[i].balance = 100;
	}

	if (!together) {
		transfer(&accounts[0], &accounts[1], 10);
		transfer(&accounts[1], &accounts[0], 3);
	} else {
		if (IS_ERR(kthread_run(forward, NULL, "forward")) ||
		    IS_ERR(kthread_run(backward, NULL, "backward")))
			return -ENOMEM;
		wait_for_completion(&forward_done);
		wait_for_completion(&backward_done);
	}
	return accounts[0].balance == 93 && accounts[1].balance == 107 ?
		0 : -EIO;
}

void part4_exit(void)
{
}
