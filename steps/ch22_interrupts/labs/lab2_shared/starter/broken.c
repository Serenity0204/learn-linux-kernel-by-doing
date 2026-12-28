// SPDX-License-Identifier: GPL-2.0
/* edubroken: another driver for the edu card. Its handler has a bug. */
#include <linux/atomic.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/pci.h>

#define EDU_STATUS	0x20	/* state of the factorial unit */
#define EDU_IRQ_STATUS	0x24	/* why the card interrupts */
#define EDU_IRQ_RAISE	0x60	/* write: set bits in IRQ_STATUS */
#define EDU_IRQ_ACK	0x64	/* write: clear bits in IRQ_STATUS */

struct broken {
	void __iomem *regs;
	atomic_t mine;
};

static irqreturn_t broken_irq(int irq, void *dev_id)
{
	struct broken *b = dev_id;
	u32 status = readl(b->regs + EDU_STATUS) & 0x01;

	if (!status)
		return IRQ_NONE;
	writel(status, b->regs + EDU_IRQ_ACK);
	atomic_inc(&b->mine);
	return IRQ_HANDLED;
}

static ssize_t raise_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct broken *b = dev_get_drvdata(dev);
	u32 bits;
	int ret = kstrtou32(buf, 0, &bits);

	if (ret)
		return ret;
	writel(bits, b->regs + EDU_IRQ_RAISE);
	return count;
}
static DEVICE_ATTR_WO(raise);

static ssize_t mine_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct broken *b = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&b->mine));
}
static DEVICE_ATTR_RO(mine);

static struct attribute *broken_attrs[] = {
	&dev_attr_raise.attr,
	&dev_attr_mine.attr,
	NULL,
};
ATTRIBUTE_GROUPS(broken);

static int broken_probe(struct pci_dev *pdev, const struct pci_device_id *ent)
{
	struct broken *b;
	int ret;

	b = devm_kzalloc(&pdev->dev, sizeof(*b), GFP_KERNEL);
	if (!b)
		return -ENOMEM;
	pci_set_drvdata(pdev, b);
	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	b->regs = pcim_iomap_region(pdev, 0, "edubroken");
	if (IS_ERR(b->regs))
		return PTR_ERR(b->regs);
	writel(~0, b->regs + EDU_IRQ_ACK);
	return request_irq(pdev->irq, broken_irq, IRQF_SHARED, "edubroken", b);
}

static void broken_remove(struct pci_dev *pdev)
{
	struct broken *b = pci_get_drvdata(pdev);

	writel(~0, b->regs + EDU_IRQ_ACK);
	free_irq(pdev->irq, b);
}

static const struct pci_device_id broken_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};

static struct pci_driver broken_driver = {
	.name = "edubroken",
	.id_table = broken_ids,
	.probe = broken_probe,
	.remove = broken_remove,
	.dev_groups = broken_groups,
};
module_pci_driver(broken_driver);

MODULE_DESCRIPTION("An edu driver with a broken interrupt handler");
MODULE_LICENSE("GPL");
