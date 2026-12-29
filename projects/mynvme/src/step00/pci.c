// SPDX-License-Identifier: GPL-2.0
/*
 * mynvme: an NVMe driver written from scratch, for the QEMU controller only.
 * This file: finding the PCI function, probe and remove.
 */
#include <linux/module.h>

#include "mynvme.h"
#include "regs.h"

/* TODO(8): INIT_WORK() for reset_work; disable_work_sync() when probe fails */

static char *inject = "";
module_param(inject, charp, 0444);
MODULE_PARM_DESC(inject, "simulate a fault: gone, noready, badasq, nodb");

bool mynvme_injected(const char *what)
{
	return !strcmp(inject, what);
}

static int mynvme_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct mynvme_ctrl *ctrl;

	ctrl = devm_kzalloc(dev, sizeof(*ctrl), GFP_KERNEL);
	if (!ctrl)
		return -ENOMEM;
	ctrl->pdev = pdev;
	mutex_init(&ctrl->admin_lock);
	pci_set_drvdata(pdev, ctrl);

	/*
	 * TODO(1): enable the device, map BAR0, set the DMA mask, allow bus
	 * mastering; read CAP (with mynvme_read_cap) and VS, work out
	 * ctrl->db_stride. Also fill in mynvme_ids below.
	 */

	/* TODO(3): we will poll, so switch the INTx line off (pci_intx) */

	/*
	 * TODO(2): allocate the admin queue, disable the controller,
	 * initialise the queue, enable the controller. Undo on errors.
	 * pci_set_master() moves to just after the disable.
	 */

	/*
	 * TODO(4): once the controller is enabled, mynvme_identify()
	 * TODO(5): DMA limits and prp_pool early; I/O queues after Identify
	 * TODO(6): number the disk; adding it is the very last step
	 */

	mynvme_debugfs_add(ctrl);
	return 0;
}

static void mynvme_remove(struct pci_dev *pdev)
{
	struct mynvme_ctrl *ctrl = pci_get_drvdata(pdev);

	/* waits for running reads and writes of our files */
	mynvme_debugfs_remove(ctrl);
	/*
	 * TODO(5): delete the I/O queues while the controller still runs
	 * TODO(6): the disk goes first; the tag set after free_irq()
	 */
	/* TODO(2): disable the controller */
	/* TODO(1): undo what probe did and devres does not */
}

static const struct pci_device_id mynvme_ids[] = {
	/* TODO(1): QEMU's NVMe controller, by vendor and device ID */
	{ }
};
MODULE_DEVICE_TABLE(pci, mynvme_ids);

static struct pci_driver mynvme_driver = {
	.name = KBUILD_MODNAME,
	.id_table = mynvme_ids,
	.probe = mynvme_probe,
	.remove = mynvme_remove,
};

static int __init mynvme_init(void)
{
	int ret;

	mynvme_debugfs_init();
	ret = pci_register_driver(&mynvme_driver);
	if (ret)
		mynvme_debugfs_exit();
	return ret;
}
module_init(mynvme_init);

static void __exit mynvme_exit(void)
{
	pci_unregister_driver(&mynvme_driver);
	mynvme_debugfs_exit();
}
module_exit(mynvme_exit);

MODULE_DESCRIPTION("NVMe driver written from scratch, for QEMU");
MODULE_LICENSE("GPL");
