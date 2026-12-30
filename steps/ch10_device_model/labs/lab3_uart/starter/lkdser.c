// SPDX-License-Identifier: GPL-2.0
/*
 * A small driver for the 16550 UART on QEMU's "pci-serial" card: each port
 * becomes /dev/lkdserN, with interrupts, ring buffers and blocking I/O.
 */
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kfifo.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/serial_reg.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/wait.h>

#define RX_SIZE		65536	/* kfifo sizes: powers of two */
#define TX_SIZE		4096
#define FIFO_DEPTH	16	/* bytes the 16550A takes at once */

struct lkdser {
	void __iomem *base;
	int irq;
	struct miscdevice misc;
	int index;		/* the N of /dev/lkdserN */
	struct kref ref;	/* one for the PCI device, one per open file */
	spinlock_t lock;	/* IER, the DLAB bit and "dead" */
	bool dead;		/* the PCI device is gone, registers too */

	/* one producer and one consumer each, so no lock is needed */
	struct kfifo rx;	/* interrupt handler -> read() */
	struct kfifo tx;	/* write() -> interrupt handler */
	struct mutex rx_mutex;	/* one reader at a time */
	struct mutex tx_mutex;	/* one writer at a time */
	wait_queue_head_t rx_wq, tx_wq;

	unsigned long rx_count, tx_irqs, overruns;
};

static DEFINE_IDA(lkdser_ida);

static u8 __maybe_unused reg_read(struct lkdser *s, int reg)
{
	return ioread8(s->base + reg);
}

static void __maybe_unused reg_write(struct lkdser *s, int reg, u8 val)
{
	iowrite8(val, s->base + reg);
}

/* TODO(1): set up the line: 115200 8N1, FIFOs on, interrupts off */
static void __maybe_unused lkdser_hw_init(struct lkdser *s)
{
}

/* TODO(3): the interrupt handler (TODO(5) adds the transmit side) */

static struct lkdser *file_to_port(struct file *file)
{
	return container_of(file->private_data, struct lkdser, misc);
}

static void lkdser_free(struct kref *ref)
{
	struct lkdser *s = container_of(ref, struct lkdser, ref);

	kfifo_free(&s->rx);
	kfifo_free(&s->tx);
	kfree(s->misc.name);
	kfree(s);
}

static int lkdser_open(struct inode *inode, struct file *file)
{
	kref_get(&file_to_port(file)->ref);
	return 0;
}

static int lkdser_release(struct inode *inode, struct file *file)
{
	kref_put(&file_to_port(file)->ref, lkdser_free);
	return 0;
}

static ssize_t lkdser_read(struct file *file, char __user *buf, size_t count,
			   loff_t *ppos)
{
	/* TODO(4): sleep until the ring has data, then copy it */
	return -ENOSYS;
}

static ssize_t lkdser_write(struct file *file, const char __user *buf,
			    size_t count, loff_t *ppos)
{
	/*
	 * TODO(2): send by polling LSR
	 * TODO(5): put into the tx ring and let interrupts send it
	 */
	return -ENOSYS;
}

static const struct file_operations lkdser_fops = {
	.owner = THIS_MODULE,
	.open = lkdser_open,
	.release = lkdser_release,
	.read = lkdser_read,
	.write = lkdser_write,
};

/* ---- sysfs, to look inside: /sys/bus/pci/drivers/lkdser/<slot>/ ---- */

static ssize_t regs_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct lkdser *s = dev_get_drvdata(dev);
	u8 lcr, dll, mcr, ier;

	spin_lock_irq(&s->lock);
	lcr = reg_read(s, UART_LCR);
	reg_write(s, UART_LCR, lcr | UART_LCR_DLAB);
	dll = reg_read(s, UART_DLL);
	reg_write(s, UART_LCR, lcr);
	mcr = reg_read(s, UART_MCR);
	ier = reg_read(s, UART_IER);
	spin_unlock_irq(&s->lock);
	return sysfs_emit(buf, "lcr=%02x dll=%02x mcr=%02x ier=%02x\n",
			  lcr, dll, mcr, ier);
}
static DEVICE_ATTR_RO(regs);

/* bit 0 of LSR: a received byte is waiting in the chip */
static ssize_t lsr_show(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	struct lkdser *s = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%02x\n", reg_read(s, UART_LSR));
}
static DEVICE_ATTR_RO(lsr);

#define COUNTER(name) \
static ssize_t name##_show(struct device *dev,				\
			   struct device_attribute *attr, char *buf)	\
{									\
	struct lkdser *s = dev_get_drvdata(dev);			\
									\
	return sysfs_emit(buf, "%lu\n", s->name);			\
}									\
static DEVICE_ATTR_RO(name)

COUNTER(rx_count);
COUNTER(tx_irqs);
COUNTER(overruns);

static struct attribute *lkdser_attrs[] = {
	&dev_attr_regs.attr,
	&dev_attr_lsr.attr,
	&dev_attr_rx_count.attr,
	&dev_attr_tx_irqs.attr,
	&dev_attr_overruns.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkdser);

/* ---- PCI ---- */

static int lkdser_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct lkdser *s;
	int ret;

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;

	s = kzalloc(sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	kref_init(&s->ref);
	spin_lock_init(&s->lock);
	mutex_init(&s->rx_mutex);
	mutex_init(&s->tx_mutex);
	init_waitqueue_head(&s->rx_wq);
	init_waitqueue_head(&s->tx_wq);
	ret = kfifo_alloc(&s->rx, RX_SIZE, GFP_KERNEL);
	if (ret)
		goto err_put;
	ret = kfifo_alloc(&s->tx, TX_SIZE, GFP_KERNEL);
	if (ret)
		goto err_put;

	/* BAR0 is 8 bytes of I/O ports; the cookie works with ioread8() */
	s->base = pcim_iomap_region(pdev, 0, "lkdser");
	if (IS_ERR(s->base)) {
		ret = PTR_ERR(s->base);
		goto err_put;
	}
	/* TODO(1): check the scratch register, then lkdser_hw_init() */

	s->index = ida_alloc(&lkdser_ida, GFP_KERNEL);
	if (s->index < 0) {
		ret = s->index;
		goto err_put;
	}
	s->misc.minor = MISC_DYNAMIC_MINOR;
	s->misc.fops = &lkdser_fops;
	s->misc.parent = &pdev->dev;
	s->misc.name = kasprintf(GFP_KERNEL, "lkdser%d", s->index);
	if (!s->misc.name) {
		ret = -ENOMEM;
		goto err_ida;
	}
	pci_set_drvdata(pdev, s);

	s->irq = pdev->irq;
	/* TODO(3): request the interrupt, then enable "a byte has arrived" */

	ret = misc_register(&s->misc);	/* last: now userspace can open */
	if (ret)
		goto err_ida;
	dev_info(&pdev->dev, "%s: irq %d\n", s->misc.name, s->irq);
	return 0;

err_ida:
	ida_free(&lkdser_ida, s->index);
err_put:
	kref_put(&s->ref, lkdser_free);
	return ret;
}

static void lkdser_remove(struct pci_dev *pdev)
{
	struct lkdser *s = pci_get_drvdata(pdev);

	misc_deregister(&s->misc);	/* no new open */

	/* TODO(3): stop the interrupt and free it */
	/* TODO(6): mark the port dead and wake whoever sleeps */

	ida_free(&lkdser_ida, s->index);
	kref_put(&s->ref, lkdser_free);	/* open files keep the rest alive */
}

static const struct pci_device_id lkdser_ids[] = {
	{ PCI_DEVICE(PCI_VENDOR_ID_REDHAT, 0x0002) },	/* pci-serial */
	{ }
};
MODULE_DEVICE_TABLE(pci, lkdser_ids);

static struct pci_driver lkdser_driver = {
	.name = "lkdser",
	.id_table = lkdser_ids,
	.probe = lkdser_probe,
	.remove = lkdser_remove,
	.dev_groups = lkdser_groups,
};
module_pci_driver(lkdser_driver);

MODULE_DESCRIPTION("16550 UART of QEMU pci-serial as a character device");
MODULE_LICENSE("GPL");
