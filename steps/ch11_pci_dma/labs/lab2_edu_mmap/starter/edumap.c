// SPDX-License-Identifier: GPL-2.0
/*
 * edumap: the QEMU "edu" PCI card for user space. mmap() of /dev/edumap0
 * gives the registers (read only) or a DMA buffer, ioctl() starts transfers
 * between that buffer and the card, an MSI reports that they are done.
 *
 * Starter code: the TODO(n) comments mark what step n asks for.
 */
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kref.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/poll.h>
#include <linux/rwsem.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "edumap.h"

/* registers in BAR0 */
#define EDU_ID		0x00	/* 0xRRrr00ed: version */
#define EDU_IRQ_STATUS	0x24	/* why the card interrupts */
#define  EDU_IRQ_DMA	0x100	/* a DMA has finished */
#define EDU_IRQ_ACK	0x64	/* write: clear bits in IRQ_STATUS */
#define EDU_DMA_SRC	0x80
#define EDU_DMA_DST	0x88
#define EDU_DMA_COUNT	0x90
#define EDU_DMA_CMD	0x98
#define  EDU_DMA_START	0x01	/* write 1 to start; stays 1 while busy */
#define  EDU_DMA_TO_RAM	0x02	/* direction: card to RAM */
#define  EDU_DMA_IRQ	0x04	/* interrupt when done */

/* the buffer inside the card, as the DMA engine addresses it */
#define EDU_BUF_ADDR	0x40000

struct edu {
	struct pci_dev *pdev;
	void __iomem *regs;
	struct miscdevice misc;
	struct kref ref;		/* the driver and every open file */
	struct rw_semaphore unbind_sem;	/* remove() waits for ioctl and mmap */
	bool dead;			/* the driver is being unbound */

	void *buf;			/* coherent buffer: CPU address */
	dma_addr_t buf_dma;		/* the same buffer, for the card */

	spinlock_t lock;		/* busy, started, done */
	wait_queue_head_t wq;		/* woken when done or dead change */
	bool busy;			/* a transfer is running */
	u32 started;			/* number of the latest transfer */
	u32 done;			/* number of the latest finished one */
	atomic_t irqs;			/* interrupts handled, see sysfs */

	struct mutex files_lock;	/* the list of open files */
	struct list_head files;
	int attr[2];			/* memory type of the last mmap */
};

struct edu_file {
	struct edu *edu;
	struct file *file;
	struct list_head node;		/* in edu->files */
	u32 want;			/* transfer not yet read(), 0: none */
};

/* Writes the four DMA registers. The card must be idle. */
static void edu_start(struct edu *edu, const struct edum_xfer *x)
{
	u64 ram = edu->buf_dma + x->buf_off;
	u64 card = EDU_BUF_ADDR + x->card_off;
	bool to_card = x->dir == EDUM_TO_CARD;
	u32 cmd = EDU_DMA_START;	/* TODO(3): ask for the interrupt */

	if (!to_card)
		cmd |= EDU_DMA_TO_RAM;
	writeq(to_card ? ram : card, edu->regs + EDU_DMA_SRC);
	writeq(to_card ? card : ram, edu->regs + EDU_DMA_DST);
	writeq(x->len, edu->regs + EDU_DMA_COUNT);
	writel(cmd, edu->regs + EDU_DMA_CMD);
}

/* Claims the engine and starts a transfer; *seq is its number. */
static int edu_submit(struct edu *edu, const struct edum_xfer *x, u32 *seq)
{
	int ret = 0;

	spin_lock_irq(&edu->lock);
	if (edu->busy) {
		ret = -EBUSY;
	} else {
		edu->busy = true;
		*seq = ++edu->started;
		edu_start(edu, x);
	}
	spin_unlock_irq(&edu->lock);
	return ret;
}

/* The running transfer is over: gives the engine back, wakes the waiters. */
static void edu_complete(struct edu *edu)
{
	unsigned long flags;

	spin_lock_irqsave(&edu->lock, flags);
	if (edu->busy) {
		edu->busy = false;
		WRITE_ONCE(edu->done, edu->started);
	}
	spin_unlock_irqrestore(&edu->lock, flags);
	wake_up_all(&edu->wq);
}

static bool __maybe_unused edu_is_done(struct edu *edu, u32 seq)
{
	return (s32)(READ_ONCE(edu->done) - seq) >= 0;
}

/*
 * Waits for transfer number seq. This version polls the card.
 * TODO(3): sleep until the interrupt handler says it is done, with a time
 * limit. The handler, not this function, then calls edu_complete().
 */
static int edu_wait(struct edu *edu, u32 seq)
{
	u32 cmd;

	if (!readl_poll_timeout(edu->regs + EDU_DMA_CMD, cmd,
				!(cmd & EDU_DMA_START), 1000, USEC_PER_SEC)) {
		edu_complete(edu);
		return 0;
	}
	/* the card may still write to RAM: forbid it, give up */
	pci_clear_master(edu->pdev);
	WRITE_ONCE(edu->dead, true);
	dev_err(&edu->pdev->dev, "DMA did not finish\n");
	return -ETIMEDOUT;
}

/* TODO(3): the interrupt handler */

/*
 * The values come from user space, and the card trusts them completely.
 * TODO(2): return 0 if the transfer stays inside both buffers, else -EINVAL.
 */
static int edu_check_xfer(const struct edum_xfer *x)
{
	return -EOPNOTSUPP;
}

static long edu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	struct edum_xfer x;
	long ret;
	u32 seq;

	/* TODO(4): accept EDUM_IOC_SUBMIT too */
	if (cmd != EDUM_IOC_XFER)
		return -ENOTTY;
	/* before unbind_sem: a page fault here takes mmap_lock, see mmap */
	if (copy_from_user(&x, (void __user *)arg, sizeof(x)))
		return -EFAULT;
	ret = edu_check_xfer(&x);
	if (ret)
		return ret;

	down_read(&edu->unbind_sem);
	if (READ_ONCE(edu->dead)) {
		ret = -ENODEV;
		goto out;
	}
	ret = edu_submit(edu, &x, &seq);
	if (ret)
		goto out;
	if (cmd == EDUM_IOC_XFER)
		ret = edu_wait(edu, seq);
	/*
	 * TODO(4): EDUM_IOC_SUBMIT must remember which transfer this file
	 * waits for, and return at once.
	 */
out:
	up_read(&edu->unbind_sem);
	return ret;
}

/*
 * TODO(4): write edu_read() and edu_poll(), and add them to edu_fops.
 * read() returns the number (u32) of this file's transfer once it has
 * finished, and 0 bytes if nothing was submitted.
 */

/*
 * One page of registers, for reading only.
 * TODO(1): check the request, then map the first page of BAR0.
 */
static int edu_mmap_regs(struct edu *edu, struct vm_area_struct *vma)
{
	return -EOPNOTSUPP;
}

/*
 * The coherent buffer.
 * TODO(2): check the request, then map edu->buf.
 */
static int edu_mmap_buf(struct edu *edu, struct vm_area_struct *vma)
{
	return -EOPNOTSUPP;
}

/*
 * For the tests: the arm64 memory type index of the page table entry that
 * now maps the first page. vma->vm_page_prot would only tell what was asked
 * for last. The caller, mmap, holds mmap_lock, as this lookup requires.
 */
static void edu_record_attr(struct edu *edu, struct vm_area_struct *vma,
			    unsigned long region)
{
	struct follow_pfnmap_args args = {
		.vma = vma,
		.address = vma->vm_start,
	};

	edu->attr[region] = -1;
	if (follow_pfnmap_start(&args))
		return;
	edu->attr[region] = (pgprot_val(args.pgprot) & PTE_ATTRINDX_MASK) >> 2;
	follow_pfnmap_end(&args);
}

static int edu_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	unsigned long region = vma->vm_pgoff;
	int ret = -ENODEV;

	down_read(&edu->unbind_sem);
	if (edu->dead)
		goto out;
	switch (region) {
	case EDUM_PGOFF_REGS:
		ret = edu_mmap_regs(edu, vma);
		break;
	case EDUM_PGOFF_BUF:
		ret = edu_mmap_buf(edu, vma);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	if (!ret)
		edu_record_attr(edu, vma, region);
out:
	up_read(&edu->unbind_sem);
	return ret;
}

static void edu_free(struct kref *ref)
{
	struct edu *edu = container_of(ref, struct edu, ref);

	mutex_destroy(&edu->files_lock);
	kfree(edu);
}

static int edu_open(struct inode *inode, struct file *file)
{
	struct edu *edu = container_of(file->private_data, struct edu, misc);
	struct edu_file *f = kzalloc(sizeof(*f), GFP_KERNEL);

	if (!f)
		return -ENOMEM;
	kref_get(&edu->ref);
	f->edu = edu;
	f->file = file;
	mutex_lock(&edu->files_lock);
	list_add(&f->node, &edu->files);
	mutex_unlock(&edu->files_lock);
	file->private_data = f;
	return 0;
}

/* A mapping holds its file: this runs after the last munmap(). */
static int edu_release(struct inode *inode, struct file *file)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;

	mutex_lock(&edu->files_lock);
	list_del(&f->node);
	mutex_unlock(&edu->files_lock);
	kfree(f);
	kref_put(&edu->ref, edu_free);
	return 0;
}

static const struct file_operations edu_fops = {
	.owner = THIS_MODULE,
	.open = edu_open,
	.release = edu_release,
	.mmap = edu_mmap,
	.unlocked_ioctl = edu_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static ssize_t irqs_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&edu->irqs));
}
static DEVICE_ATTR_RO(irqs);

/* memory type index of the last mapping of each kind, -1: not mapped yet */
static ssize_t maps_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "regs %d\nbuf %d\n", edu->attr[EDUM_PGOFF_REGS],
			  edu->attr[EDUM_PGOFF_BUF]);
}
static DEVICE_ATTR_RO(maps);

static struct attribute *edu_attrs[] = {
	&dev_attr_irqs.attr,
	&dev_attr_maps.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

static int edu_setup_card(struct edu *edu)
{
	struct pci_dev *pdev = edu->pdev;
	struct device *dev = &pdev->dev;
	u32 cmd;
	int ret;

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	edu->regs = pcim_iomap_region(pdev, 0, "edumap");
	if (IS_ERR(edu->regs))
		return PTR_ERR(edu->regs);
	if ((readl(edu->regs + EDU_ID) & 0xff) != 0xed)
		return -ENODEV;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	/* the card writes to RAM for DMA, and also to send an MSI */
	pci_set_master(pdev);

	edu->buf = dmam_alloc_coherent(dev, EDUM_SIZE, &edu->buf_dma,
				       GFP_KERNEL);
	if (!edu->buf)
		return -ENOMEM;

	/* a previous driver may have left a transfer and an interrupt behind */
	ret = readl_poll_timeout(edu->regs + EDU_DMA_CMD, cmd,
				 !(cmd & EDU_DMA_START), 1000, USEC_PER_SEC);
	if (ret)
		return ret;
	writel(readl(edu->regs + EDU_IRQ_STATUS), edu->regs + EDU_IRQ_ACK);
	return 0;
}

static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *ent)
{
	struct edu *edu;
	int ret;

	/* one card is enough for this lab: the device name is fixed */
	edu = kzalloc(sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	kref_init(&edu->ref);
	init_rwsem(&edu->unbind_sem);
	spin_lock_init(&edu->lock);
	init_waitqueue_head(&edu->wq);
	mutex_init(&edu->files_lock);
	INIT_LIST_HEAD(&edu->files);
	edu->attr[EDUM_PGOFF_REGS] = -1;
	edu->attr[EDUM_PGOFF_BUF] = -1;
	edu->pdev = pdev;
	pci_set_drvdata(pdev, edu);

	ret = edu_setup_card(edu);
	if (ret)
		goto err_put;

	/* TODO(3): one MSI vector and its handler, named "edumap" */

	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = "edumap0";
	edu->misc.fops = &edu_fops;
	edu->misc.parent = &pdev->dev;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_put;	/* TODO(3): undo the interrupt setup too */
	return 0;

err_put:
	kref_put(&edu->ref, edu_free);
	return ret;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);

	misc_deregister(&edu->misc);		/* no new open() */

	/* no new ioctl or mmap (and wait for the running ones) */
	down_write(&edu->unbind_sem);
	WRITE_ONCE(edu->dead, true);
	up_write(&edu->unbind_sem);

	/*
	 * TODO(3): release the interrupt.
	 * TODO(5): what else may still be going on, and in which order must it
	 * be stopped? Processes may sleep, have pages of this device mapped,
	 * and the card may be in the middle of a transfer. edu->files lists
	 * the open files.
	 */

	/* devres now frees the buffer, unmaps BAR0 and disables the card */
	kref_put(&edu->ref, edu_free);
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edumap",
	.id_table = edu_ids,
	.probe = edu_probe,
	.remove = edu_remove,
	.dev_groups = edu_groups,
};
module_pci_driver(edu_driver);

MODULE_DESCRIPTION("mmap and MSI on the QEMU edu card");
MODULE_LICENSE("GPL");
