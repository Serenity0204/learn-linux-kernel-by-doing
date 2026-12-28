// SPDX-License-Identifier: GPL-2.0
/* Lab 24/1: a sensor driver with five bugs. Commands go to /proc/faulty. */
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#define NR_CHANNELS	4
#define NR_ITEMS	5

struct channel {
	char label[16];
	u64 samples;
	u32 id;
	u32 state;
	u32 limit;
};

struct counter {
	u64 hits;
};

struct session {
	u64 cookie;
	char user[16];
	struct counter *counter;
};

struct item {
	struct list_head node;
	u32 id;
	u32 len;
	char data[40];
};

struct calib {
	u32 offset;
	u32 scale;
};

static struct channel channels[NR_CHANNELS] = {
	{ .label = "temp", .id = 0, .limit = 100 },
	{ .label = "volt", .id = 1, .limit = 200 },
	{ .label = "amp",  .id = 2, .limit = 300 },
	{ .label = "rpm",  .id = 3, .limit = 400 },
};

static const char * const spare_labels[NR_CHANNELS] = {
	"in0", "in1", "in2", "in3",
};

static const struct calib calib_low = { .offset = 1, .scale = 10 };
static const struct calib calib_high = { .offset = 2, .scale = 20 };
static const struct calib *calib_modes[4] = { &calib_low, &calib_high };

static struct kmem_cache *session_cache;
static struct counter session_counter;
static DEFINE_MUTEX(faulty_lock);
static u32 current_scale;

/* command "status N" */
static noinline struct channel *find_channel(u32 id)
{
	int i;

	for (i = 0; i < NR_CHANNELS; i++)
		if (channels[i].id == id)
			return &channels[i];
	return NULL;
}

static noinline int channel_status(struct channel *ch)
{
	if (!ch)
		return -ENODEV;
	ch->samples++;
	pr_info("faulty: channel %u limit %u\n", ch->id, ch->limit);
	return 0;
}

/* command "rename N": give channel 0 spare label N */
static noinline const char *spare_label(u32 n)
{
	return n < NR_CHANNELS ? spare_labels[n] : NULL;
}

static noinline int set_label(struct channel *ch, const char *label)
{
	size_t len;

	if (!label)
		return -EINVAL;
	len = strlen(label);

	strscpy(ch->label, label, sizeof(ch->label));
	pr_info("faulty: channel %u is now %s (%zu)\n",
		ch->id, ch->label, len);
	return 0;
}

/* command "session": open a session, close it, write the audit line */
static noinline void session_close(struct session *s)
{
	kmem_cache_free(session_cache, s);
}

static noinline void session_audit(struct session *s)
{
	s->counter->hits++;
	pr_info("faulty: audit: %llu sessions closed\n", s->counter->hits);
}

static int run_session(void)
{
	struct session *s = kmem_cache_zalloc(session_cache, GFP_KERNEL);

	if (!s)
		return -ENOMEM;
	s->cookie = 0x1234;
	strscpy(s->user, "operator", sizeof(s->user));
	s->counter = &session_counter;
	/* the audit needs the object: free it afterwards */
	session_audit(s);
	session_close(s);
	return 0;
}

/* command "flush": queue a few items, then throw the queue away */
static noinline u32 drop_items(struct list_head *queue)
{
	struct item *it, *next;
	u32 bytes = 0;

	list_for_each_entry_safe(it, next, queue, node) {
		bytes += it->len;
		list_del(&it->node);
		kfree(it);
	}
	return bytes;
}

static int run_flush(void)
{
	LIST_HEAD(queue);
	struct item *it;
	int i;

	for (i = 0; i < NR_ITEMS; i++) {
		it = kzalloc(sizeof(*it), GFP_KERNEL);
		if (!it)
			break;
		it->id = i;
		it->len = 10 * (i + 1);
		list_add_tail(&it->node, &queue);
	}
	pr_info("faulty: flushed %u bytes\n", drop_items(&queue));
	return 0;
}

/* command "calib N": switch to calibration mode N */
static noinline int calibrate(u32 mode)
{
	const struct calib *c;

	if (mode >= ARRAY_SIZE(calib_modes))
		return -EINVAL;
	mutex_lock(&faulty_lock);
	c = calib_modes[mode];
	if (!c) {
		mutex_unlock(&faulty_lock);
		return -EINVAL;
	}
	current_scale = c->scale;
	mutex_unlock(&faulty_lock);
	pr_info("faulty: mode %u scale %u\n", mode, c->scale);
	return 0;
}

static ssize_t faulty_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	char buf[32], cmd[16];
	u32 arg = 0;
	int ret;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';
	if (sscanf(buf, "%15s %u", cmd, &arg) < 1)
		return -EINVAL;

	if (!strcmp(cmd, "status"))
		ret = channel_status(find_channel(arg));
	else if (!strcmp(cmd, "rename"))
		ret = set_label(&channels[0], spare_label(arg));
	else if (!strcmp(cmd, "session"))
		ret = run_session();
	else if (!strcmp(cmd, "flush"))
		ret = run_flush();
	else if (!strcmp(cmd, "calib"))
		ret = calibrate(arg);
	else
		ret = -EINVAL;
	return ret ? ret : count;
}

static int faulty_show(struct seq_file *m, void *v)
{
	mutex_lock(&faulty_lock);
	seq_printf(m, "label %s scale %u\n", channels[0].label, current_scale);
	mutex_unlock(&faulty_lock);
	return 0;
}

static int faulty_open(struct inode *inode, struct file *file)
{
	return single_open(file, faulty_show, NULL);
}

static const struct proc_ops faulty_ops = {
	.proc_open	= faulty_open,
	.proc_read	= seq_read,
	.proc_write	= faulty_write,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

static int __init faulty_init(void)
{
	/* SLAB_POISON fills a freed object with 0x6b bytes */
	session_cache = kmem_cache_create("faulty_session",
					  sizeof(struct session), 0,
					  SLAB_POISON, NULL);
	if (!session_cache)
		return -ENOMEM;
	if (!proc_create("faulty", 0600, NULL, &faulty_ops)) {
		kmem_cache_destroy(session_cache);
		return -ENOMEM;
	}
	return 0;
}

static void __exit faulty_exit(void)
{
	remove_proc_entry("faulty", NULL);
	kmem_cache_destroy(session_cache);
}

module_init(faulty_init);
module_exit(faulty_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 24/1: five accident reports");
