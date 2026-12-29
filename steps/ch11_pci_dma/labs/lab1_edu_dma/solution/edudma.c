// SPDX-License-Identifier: GPL-2.0
/*
 * edudma: driver for the DMA engine of the QEMU "edu" PCI card.
 * pread() and pwrite() on /dev/edudma0 go through DMA to the 4 KiB buffer
 * inside the card; the file offset is the offset in that buffer.
 */
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/rwsem.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

/* registers in BAR0 */
#define EDU_ID		0x00	/* 0xRRrr00ed: version */
#define EDU_LIVENESS	0x04	/* reads back the inverse of what was written */
#define EDU_DMA_SRC	0x80
#define EDU_DMA_DST	0x88
#define EDU_DMA_COUNT	0x90
#define EDU_DMA_CMD	0x98
#define  EDU_DMA_START	0x01	/* write 1 to start; stays 1 while busy */
#define  EDU_DMA_TO_RAM	0x02	/* direction: card to RAM */

/* the buffer inside the card, as the DMA engine addresses it */
#define EDU_BUF_ADDR	0x40000
#define EDU_BUF_SIZE	4096

enum edu_mode {
	EDU_COHERENT,		/* one coherent buffer, allocated in probe */
	EDU_STREAM,		/* map and unmap for every transfer */
	EDU_REUSE,		/* one streaming mapping, synced every time */
};

static const char * const edu_modes[] = {
	[EDU_COHERENT] = "coherent",
	[EDU_STREAM] = "stream",
	[EDU_REUSE] = "reuse",
};

struct edudma {
	struct pci_dev *pdev;
	void __iomem *regs;
	struct miscdevice misc;
	struct kref ref;		/* the driver and every open file */
	struct rw_semaphore unbind_sem;	/* remove() waits for running I/O */
	bool dead;			/* the card is gone or broken */
	u32 ident;
	bool live_ok;

	struct mutex lock;		/* the DMA engine, the buffers, mode */
	enum edu_mode mode;
	void *coherent;			/* CPU address of the coherent buffer */
	dma_addr_t coherent_dma;	/* the same buffer, for the card */
	void *reuse;			/* the page that stays mapped */
	dma_addr_t reuse_dma;
};

/* One DMA transfer between RAM (ram) and the card's buffer. Sleeps. */
static int edu_dma(struct edudma *edu, dma_addr_t ram, u32 offset, size_t len,
		   bool to_card)
{
	u32 card = EDU_BUF_ADDR + offset;
	u32 cmd = EDU_DMA_START | (to_card ? 0 : EDU_DMA_TO_RAM);
	int ret;

	writeq(to_card ? ram : card, edu->regs + EDU_DMA_SRC);
	writeq(to_card ? card : ram, edu->regs + EDU_DMA_DST);
	writeq(len, edu->regs + EDU_DMA_COUNT);
	writel(cmd, edu->regs + EDU_DMA_CMD);

	ret = readl_poll_timeout(edu->regs + EDU_DMA_CMD, cmd,
				 !(cmd & EDU_DMA_START), 1000, USEC_PER_SEC);
	if (ret) {
		/* the card may still write to RAM: forbid it, give up */
		pci_clear_master(edu->pdev);
		WRITE_ONCE(edu->dead, true);
		dev_err(&edu->pdev->dev, "DMA did not finish\n");
	}
	return ret;
}

static ssize_t edu_xfer_coherent(struct edudma *edu, char __user *ubuf,
				 size_t len, u32 offset, bool to_card)
{
	int ret;

	if (to_card && copy_from_user(edu->coherent, ubuf, len))
		return -EFAULT;
	ret = edu_dma(edu, edu->coherent_dma, offset, len, to_card);
	if (ret)
		return ret;
	if (!to_card && copy_to_user(ubuf, edu->coherent, len))
		return -EFAULT;
	return len;
}

static ssize_t edu_xfer_stream(struct edudma *edu, char __user *ubuf,
			       size_t len, u32 offset, bool to_card)
{
	enum dma_data_direction dir = to_card ? DMA_TO_DEVICE : DMA_FROM_DEVICE;
	struct device *dev = &edu->pdev->dev;
	dma_addr_t dma;
	ssize_t ret;
	void *buf;

	if (to_card) {
		buf = memdup_user(ubuf, len);
		if (IS_ERR(buf))
			return PTR_ERR(buf);
	} else {
		buf = kzalloc(len, GFP_KERNEL);
		if (!buf)
			return -ENOMEM;
	}

	/* from here on the buffer belongs to the card */
	dma = dma_map_single(dev, buf, len, dir);
	if (dma_mapping_error(dev, dma)) {
		ret = -ENOMEM;
		goto out_free;
	}
	ret = edu_dma(edu, dma, offset, len, to_card);
	dma_unmap_single(dev, dma, len, dir);
	/* ... and now it is ours again */
	if (ret)
		goto out_free;

	ret = len;
	if (!to_card && copy_to_user(ubuf, buf, len))
		ret = -EFAULT;
out_free:
	kfree(buf);
	return ret;
}

static ssize_t edu_xfer_reuse(struct edudma *edu, char __user *ubuf,
			      size_t len, u32 offset, bool to_card)
{
	struct device *dev = &edu->pdev->dev;
	int ret;

	/* the CPU may touch the buffer only between for_cpu and for_device */
	if (to_card) {
		dma_sync_single_for_cpu(dev, edu->reuse_dma, len,
					DMA_BIDIRECTIONAL);
		if (copy_from_user(edu->reuse, ubuf, len))
			return -EFAULT;
	}
	dma_sync_single_for_device(dev, edu->reuse_dma, len, DMA_BIDIRECTIONAL);
	ret = edu_dma(edu, edu->reuse_dma, offset, len, to_card);
	if (ret)
		return ret;
	dma_sync_single_for_cpu(dev, edu->reuse_dma, len, DMA_BIDIRECTIONAL);
	if (!to_card && copy_to_user(ubuf, edu->reuse, len))
		return -EFAULT;
	return len;
}

static ssize_t edu_io(struct edudma *edu, char __user *ubuf, size_t len,
		      loff_t *ppos, bool to_card)
{
	loff_t pos = *ppos;
	ssize_t ret;

	/* the card stops the whole machine on a bad range: check first */
	if (pos >= EDU_BUF_SIZE)
		return to_card && len ? -ENOSPC : 0;
	len = min_t(size_t, len, EDU_BUF_SIZE - pos);
	if (!len)
		return 0;

	if (mutex_lock_interruptible(&edu->lock))
		return -ERESTARTSYS;
	switch (edu->mode) {
	case EDU_STREAM:
		ret = edu_xfer_stream(edu, ubuf, len, pos, to_card);
		break;
	case EDU_REUSE:
		ret = edu_xfer_reuse(edu, ubuf, len, pos, to_card);
		break;
	default:
		ret = edu_xfer_coherent(edu, ubuf, len, pos, to_card);
		break;
	}
	mutex_unlock(&edu->lock);

	if (ret > 0)
		*ppos = pos + ret;
	return ret;
}

/* Every access to the card from a file goes through here. */
static ssize_t edu_rw(struct file *file, char __user *ubuf, size_t len,
		      loff_t *ppos, bool to_card)
{
	struct edudma *edu = file->private_data;
	ssize_t ret = -ENODEV;

	down_read(&edu->unbind_sem);
	if (!READ_ONCE(edu->dead))
		ret = edu_io(edu, ubuf, len, ppos, to_card);
	up_read(&edu->unbind_sem);
	return ret;
}

static ssize_t edu_read(struct file *file, char __user *buf,
			size_t count, loff_t *ppos)
{
	return edu_rw(file, buf, count, ppos, false);
}

static ssize_t edu_write(struct file *file, const char __user *buf,
			 size_t count, loff_t *ppos)
{
	return edu_rw(file, (char __user *)buf, count, ppos, true);
}

static void edu_free(struct kref *ref)
{
	struct edudma *edu = container_of(ref, struct edudma, ref);

	mutex_destroy(&edu->lock);
	kfree(edu);
}

static int edu_open(struct inode *inode, struct file *file)
{
	struct edudma *edu = container_of(file->private_data, struct edudma,
					  misc);

	kref_get(&edu->ref);
	file->private_data = edu;
	return 0;
}

static int edu_release(struct inode *inode, struct file *file)
{
	struct edudma *edu = file->private_data;

	kref_put(&edu->ref, edu_free);
	return 0;
}

static const struct file_operations edu_fops = {
	.owner = THIS_MODULE,
	.open = edu_open,
	.release = edu_release,
	.read = edu_read,
	.write = edu_write,
	.llseek = default_llseek,
};

static ssize_t ident_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct edudma *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%08x\n", edu->ident);
}
static DEVICE_ATTR_RO(ident);

static ssize_t liveness_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct edudma *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", edu->live_ok);
}
static DEVICE_ATTR_RO(liveness);

static ssize_t pciinfo_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct pci_dev *pdev = to_pci_dev(dev);
	resource_size_t start = pci_resource_start(pdev, 0);
	u8 revision, pin;

	pci_read_config_byte(pdev, PCI_REVISION_ID, &revision);
	pci_read_config_byte(pdev, PCI_INTERRUPT_PIN, &pin);
	return sysfs_emit(buf,
			  "revision 0x%02x\npin %u\nbar0_start %pa\nbar0_len 0x%llx\n",
			  revision, pin, &start,
			  (unsigned long long)pci_resource_len(pdev, 0));
}
static DEVICE_ATTR_RO(pciinfo);

static ssize_t mode_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct edudma *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", edu_modes[READ_ONCE(edu->mode)]);
}

static ssize_t mode_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct edudma *edu = dev_get_drvdata(dev);
	int mode = sysfs_match_string(edu_modes, buf);

	if (mode < 0)
		return mode;
	/* never change the mode in the middle of a transfer */
	mutex_lock(&edu->lock);
	edu->mode = mode;
	mutex_unlock(&edu->lock);
	return count;
}
static DEVICE_ATTR_RW(mode);

static struct attribute *edu_attrs[] = {
	&dev_attr_ident.attr,
	&dev_attr_liveness.attr,
	&dev_attr_pciinfo.attr,
	&dev_attr_mode.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

static int edu_setup_card(struct edudma *edu)
{
	struct pci_dev *pdev = edu->pdev;
	struct device *dev = &pdev->dev;
	unsigned long page;
	int ret;

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	edu->regs = pcim_iomap_region(pdev, 0, "edudma");
	if (IS_ERR(edu->regs))
		return PTR_ERR(edu->regs);

	edu->ident = readl(edu->regs + EDU_ID);
	writel(0x12345678, edu->regs + EDU_LIVENESS);
	edu->live_ok = readl(edu->regs + EDU_LIVENESS) == ~0x12345678U;
	if ((edu->ident & 0xff) != 0xed || !edu->live_ok)
		return -ENODEV;

	/* how far the card can address; this one is started with 32 bits */
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	/* let the card read and write RAM */
	pci_set_master(pdev);

	edu->coherent = dmam_alloc_coherent(dev, EDU_BUF_SIZE,
					    &edu->coherent_dma, GFP_KERNEL);
	if (!edu->coherent)
		return -ENOMEM;

	page = devm_get_free_pages(dev, GFP_KERNEL, get_order(EDU_BUF_SIZE));
	if (!page)
		return -ENOMEM;
	edu->reuse = (void *)page;
	edu->reuse_dma = dma_map_single(dev, edu->reuse, EDU_BUF_SIZE,
					DMA_BIDIRECTIONAL);
	if (dma_mapping_error(dev, edu->reuse_dma))
		return -ENOMEM;
	return 0;
}

static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *ent)
{
	struct edudma *edu;
	int ret;

	/* one card is enough for this lab: the device name is fixed */
	edu = kzalloc(sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	kref_init(&edu->ref);
	init_rwsem(&edu->unbind_sem);
	mutex_init(&edu->lock);
	edu->pdev = pdev;
	pci_set_drvdata(pdev, edu);

	ret = edu_setup_card(edu);
	if (ret)
		goto err_put;

	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = "edudma0";
	edu->misc.fops = &edu_fops;
	edu->misc.parent = &pdev->dev;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_unmap;
	return 0;

err_unmap:
	dma_unmap_single(&pdev->dev, edu->reuse_dma, EDU_BUF_SIZE,
			 DMA_BIDIRECTIONAL);
err_put:
	kref_put(&edu->ref, edu_free);
	return ret;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edudma *edu = pci_get_drvdata(pdev);

	misc_deregister(&edu->misc);	/* no new open() */

	/* wait for the running I/O; files that stay open get -ENODEV */
	down_write(&edu->unbind_sem);
	edu->dead = true;
	up_write(&edu->unbind_sem);

	/* what was mapped by hand is unmapped by hand, devres does the rest */
	dma_unmap_single(&pdev->dev, edu->reuse_dma, EDU_BUF_SIZE,
			 DMA_BIDIRECTIONAL);
	kref_put(&edu->ref, edu_free);
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edudma",
	.id_table = edu_ids,
	.probe = edu_probe,
	.remove = edu_remove,
	.dev_groups = edu_groups,
};
module_pci_driver(edu_driver);

MODULE_DESCRIPTION("DMA on the QEMU edu card");
MODULE_LICENSE("GPL");
