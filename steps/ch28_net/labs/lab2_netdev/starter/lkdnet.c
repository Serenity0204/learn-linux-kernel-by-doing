// SPDX-License-Identifier: GPL-2.0
/* lkdnet: two network cards, lkd0 and lkd1, joined by a cable that exists only in memory. */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>

#define RING_SIZE	32	/* descriptors; a power of two */
#define WAKE_SPACE	(RING_SIZE / 4)	/* TODO(2): wake when this much is free */
#define BUDGET		16	/* NAPI weight */

static unsigned int irq_delay_us = 100;
module_param(irq_delay_us, uint, 0644);
MODULE_PARM_DESC(irq_delay_us, "time from 'frame sent' to the receive interrupt");

#define LKD_IRQ_ENABLED	0	/* bit in priv->flags */

struct lkd_priv {
	struct net_device *dev;
	struct lkd_priv *peer;
	struct napi_struct napi;
	struct hrtimer irq;		/* stands for the card's interrupt line */
	unsigned long flags;
	bool up;

	/*
	 * Transmit ring of this card. head: written only by our ndo_start_xmit().
	 * tail: written only by the peer, which "DMAs" the frames across.
	 */
	struct sk_buff *ring[RING_SIZE];
	unsigned int head;
	unsigned int tail;

	u64 irqs, polls, full_polls;	/* receive side */
	u64 tx_stops, tx_wakes;		/* transmit side */
};

static struct lkd_priv *cards[2];

/*
 * TODO(1): how many descriptors are in use? head and tail are touched by two
 * CPUs at once: publish with smp_store_release(), read with smp_load_acquire().
 */

/* "hardware": interrupt the receiving card, if it has its interrupt enabled */
static void __maybe_unused lkd_raise_irq(struct lkd_priv *p)
{
	smp_mb();	/* the new descriptor first, then look at the enable bit */
	if (test_and_clear_bit(LKD_IRQ_ENABLED, &p->flags))
		hrtimer_start(&p->irq, us_to_ktime(irq_delay_us),
			      HRTIMER_MODE_REL);
}

/* the interrupt handler: runs in hard interrupt context, with the line now masked */
static enum hrtimer_restart lkd_irq(struct hrtimer *t)
{
	/* TODO(1): ask the kernel to poll this card */
	/* TODO(3): count the interrupt */
	return HRTIMER_NORESTART;
}

static netdev_tx_t lkd_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	/*
	 * TODO(1): put skb on this card's ring and lkd_raise_irq() the peer.
	 * TODO(2): stop the queue when the ring is full.
	 * For now every frame is thrown away.
	 */
	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

static int lkd_poll(struct napi_struct *napi, int budget)
{
	/*
	 * TODO(1): take frames off the peer's ring, at most "budget" of them.
	 * For each: copy it into an skb of our own (napi_alloc_skb(),
	 * skb_copy_and_csum_dev()), hand that to napi_gro_receive(), and free
	 * the sender's skb. If you did less than the budget, finish:
	 * napi_complete_done(), enable the interrupt, look at the ring again.
	 * TODO(2): wake the sender's queue when there is room again.
	 * TODO(3): counters.
	 */
	napi_complete_done(napi, 0);
	return 0;
}

static int lkd_open(struct net_device *dev)
{
	struct lkd_priv *p = netdev_priv(dev);

	napi_enable(&p->napi);
	set_bit(LKD_IRQ_ENABLED, &p->flags);
	WRITE_ONCE(p->up, true);
	netif_start_queue(dev);
	/* TODO(2): is there room on the ring? */
	return 0;
}

static int lkd_stop(struct net_device *dev)
{
	struct lkd_priv *p = netdev_priv(dev);

	netif_stop_queue(dev);
	WRITE_ONCE(p->up, false);
	napi_disable(&p->napi);
	clear_bit(LKD_IRQ_ENABLED, &p->flags);
	hrtimer_cancel(&p->irq);
	/*
	 * TODO(4): the peer may still be sending to us right now, and frames
	 * it has queued for us are still on its ring. And is its queue stopped?
	 */
	return 0;
}

static const struct net_device_ops lkd_netdev_ops = {
	.ndo_open		= lkd_open,
	.ndo_stop		= lkd_stop,
	.ndo_start_xmit		= lkd_start_xmit,
	.ndo_set_mac_address	= eth_mac_addr,
	.ndo_validate_addr	= eth_validate_addr,
};

/* TODO(3): struct ethtool_ops: driver name, ring size, statistics */

static void lkd_setup(struct net_device *dev)
{
	ether_setup(dev);
	dev->netdev_ops = &lkd_netdev_ops;
	/* "the card" takes scattered data and computes checksums */
	dev->features |= NETIF_F_SG | NETIF_F_HW_CSUM;
	dev->hw_features |= NETIF_F_SG | NETIF_F_HW_CSUM;
	/* TODO(3): packet and byte counters (NETDEV_PCPU_STAT_TSTATS) */
	eth_hw_addr_random(dev);
}

static int __init lkdnet_init(void)
{
	struct net_device *dev;
	int i, err;

	for (i = 0; i < 2; i++) {
		dev = alloc_netdev(sizeof(struct lkd_priv), "lkd%d",
				   NET_NAME_ENUM, lkd_setup);
		if (!dev) {
			err = -ENOMEM;
			goto free;
		}
		cards[i] = netdev_priv(dev);
		cards[i]->dev = dev;
		hrtimer_setup(&cards[i]->irq, lkd_irq, CLOCK_MONOTONIC,
			      HRTIMER_MODE_REL);
		netif_napi_add_weight(dev, &cards[i]->napi, lkd_poll, BUDGET);
	}
	cards[0]->peer = cards[1];
	cards[1]->peer = cards[0];

	err = register_netdev(cards[0]->dev);
	if (err)
		goto free;
	err = register_netdev(cards[1]->dev);
	if (err)
		goto unregister;
	return 0;

unregister:
	unregister_netdev(cards[0]->dev);
free:
	for (i = 0; i < 2; i++)
		if (cards[i])
			free_netdev(cards[i]->dev);
	return err;
}

static void __exit lkdnet_exit(void)
{
	LIST_HEAD(list);

	/*
	 * Each card's poll uses the other one (ring, queue, statistics), so both
	 * must be closed before anything of either is freed: one batch does that.
	 */
	rtnl_lock();
	unregister_netdevice_queue(cards[0]->dev, &list);
	unregister_netdevice_queue(cards[1]->dev, &list);
	unregister_netdevice_many(&list);
	rtnl_unlock();
	free_netdev(cards[0]->dev);
	free_netdev(cards[1]->dev);
}

module_init(lkdnet_init);
module_exit(lkdnet_exit);
MODULE_DESCRIPTION("Two virtual network cards with NAPI (lab 28/2)");
MODULE_LICENSE("GPL");
