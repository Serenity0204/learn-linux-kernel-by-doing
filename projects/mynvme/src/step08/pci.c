// SPDX-License-Identifier: GPL-2.0
/*
 * mynvme: an NVMe driver written from scratch, for the QEMU controller only.
 * This file: finding the PCI function, probe and remove.
 */
#include <linux/idr.h>
#include <linux/module.h>

#include "mynvme.h"
#include "regs.h"

static char *inject = "";
module_param(inject, charp, 0444);
MODULE_PARM_DESC(inject,
		 "simulate a fault: gone, noready, badasq, nodb, noiodb");

/* numbers the disks: mynvme0n1, mynvme1n1, ... */
static DEFINE_IDA(mynvme_instances);

bool mynvme_injected(const char *what)
{
	return !strcmp(inject, what);
}

static int mynvme_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct mynvme_ctrl *ctrl;
	int ret;

	ctrl = devm_kzalloc(dev, sizeof(*ctrl), GFP_KERNEL);
	if (!ctrl)
		return -ENOMEM;
	ctrl->pdev = pdev;
	mutex_init(&ctrl->admin_lock);
	/* before the first admin command: giving up queues this work */
	INIT_WORK(&ctrl->reset_work, mynvme_reset_work);
	pci_set_drvdata(pdev, ctrl);

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	ctrl->bar = pcim_iomap_region(pdev, 0, KBUILD_MODNAME);
	if (IS_ERR(ctrl->bar))
		return PTR_ERR(ctrl->bar);
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64));
	if (ret)
		return ret;
	/* a PRP list describes any number of pages: no limit per segment */
	dma_set_max_seg_size(dev, UINT_MAX);
	/* a bounce buffer must keep the offset within the page: PRP rules */
	dma_set_min_align_mask(dev, PAGE_SIZE - 1);
	ctrl->prp_pool = dmam_pool_create("mynvme prp", dev, PAGE_SIZE,
					  PAGE_SIZE, 0);
	if (!ctrl->prp_pool)
		return -ENOMEM;

	ctrl->cap = mynvme_read_cap(ctrl);
	if (ctrl->cap == ~0ULL) {
		dev_err(dev, "CAP reads as all ones, is the device gone?\n");
		ret = -ENODEV;
		goto err_master;
	}
	ctrl->vs = readl(ctrl->bar + NVME_REG_VS);
	ctrl->db_stride = 4 << NVME_CAP_STRIDE(ctrl->cap);

	/* we poll for completions: do not let the device pull the INTx line */
	pci_intx(pdev, 0);

	ret = mynvme_queue_alloc(ctrl, &ctrl->admin, 0, MYNVME_AQ_DEPTH);
	if (ret)
		goto err_master;
	/* firmware or a crashed kernel may have left the controller running */
	ret = mynvme_ctrl_disable(ctrl);
	if (ret)
		goto err_master;
	/*
	 * Only now: a controller left enabled could otherwise go on writing
	 * to addresses that the previous owner gave it.
	 */
	pci_set_master(pdev);
	mynvme_queue_init(&ctrl->admin);
	ret = mynvme_ctrl_enable(ctrl);
	if (ret)
		goto err_disable;

	ret = mynvme_identify(ctrl);
	if (ret)
		goto err_disable;
	ret = ida_alloc(&mynvme_instances, GFP_KERNEL);
	if (ret < 0)
		goto err_disable;
	ctrl->instance = ret;
	ret = mynvme_setup_io_queues(ctrl);
	if (ret)
		goto err_instance;

	mynvme_debugfs_add(ctrl);
	/* last: from here on the block layer sends requests */
	ret = mynvme_disk_add(ctrl);
	if (ret)
		goto err_queues;
	return 0;

err_queues:
	mynvme_debugfs_remove(ctrl);
	mynvme_remove_io_queues(ctrl);
err_instance:
	ida_free(&mynvme_instances, ctrl->instance);
err_disable:
	/* ctrl is freed after we return: the work must be gone */
	disable_work_sync(&ctrl->reset_work);
	mynvme_ctrl_disable(ctrl);
err_master:
	/* the device must not do DMA once devres starts to free memory */
	pci_clear_master(pdev);
	pci_intx(pdev, 1);
	return ret;
}

static void mynvme_remove(struct pci_dev *pdev)
{
	struct mynvme_ctrl *ctrl = pci_get_drvdata(pdev);

	/* waits for running reads and writes of our files */
	mynvme_debugfs_remove(ctrl);
	/*
	 * First the disk: del_gendisk() waits for the requests in flight, and
	 * that needs a working controller and interrupt.
	 */
	mynvme_disk_remove(ctrl);
	mynvme_remove_io_queues(ctrl);
	/* after free_irq(): the handler looks up requests in the tag set */
	blk_mq_free_tag_set(&ctrl->tagset);
	ida_free(&mynvme_instances, ctrl->instance);
	mynvme_ctrl_disable(ctrl);
	/*
	 * Even if the controller did not stop: no more DMA from here on,
	 * because devres frees the queue memory after we return.
	 */
	pci_clear_master(pdev);
	pci_intx(pdev, 1);
}

static const struct pci_device_id mynvme_ids[] = {
	/*
	 * Only QEMU's controller. No class match: insmod on a real machine
	 * must not take over the disk the system runs from.
	 */
	{ PCI_DEVICE(PCI_VENDOR_ID_REDHAT, 0x0010) },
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
