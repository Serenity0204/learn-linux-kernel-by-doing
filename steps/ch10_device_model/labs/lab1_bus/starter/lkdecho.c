// SPDX-License-Identifier: GPL-2.0
/* A driver for devices of type "echo" on the lkd bus. */
#include "lkdbus.h"

static int lkdecho_probe(struct lkd_device *ldev)
{
	dev_info(&ldev->dev, "lkdecho: probe\n");
	return 0;
}

static void lkdecho_remove(struct lkd_device *ldev)
{
	dev_info(&ldev->dev, "lkdecho: remove\n");
}

static const struct lkd_device_id lkdecho_ids[] = {
	{ .type = "echo" },
	{ }
};
MODULE_ALIAS("lkd:echo");

static struct lkd_driver lkdecho_driver = {
	.id_table = lkdecho_ids,
	.probe = lkdecho_probe,
	.remove = lkdecho_remove,
	.driver = {
		.name = "lkdecho",
	},
};
module_lkd_driver(lkdecho_driver);

MODULE_DESCRIPTION("Driver for echo devices on the lkd bus");
MODULE_LICENSE("GPL");
