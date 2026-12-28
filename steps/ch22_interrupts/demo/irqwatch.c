// SPDX-License-Identifier: GPL-2.0
/*
 * Listens on the interrupt line of the PL011 UART of the QEMU "virt" machine.
 * Prints how the line is described and, once, the call chain into a handler.
 */
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>

static int irq;
static atomic_t seen;
static int cookie;	/* any unique address can be a dev_id */

static irqreturn_t watch_handler(int nr, void *dev_id)
{
	if (atomic_inc_return(&seen) == 1) {
		pr_info("irqwatch: in_hardirq=%d irqs_disabled=%d\n",
			!!in_hardirq(), irqs_disabled());
		dump_stack();
	}
	/* It is never ours: the UART driver on the same line handles it. */
	return IRQ_NONE;
}

static int __init irqwatch_init(void)
{
	struct device_node *np;
	struct irq_data *d;

	np = of_find_compatible_node(NULL, NULL, "arm,pl011");
	if (!np)
		return -ENODEV;
	irq = irq_of_parse_and_map(np, 0);
	of_node_put(np);
	d = irq_get_irq_data(irq);
	if (!d)
		return -ENODEV;

	pr_info("irqwatch: irq=%d hwirq=%lu chip=%s domain=%s trigger=%s\n",
		irq, d->hwirq, d->chip->name, d->domain->name,
		irqd_is_level_type(d) ? "level" : "edge");

	return request_irq(irq, watch_handler, IRQF_SHARED, "irqwatch", &cookie);
}

static void __exit irqwatch_exit(void)
{
	free_irq(irq, &cookie);
	pr_info("irqwatch: the handler ran %d times\n", atomic_read(&seen));
}

module_init(irqwatch_init);
module_exit(irqwatch_exit);
MODULE_DESCRIPTION("Watch the interrupt line of the PL011 UART");
MODULE_LICENSE("GPL");
