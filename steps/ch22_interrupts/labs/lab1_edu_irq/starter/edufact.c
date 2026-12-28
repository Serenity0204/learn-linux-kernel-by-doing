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
static bool __maybe_unused edu_count_irq(struct edu *edu, int irq)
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

/*
 * TODO(2): write the interrupt handler:
 *	static irqreturn_t edu_irq(int irq, void *dev_id)
 * Call edu_count_irq() once for every interrupt that is yours and return
 * at once if it says true.
 * TODO(3): when the factorial is ready, give the result to the waiting file.
 */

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
	struct edu __maybe_unused *edu = f->edu;
	u32 n;
	int ret;

	ret = kstrtou32_from_user(buf, count, 0, &n);
	if (ret)
		return ret;

	/*
	 * TODO(3): take the factorial unit for this file, ask for an interrupt
	 * and start the computation.
	 * TODO(5): the unit may be in use by another file.
	 * TODO(6): the card may be gone.
	 */
	return -EOPNOTSUPP;
}

static ssize_t edu_read(struct file *file, char __user *buf,
			size_t count, loff_t *ppos)
{
	/*
	 * TODO(3): sleep until the result of this file is there, then copy it
	 * out as text ("120\n") and return the length.
	 * TODO(6): do not sleep for ever if the card goes away.
	 */
	return -EOPNOTSUPP;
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

	/*
	 * TODO(1): read the identification register into edu->ident. Test the
	 * liveness register and store the verdict in edu->live_ok. Return
	 * -ENODEV (through err_put) if this is not a working edu card.
	 */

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

	/*
	 * TODO(2): register edu_irq() for pdev->irq. The name must be edu->name.
	 * TODO(4): use an MSI instead of the INTx line.
	 */

	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = edu->name;
	edu->misc.fops = &edu_fops;
	edu->misc.parent = &pdev->dev;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_ida;	/* TODO(2): undo the interrupt too */
	return 0;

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

	/* TODO(6): somebody may be asleep in read() or write() right now */

	/* TODO(2): first the device, then the handler */
	ida_free(&edu_ida, edu->id);
	kref_put(&edu->ref, edu_free);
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
