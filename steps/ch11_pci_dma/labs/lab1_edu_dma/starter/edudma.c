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

/*
 * The data path is yours: read() and write() end up in edu_io().
 * TODO(2): one transfer between RAM and the card's buffer, through a
 * coherent buffer. Put the register programming in a function of its own.
 * TODO(3): never give the card a range outside its buffer, or a length of 0.
 * TODO(4): one user of the DMA engine at a time (edu->lock).
 * TODO(5): transfers of mode "stream".
 * TODO(6): transfers of mode "reuse".
 */
static ssize_t edu_io(struct edudma *edu, char __user *ubuf, size_t len,
		      loff_t *ppos, bool to_card)
{
	return -EOPNOTSUPP;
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
	/*
	 * TODO(1): four lines of the form "name value":
	 * revision and pin (the interrupt pin), both read from config space,
	 * bar0_start and bar0_len
	 */
	return 0;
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
	/* TODO(5), TODO(6): switch edu->mode to "stream" and "reuse" too */
	if (!sysfs_streq(buf, "coherent"))
		return -EINVAL;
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
	/*
	 * TODO(1): switch the card on, map BAR0 into edu->regs, read
	 * edu->ident, set edu->live_ok; -ENODEV if this is no edu card.
	 * TODO(2): DMA mask, bus master, the coherent buffer.
	 * TODO(6): the page that stays mapped.
	 */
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
		goto err_put;	/* TODO(6): undo the mapping too */
	return 0;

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

	/* TODO(6): what was mapped by hand is unmapped by hand */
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
