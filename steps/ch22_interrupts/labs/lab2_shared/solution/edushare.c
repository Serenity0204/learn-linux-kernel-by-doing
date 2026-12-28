// SPDX-License-Identifier: GPL-2.0
/* edushare: two QEMU "edu" cards on one interrupt line. */
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/sched.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#define EDU_IRQ_STATUS	0x24	/* why the card interrupts */
#define EDU_IRQ_RAISE	0x60	/* write: set bits in IRQ_STATUS */
#define EDU_IRQ_ACK	0x64	/* write: clear bits in IRQ_STATUS */

#define EDU_SLOW	0x100	/* our meaning: this event needs slow work */

struct edu {
	struct pci_dev *pdev;
	void __iomem *regs;
	char name[16];
	int id;
	atomic_t asked;			/* how often the handler was called */
	atomic_t mine;			/* ... and it was this card */

	/*
	 * Raw: the hard handler of a threaded interrupt with IRQF_ONESHOT runs
	 * with interrupts off even on PREEMPT_RT, where spinlock_t may sleep.
	 */
	raw_spinlock_t lock;		/* protects count and sum */
	unsigned int count;		/* events since the last read */
	unsigned int sum;		/* their status words, added up */

	unsigned int done;		/* slow work finished */
	char worker[TASK_COMM_LEN];	/* who did it */
};

static DEFINE_IDA(edu_ida);

/* Records one event. The caller must hold edu->lock. */
static void __maybe_unused edu_account(struct edu *edu, u32 status)
{
	lockdep_assert_held(&edu->lock);
	edu->count++;
	edu->sum += status;
}

/* Returns the events so far and starts again. The caller must hold edu->lock. */
static void __maybe_unused edu_snapshot(struct edu *edu, unsigned int *count,
					unsigned int *sum)
{
	lockdep_assert_held(&edu->lock);
	*count = edu->count;
	*sum = edu->sum;
	edu->count = 0;
	edu->sum = 0;
}

/* The slow part of an EDU_SLOW event. It sleeps. */
static void __maybe_unused edu_slow_work(struct edu *edu)
{
	msleep(500);
	strscpy(edu->worker, current->comm, sizeof(edu->worker));
	WRITE_ONCE(edu->done, edu->done + 1);
}

static irqreturn_t edu_hard_irq(int irq, void *dev_id)
{
	struct edu *edu = dev_id;
	u32 status;

	atomic_inc(&edu->asked);
	status = readl(edu->regs + EDU_IRQ_STATUS);
	if (!status)
		return IRQ_NONE;	/* the other card on this line */
	writel(status, edu->regs + EDU_IRQ_ACK);
	atomic_inc(&edu->mine);

	raw_spin_lock(&edu->lock);
	edu_account(edu, status);
	raw_spin_unlock(&edu->lock);

	return status & EDU_SLOW ? IRQ_WAKE_THREAD : IRQ_HANDLED;
}

static irqreturn_t edu_thread_fn(int irq, void *dev_id)
{
	edu_slow_work(dev_id);
	return IRQ_HANDLED;
}

static ssize_t raise_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	u32 bits;
	int ret = kstrtou32(buf, 0, &bits);

	if (ret)
		return ret;
	writel(bits, edu->regs + EDU_IRQ_RAISE);
	return count;
}
static DEVICE_ATTR_WO(raise);

static ssize_t pending_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%x\n", readl(edu->regs + EDU_IRQ_STATUS));
}
static DEVICE_ATTR_RO(pending);

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d %d\n", atomic_read(&edu->asked),
			  atomic_read(&edu->mine));
}
static DEVICE_ATTR_RO(stats);

static ssize_t events_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);
	unsigned int count, sum;

	raw_spin_lock_irq(&edu->lock);
	edu_snapshot(edu, &count, &sum);
	raw_spin_unlock_irq(&edu->lock);
	return sysfs_emit(buf, "%u %u\n", count, sum);
}
static DEVICE_ATTR_RO(events);

static ssize_t work_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u %s\n", READ_ONCE(edu->done), edu->worker);
}
static DEVICE_ATTR_RO(work);

static struct attribute *edu_attrs[] = {
	&dev_attr_raise.attr,
	&dev_attr_pending.attr,
	&dev_attr_stats.attr,
	&dev_attr_events.attr,
	&dev_attr_work.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *ent)
{
	struct edu *edu;
	int ret;

	edu = devm_kzalloc(&pdev->dev, sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	edu->pdev = pdev;
	raw_spin_lock_init(&edu->lock);
	strscpy(edu->worker, "-", sizeof(edu->worker));
	pci_set_drvdata(pdev, edu);

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	edu->regs = pcim_iomap_region(pdev, 0, "edushare");
	if (IS_ERR(edu->regs))
		return PTR_ERR(edu->regs);
	/* nothing left over from before */
	writel(~0, edu->regs + EDU_IRQ_ACK);

	ret = ida_alloc(&edu_ida, GFP_KERNEL);
	if (ret < 0)
		return ret;
	edu->id = ret;
	snprintf(edu->name, sizeof(edu->name), "edushare%d", edu->id);

	/* the thread may sleep for a slow event: keep the line masked */
	ret = request_threaded_irq(pdev->irq, edu_hard_irq, edu_thread_fn,
				   IRQF_SHARED | IRQF_ONESHOT, edu->name, edu);
	if (ret)
		ida_free(&edu_ida, edu->id);
	return ret;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);

	writel(~0, edu->regs + EDU_IRQ_ACK);	/* the device first */
	free_irq(pdev->irq, edu);		/* waits for the thread too */
	ida_free(&edu_ida, edu->id);
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edushare",
	.id_table = edu_ids,
	.probe = edu_probe,
	.remove = edu_remove,
	.dev_groups = edu_groups,
};
module_pci_driver(edu_driver);

MODULE_DESCRIPTION("Two edu cards sharing one interrupt line");
MODULE_LICENSE("GPL");
