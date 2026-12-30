// SPDX-License-Identifier: GPL-2.0
/*
 * edumap: the QEMU "edu" PCI card for user space. mmap() of /dev/edumap0
 * gives the registers (read only) or a DMA buffer, ioctl() starts transfers
 * between that buffer and the card, an MSI reports that they are done.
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
	u32 cmd = EDU_DMA_START | EDU_DMA_IRQ;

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

static bool edu_is_done(struct edu *edu, u32 seq)
{
	return (s32)(READ_ONCE(edu->done) - seq) >= 0;
}

/* Sleeps until the interrupt of transfer number seq has arrived. */
static int edu_wait(struct edu *edu, u32 seq)
{
	if (wait_event_timeout(edu->wq, edu_is_done(edu, seq), HZ))
		return 0;
	/* the card may still write to RAM: forbid it, give up */
	pci_clear_master(edu->pdev);
	WRITE_ONCE(edu->dead, true);
	dev_err(&edu->pdev->dev, "DMA did not finish\n");
	return -ETIMEDOUT;
}

static irqreturn_t edu_irq(int irq, void *dev_id)
{
	struct edu *edu = dev_id;
	u32 status = readl(edu->regs + EDU_IRQ_STATUS);

	if (!status)
		return IRQ_NONE;
	writel(status, edu->regs + EDU_IRQ_ACK);
	atomic_inc(&edu->irqs);
	if (status & EDU_IRQ_DMA)
		edu_complete(edu);
	return IRQ_HANDLED;
}

/* The values come from user space, and the card trusts them completely. */
static int edu_check_xfer(const struct edum_xfer *x)
{
	if (x->dir != EDUM_TO_CARD && x->dir != EDUM_FROM_CARD)
		return -EINVAL;
	/* len first, so that the subtractions cannot wrap around */
	if (!x->len || x->len > EDUM_SIZE)
		return -EINVAL;
	if (x->buf_off > EDUM_SIZE - x->len || x->card_off > EDUM_SIZE - x->len)
		return -EINVAL;
	return 0;
}

static long edu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	struct edum_xfer x;
	long ret;
	u32 seq;

	if (cmd != EDUM_IOC_XFER && cmd != EDUM_IOC_SUBMIT)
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
	else
		WRITE_ONCE(f->want, seq);
out:
	up_read(&edu->unbind_sem);
	return ret;
}

/* Returns the number of this file's transfer, once it has finished. */
static ssize_t edu_read(struct file *file, char __user *buf,
			size_t count, loff_t *ppos)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	u32 seq = READ_ONCE(f->want);

	if (!seq)
		return 0;		/* nothing was submitted */
	if (count < sizeof(seq))
		return -EINVAL;
	if (!edu_is_done(edu, seq) && !READ_ONCE(edu->dead)) {
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(edu->wq, edu_is_done(edu, seq) ||
					     READ_ONCE(edu->dead)))
			return -ERESTARTSYS;
	}
	if (!edu_is_done(edu, seq))
		return -ENODEV;
	if (copy_to_user(buf, &seq, sizeof(seq)))
		return -EFAULT;
	/* another thread may have submitted the next one meanwhile: keep that */
	cmpxchg(&f->want, seq, 0);
	return sizeof(seq);
}

static __poll_t edu_poll(struct file *file, poll_table *wait)
{
	struct edu_file *f = file->private_data;
	struct edu *edu = f->edu;
	__poll_t mask = 0;
	u32 seq;

	poll_wait(file, &edu->wq, wait);
	seq = READ_ONCE(f->want);
	if (seq && edu_is_done(edu, seq))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (READ_ONCE(edu->dead))
		mask |= EPOLLERR | EPOLLHUP;
	return mask;
}

/* One page of registers, for reading only. */
static int edu_mmap_regs(struct edu *edu, struct vm_area_struct *vma)
{
	if (vma_pages(vma) != 1 || !(vma->vm_flags & VM_SHARED))
		return -EINVAL;
	/*
	 * The same page holds the DMA registers: whoever can write them can
	 * make the card read and write any address in RAM.
	 */
	if (vma->vm_flags & (VM_WRITE | VM_EXEC))
		return -EPERM;
	vm_flags_clear(vma, VM_MAYWRITE | VM_MAYEXEC);	/* mprotect() too */

	/* device memory: no caching, no merging, no speculative reads */
	vma->vm_page_prot = pgprot_noncached(vma->vm_page_prot);
	return vm_iomap_memory(vma, pci_resource_start(edu->pdev, 0),
			       PAGE_SIZE);
}

/* The coherent buffer. The DMA API picks the page attributes. */
static int edu_mmap_buf(struct edu *edu, struct vm_area_struct *vma)
{
	int ret;

	/* a private mapping would get its own copy on the first write */
	if (vma_pages(vma) != 1 || !(vma->vm_flags & VM_SHARED))
		return -EINVAL;

	/* dma_mmap_coherent() reads vm_pgoff as an offset into the buffer */
	vma->vm_pgoff = 0;
	ret = dma_mmap_coherent(&edu->pdev->dev, vma, edu->buf, edu->buf_dma,
				EDUM_SIZE);
	vma->vm_pgoff = EDUM_PGOFF_BUF;
	return ret;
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
	.read = edu_read,
	.poll = edu_poll,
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

	/* the card has one MSI vector and no MSI-X */
	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI);
	if (ret < 0)
		goto err_put;
	ret = request_irq(pci_irq_vector(pdev, 0), edu_irq, 0, "edumap", edu);
	if (ret)
		goto err_vectors;

	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = "edumap0";
	edu->misc.fops = &edu_fops;
	edu->misc.parent = &pdev->dev;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_irq;
	return 0;

err_irq:
	free_irq(pci_irq_vector(pdev, 0), edu);
err_vectors:
	pci_free_irq_vectors(pdev);
err_put:
	kref_put(&edu->ref, edu_free);
	return ret;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);
	struct edu_file *f;

	misc_deregister(&edu->misc);		/* 1: no new open() */

	/* 2: no new ioctl or mmap, and the sleepers must leave */
	down_write(&edu->unbind_sem);
	WRITE_ONCE(edu->dead, true);
	up_write(&edu->unbind_sem);
	wake_up_all(&edu->wq);

	/* 3: take the pages away from the processes: the next access faults */
	mutex_lock(&edu->files_lock);
	list_for_each_entry(f, &edu->files, node)
		unmap_mapping_range(f->file->f_mapping, 0, 0, 1);
	mutex_unlock(&edu->files_lock);

	/*
	 * 4: the card cannot be told to stop. Wait for the running transfer,
	 * while its interrupt can still arrive.
	 */
	if (!wait_event_timeout(edu->wq, !READ_ONCE(edu->busy), HZ))
		pci_clear_master(pdev);

	free_irq(pci_irq_vector(pdev, 0), edu);	/* 5: the handler ... */
	pci_free_irq_vectors(pdev);		/* ... then its vector */
	/* 6: devres now frees the buffer, unmaps BAR0 and disables the card */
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
