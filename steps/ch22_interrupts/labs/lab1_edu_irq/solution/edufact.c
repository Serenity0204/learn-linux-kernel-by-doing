// SPDX-License-Identifier: GPL-2.0
/*
 * edufact: driver for the factorial unit of the QEMU "edu" PCI card.
 * Write a number to /dev/eduN, then read the factorial (modulo 2^32).
 */
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

/* registers in BAR0 */
#define EDU_ID		0x00	/* 0xRRrr00ed: version */
#define EDU_LIVENESS	0x04	/* reads back the inverse of what was written */
#define EDU_FACT	0x08	/* write n to start, read n! when done */
#define EDU_STATUS	0x20
#define  EDU_BUSY	0x01	/* still computing */
#define  EDU_IRQFACT	0x80	/* raise an interrupt when done */
#define EDU_IRQ_STATUS	0x24	/* why the card interrupts */
#define  EDU_IRQ_FACT	0x01	/* the factorial is ready */
#define EDU_IRQ_RAISE	0x60	/* write: set bits in IRQ_STATUS */
#define EDU_IRQ_ACK	0x64	/* write: clear bits in IRQ_STATUS */

struct edu_file;

struct edu {
	struct pci_dev *pdev;
	void __iomem *regs;
	struct miscdevice misc;
	char name[8];
	int id;
	struct kref ref;		/* the driver and every open file */
	int irq;
	atomic_t irqs;			/* interrupts handled, see sysfs "irqs" */
	u32 ident;
	bool live_ok;

	spinlock_t lock;		/* protects everything below */
	wait_queue_head_t wq;		/* woken when busy, done or dead change */
	bool busy;			/* the factorial unit is computing */
	bool dead;			/* the driver is being unbound */
	struct edu_file *owner;		/* who is waiting for this computation */
};

struct edu_file {
	struct edu *edu;
	bool asked;			/* written, result not read yet */
	bool done;			/* result is valid */
	u32 result;
};

static DEFINE_IDA(edu_ida);

/* Counts an interrupt. A storm would hang the CPU: shut the line first. */
static bool edu_count_irq(struct edu *edu, int irq)
{
	int n = atomic_inc_return(&edu->irqs);

	if (n <= 100000)
		return false;
	if (n == 100001) {
		disable_irq_nosync(irq);
		dev_err(&edu->pdev->dev, "interrupt storm: line %d disabled\n", irq);
	}
	return true;
}

static irqreturn_t edu_irq(int irq, void *dev_id)
{
	struct edu *edu = dev_id;
	u32 status = readl(edu->regs + EDU_IRQ_STATUS);

	if (!status)
		return IRQ_NONE;	/* not this card */
	if (edu_count_irq(edu, irq))
		return IRQ_HANDLED;
	writel(status, edu->regs + EDU_IRQ_ACK);

	if (status & EDU_IRQ_FACT) {
		spin_lock(&edu->lock);
		if (edu->owner) {
			edu->owner->result = readl(edu->regs + EDU_FACT);
			edu->owner->done = true;
			edu->owner = NULL;
		}
		edu->busy = false;
		spin_unlock(&edu->lock);
		wake_up_all(&edu->wq);
	}
	return IRQ_HANDLED;
}

static void edu_free(struct kref *ref)
{
	kfree(container_of(ref, struct edu, ref));
}

static int edu_open(struct inode *inode, struct file *file)
{
	struct edu *edu = container_of(file->private_data, struct edu, misc);
	struct edu_file *f = kzalloc(sizeof(*f), GFP_KERNEL);

	if (!f)
		return -ENOMEM;
	kref_get(&edu->ref);
	f->edu = edu;
	file->private_data = f;
	return 0;
}

static int edu_release(struct inode *inode, struct file *file)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;

	spin_lock_irq(&edu->lock);
	if (edu->owner == f)
		edu->owner = NULL;	/* nobody wants the result any more */
	spin_unlock_irq(&edu->lock);
	kfree(f);
	kref_put(&edu->ref, edu_free);
	return 0;
}

static ssize_t edu_write(struct file *file, const char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	u32 n;
	int ret;

	ret = kstrtou32_from_user(buf, count, 0, &n);
	if (ret)
		return ret;

	spin_lock_irq(&edu->lock);
	while (edu->busy && !edu->dead) {
		spin_unlock_irq(&edu->lock);
		if (wait_event_interruptible(edu->wq,
					     !READ_ONCE(edu->busy) ||
					     READ_ONCE(edu->dead)))
			return -ERESTARTSYS;
		spin_lock_irq(&edu->lock);
	}
	if (edu->dead) {
		spin_unlock_irq(&edu->lock);
		return -ENODEV;
	}
	edu->busy = true;
	edu->owner = f;
	f->asked = true;
	f->done = false;
	writel(EDU_IRQFACT, edu->regs + EDU_STATUS);
	writel(n, edu->regs + EDU_FACT);
	spin_unlock_irq(&edu->lock);
	return count;
}

static ssize_t edu_read(struct file *file, char __user *buf,
			size_t count, loff_t *ppos)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	char text[16];
	bool done;
	u32 result;
	int len;

	if (!f->asked)
		return 0;
	if (wait_event_interruptible(edu->wq, READ_ONCE(f->done) ||
				     READ_ONCE(edu->dead)))
		return -ERESTARTSYS;

	spin_lock_irq(&edu->lock);
	done = f->done;
	result = f->result;
	spin_unlock_irq(&edu->lock);
	if (!done)
		return -ENODEV;

	len = scnprintf(text, sizeof(text), "%u\n", result);
	if (count < len)
		return -EINVAL;
	if (copy_to_user(buf, text, len))
		return -EFAULT;
	f->asked = false;
	return len;
}

static const struct file_operations edu_fops = {
	.owner = THIS_MODULE,
	.open = edu_open,
	.release = edu_release,
	.read = edu_read,
	.write = edu_write,
};

static ssize_t ident_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%08x\n", edu->ident);
}
static DEVICE_ATTR_RO(ident);

static ssize_t liveness_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", edu->live_ok);
}
static DEVICE_ATTR_RO(liveness);

static ssize_t irqs_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&edu->irqs));
}
static DEVICE_ATTR_RO(irqs);

/* Makes the card interrupt, for testing the handler. */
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

static struct attribute *edu_attrs[] = {
	&dev_attr_ident.attr,
	&dev_attr_liveness.attr,
	&dev_attr_irqs.attr,
	&dev_attr_raise.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

/* Stops the card from raising interrupts and clears the ones it has raised. */
static void edu_quiet(struct edu *edu)
{
	writel(0, edu->regs + EDU_STATUS);
	writel(readl(edu->regs + EDU_IRQ_STATUS), edu->regs + EDU_IRQ_ACK);
}

static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *ent)
{
	struct edu *edu;
	u32 status;
	int ret;

	edu = kzalloc(sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	kref_init(&edu->ref);
	spin_lock_init(&edu->lock);
	init_waitqueue_head(&edu->wq);
	edu->pdev = pdev;
	pci_set_drvdata(pdev, edu);

	/* PCI boilerplate (chapter 11): switch the card on and map BAR0 */
	ret = pcim_enable_device(pdev);
	if (ret)
		goto err_put;
	edu->regs = pcim_iomap_region(pdev, 0, "edufact");
	if (IS_ERR(edu->regs)) {
		ret = PTR_ERR(edu->regs);
		goto err_put;
	}

	edu->ident = readl(edu->regs + EDU_ID);
	writel(0x12345678, edu->regs + EDU_LIVENESS);
	edu->live_ok = readl(edu->regs + EDU_LIVENESS) == ~0x12345678U;
	if ((edu->ident & 0xff) != 0xed || !edu->live_ok) {
		ret = -ENODEV;
		goto err_put;
	}

	/* the card may still be busy with what a previous driver started */
	edu_quiet(edu);
	ret = readl_poll_timeout(edu->regs + EDU_STATUS, status,
				 !(status & EDU_BUSY), 1000,
				 30 * USEC_PER_SEC);
	if (ret)
		goto err_put;

	ret = ida_alloc(&edu_ida, GFP_KERNEL);
	if (ret < 0)
		goto err_put;
	edu->id = ret;
	snprintf(edu->name, sizeof(edu->name), "edu%d", edu->id);

	/* an MSI is a memory write by the card: it must be a bus master */
	pci_set_master(pdev);
	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI | PCI_IRQ_INTX);
	if (ret < 0)
		goto err_ida;
	edu->irq = pci_irq_vector(pdev, 0);

	ret = request_irq(edu->irq, edu_irq,
			  pci_dev_msi_enabled(pdev) ? 0 : IRQF_SHARED,
			  edu->name, edu);
	if (ret)
		goto err_vectors;

	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = edu->name;
	edu->misc.fops = &edu_fops;
	edu->misc.parent = &pdev->dev;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_irq;
	return 0;

err_irq:
	free_irq(edu->irq, edu);
err_vectors:
	pci_free_irq_vectors(pdev);
err_ida:
	ida_free(&edu_ida, edu->id);
err_put:
	kref_put(&edu->ref, edu_free);
	return ret;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);

	misc_deregister(&edu->misc);	/* no new open() */

	/* no new computation, and everybody asleep must leave */
	spin_lock_irq(&edu->lock);
	edu->dead = true;
	spin_unlock_irq(&edu->lock);
	wake_up_all(&edu->wq);

	edu_quiet(edu);			/* first the device ... */
	free_irq(edu->irq, edu);	/* ... then the handler ... */
	edu_quiet(edu);
	pci_free_irq_vectors(pdev);
	ida_free(&edu_ida, edu->id);
	kref_put(&edu->ref, edu_free);	/* ... and the memory last */
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edufact",
	.id_table = edu_ids,
	.probe = edu_probe,
	.remove = edu_remove,
	.dev_groups = edu_groups,
};
module_pci_driver(edu_driver);

MODULE_DESCRIPTION("Factorials on the QEMU edu card");
MODULE_LICENSE("GPL");
