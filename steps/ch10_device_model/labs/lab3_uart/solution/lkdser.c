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

static u8 reg_read(struct lkdser *s, int reg)
{
	return ioread8(s->base + reg);
}

static void reg_write(struct lkdser *s, int reg, u8 val)
{
	iowrite8(val, s->base + reg);
}

/* 115200 baud, 8 data bits, no parity, 1 stop bit, FIFOs on, no interrupts */
static void lkdser_hw_init(struct lkdser *s)
{
	reg_write(s, UART_IER, 0);
	reg_write(s, UART_LCR, UART_LCR_DLAB);
	reg_write(s, UART_DLL, 1);	/* divisor 1: 115200 baud */
	reg_write(s, UART_DLM, 0);
	reg_write(s, UART_LCR, UART_LCR_WLEN8);
	reg_write(s, UART_FCR, UART_FCR_ENABLE_FIFO | UART_FCR_CLEAR_RCVR |
		  UART_FCR_CLEAR_XMIT);
	/* OUT2 connects the chip's interrupt output on PC style cards */
	reg_write(s, UART_MCR, UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2);
}

static irqreturn_t lkdser_irq(int irq, void *data)
{
	struct lkdser *s = data;
	u8 lsr, byte;
	int i;

	/* the whole handler: regs_show() sets DLAB, which hides RX and IER */
	spin_lock(&s->lock);
	if (reg_read(s, UART_IIR) & UART_IIR_NO_INT) {
		spin_unlock(&s->lock);
		return IRQ_NONE;
	}

	lsr = reg_read(s, UART_LSR);
	while (lsr & UART_LSR_DR) {
		byte = reg_read(s, UART_RX);
		if (!kfifo_put(&s->rx, byte))
			s->overruns++;
		s->rx_count++;
		lsr = reg_read(s, UART_LSR);
	}
	wake_up_interruptible(&s->rx_wq);

	if ((reg_read(s, UART_IER) & UART_IER_THRI) && (lsr & UART_LSR_THRE)) {
		s->tx_irqs++;
		for (i = 0; i < FIFO_DEPTH && kfifo_get(&s->tx, &byte); i++)
			reg_write(s, UART_TX, byte);
		/* nothing left: or "transmitter empty" would fire for ever */
		if (kfifo_is_empty(&s->tx))
			reg_write(s, UART_IER, UART_IER_RDI);
		wake_up_interruptible(&s->tx_wq);
	}
	spin_unlock(&s->lock);
	return IRQ_HANDLED;
}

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
	struct lkdser *s = file_to_port(file);
	unsigned int copied;
	int ret;

	if (!count)
		return 0;
	for (;;) {
		if (mutex_lock_interruptible(&s->rx_mutex))
			return -ERESTARTSYS;
		if (s->dead) {
			ret = -ENODEV;
			break;
		}
		if (!kfifo_is_empty(&s->rx)) {
			ret = kfifo_to_user(&s->rx, buf, count, &copied);
			break;
		}
		mutex_unlock(&s->rx_mutex);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(s->rx_wq,
					     !kfifo_is_empty(&s->rx) ||
					     s->dead))
			return -ERESTARTSYS;
	}
	mutex_unlock(&s->rx_mutex);
	/* not "ret ?: copied": that is unsigned int, -ENODEV would be lost */
	if (ret)
		return ret;
	return copied;
}

/* there is something in the tx ring: let the hardware ask for it */
static void lkdser_start_tx(struct lkdser *s)
{
	unsigned long flags;

	spin_lock_irqsave(&s->lock, flags);
	if (!s->dead)
		reg_write(s, UART_IER, UART_IER_RDI | UART_IER_THRI);
	spin_unlock_irqrestore(&s->lock, flags);
}

static ssize_t lkdser_write(struct file *file, const char __user *buf,
			    size_t count, loff_t *ppos)
{
	struct lkdser *s = file_to_port(file);
	size_t done = 0;
	unsigned int copied;
	int ret = 0;

	if (mutex_lock_interruptible(&s->tx_mutex))
		return -ERESTARTSYS;
	while (done < count) {
		if (s->dead) {
			ret = -ENODEV;
			break;
		}
		if (kfifo_is_full(&s->tx)) {
			if (file->f_flags & O_NONBLOCK) {
				ret = -EAGAIN;
				break;
			}
			ret = wait_event_interruptible(s->tx_wq,
						       !kfifo_is_full(&s->tx) ||
						       s->dead);
			if (ret)
				break;
			continue;
		}
		ret = kfifo_from_user(&s->tx, buf + done, count - done,
				      &copied);
		if (ret)
			break;
		done += copied;
		lkdser_start_tx(s);
	}
	mutex_unlock(&s->tx_mutex);
	/* report what was taken; the error shows up at the next call */
	return done ?: ret;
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
	/* is it a UART? the scratch register keeps what is written to it */
	reg_write(s, UART_SCR, 0x5a);
	if (reg_read(s, UART_SCR) != 0x5a) {
		ret = -ENODEV;
		goto err_put;
	}
	lkdser_hw_init(s);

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
	ret = request_irq(s->irq, lkdser_irq, IRQF_SHARED, s->misc.name, s);
	if (ret)
		goto err_ida;
	reg_write(s, UART_IER, UART_IER_RDI);	/* "a byte has arrived" */

	ret = misc_register(&s->misc);	/* last: now userspace can open */
	if (ret)
		goto err_irq;
	dev_info(&pdev->dev, "%s: irq %d\n", s->misc.name, s->irq);
	return 0;

err_irq:
	reg_write(s, UART_IER, 0);
	free_irq(s->irq, s);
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

	/* from here on no file operation touches the registers */
	spin_lock_irq(&s->lock);
	s->dead = true;
	reg_write(s, UART_IER, 0);
	spin_unlock_irq(&s->lock);
	wake_up_all(&s->rx_wq);
	wake_up_all(&s->tx_wq);

	free_irq(s->irq, s);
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
