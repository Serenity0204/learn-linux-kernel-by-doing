// SPDX-License-Identifier: GPL-2.0
/* lkdnet: two network cards, lkd0 and lkd1, joined by a cable that exists only in memory. */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>

#define RING_SIZE	32	/* descriptors; a power of two */
#define WAKE_SPACE	(RING_SIZE / 4)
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

static unsigned int ring_used(struct lkd_priv *p)
{
	/* acquire: whoever moved an index has finished with the slot */
	return smp_load_acquire(&p->head) - smp_load_acquire(&p->tail);
}

/* "hardware": interrupt the receiving card, if it has its interrupt enabled */
static void lkd_raise_irq(struct lkd_priv *p)
{
	/* publish the descriptor before looking at the enable bit */
	smp_mb();
	if (test_and_clear_bit(LKD_IRQ_ENABLED, &p->flags))
		hrtimer_start(&p->irq, us_to_ktime(irq_delay_us),
			      HRTIMER_MODE_REL);
}

/* the interrupt handler: runs in hard interrupt context, with the line now masked */
static enum hrtimer_restart lkd_irq(struct hrtimer *t)
{
	struct lkd_priv *p = container_of(t, struct lkd_priv, irq);

	p->irqs++;
	napi_schedule(&p->napi);
	return HRTIMER_NORESTART;
}

/* no free slot: stop the queue; the peer's poll wakes it */
static void lkd_maybe_stop(struct lkd_priv *p)
{
	if (ring_used(p) < RING_SIZE)
		return;
	p->tx_stops++;
	netif_stop_queue(p->dev);
	/* stop, then look again; pairs with the barrier in lkd_poll() */
	smp_mb();
	if (ring_used(p) <= RING_SIZE - WAKE_SPACE)
		netif_wake_queue(p->dev);
}

static netdev_tx_t lkd_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct lkd_priv *p = netdev_priv(dev);
	unsigned int head = p->head;

	if (!READ_ONCE(p->peer->up)) {
		/* no link: the frame is lost */
		dev_core_stats_tx_dropped_inc(dev);
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	if (WARN_ON_ONCE(ring_used(p) == RING_SIZE)) {
		netif_stop_queue(dev);
		return NETDEV_TX_BUSY;
	}

	p->ring[head % RING_SIZE] = skb;
	skb_tx_timestamp(skb);
	/* release: the peer sees the pointer before it sees the new head */
	smp_store_release(&p->head, head + 1);

	lkd_maybe_stop(p);

	lkd_raise_irq(p->peer);
	return NETDEV_TX_OK;
}

/* take one frame off the peer's ring: copy it ("DMA"), then complete the send */
static void lkd_receive_one(struct lkd_priv *p, struct sk_buff *tx)
{
	struct net_device *peer = p->peer->dev;
	unsigned int len = tx->len;
	struct sk_buff *skb;

	skb = napi_alloc_skb(&p->napi, len);
	if (skb) {
		/* copies linear and paged data, and fills in a partial checksum */
		skb_copy_and_csum_dev(tx, skb_put(skb, len));
		skb->protocol = eth_type_trans(skb, p->dev);
		dev_sw_netstats_rx_add(p->dev, len);
		napi_gro_receive(&p->napi, skb);
	} else {
		dev_core_stats_rx_dropped_inc(p->dev);
	}

	dev_sw_netstats_tx_add(peer, 1, len);
	dev_consume_skb_any(tx);
}

static int lkd_poll(struct napi_struct *napi, int budget)
{
	struct lkd_priv *p = container_of(napi, struct lkd_priv, napi);
	struct lkd_priv *tx = p->peer;
	int done = 0;

	p->polls++;
	while (done < budget && ring_used(tx)) {
		unsigned int tail = tx->tail;

		lkd_receive_one(p, tx->ring[tail % RING_SIZE]);
		smp_store_release(&tx->tail, tail + 1);	/* the slot is free */
		done++;
	}
	if (done == budget)
		p->full_polls++;

	/* new tail first; pairs with the one after netif_stop_queue() */
	smp_mb();
	if (netif_queue_stopped(tx->dev) && READ_ONCE(tx->up) &&
	    ring_used(tx) <= RING_SIZE - WAKE_SPACE) {
		tx->tx_wakes++;
		netif_wake_queue(tx->dev);
	}

	if (done < budget && napi_complete_done(napi, done)) {
		set_bit(LKD_IRQ_ENABLED, &p->flags);
		/* enable first, then look: pairs with lkd_raise_irq() */
		smp_mb__after_atomic();
		/* a frame that arrived while the line was masked raised nothing */
		if (ring_used(tx))
			lkd_raise_irq(p);
	}
	return done;
}

static int lkd_open(struct net_device *dev)
{
	struct lkd_priv *p = netdev_priv(dev);

	napi_enable(&p->napi);
	set_bit(LKD_IRQ_ENABLED, &p->flags);
	WRITE_ONCE(p->up, true);
	netif_start_queue(dev);
	/* frames queued before the last "down" may still fill the ring */
	lkd_maybe_stop(p);
	return 0;
}

static int lkd_stop(struct net_device *dev)
{
	struct lkd_priv *p = netdev_priv(dev);
	struct lkd_priv *tx = p->peer;

	netif_stop_queue(dev);
	WRITE_ONCE(p->up, false);
	synchronize_net();	/* no ndo_start_xmit() of the peer still sends to us */

	napi_disable(&p->napi);
	clear_bit(LKD_IRQ_ENABLED, &p->flags);
	hrtimer_cancel(&p->irq);

	/* frames the peer queued for us: free them, or they stay there forever */
	while (ring_used(tx)) {
		dev_kfree_skb_any(tx->ring[tx->tail % RING_SIZE]);
		dev_core_stats_tx_dropped_inc(tx->dev);
		/* release: the slot may be filled again */
		smp_store_release(&tx->tail, tx->tail + 1);
	}
	if (READ_ONCE(tx->up))
		netif_wake_queue(tx->dev);
	return 0;
}

static const struct net_device_ops lkd_netdev_ops = {
	.ndo_open		= lkd_open,
	.ndo_stop		= lkd_stop,
	.ndo_start_xmit		= lkd_start_xmit,
	.ndo_set_mac_address	= eth_mac_addr,
	.ndo_validate_addr	= eth_validate_addr,
};

static const char lkd_stat_names[][ETH_GSTRING_LEN] = {
	"irqs", "polls", "full_polls", "tx_stops", "tx_wakes",
};

static void lkd_get_drvinfo(struct net_device *dev, struct ethtool_drvinfo *info)
{
	strscpy(info->driver, "lkdnet", sizeof(info->driver));
}

static void lkd_get_ringparam(struct net_device *dev, struct ethtool_ringparam *r,
			      struct kernel_ethtool_ringparam *kr,
			      struct netlink_ext_ack *extack)
{
	r->tx_max_pending = RING_SIZE;
	r->tx_pending = RING_SIZE;
}

static int lkd_get_sset_count(struct net_device *dev, int sset)
{
	return sset == ETH_SS_STATS ? ARRAY_SIZE(lkd_stat_names) : -EOPNOTSUPP;
}

static void lkd_get_strings(struct net_device *dev, u32 sset, u8 *data)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(lkd_stat_names); i++)
		ethtool_puts(&data, lkd_stat_names[i]);
}

static void lkd_get_ethtool_stats(struct net_device *dev,
				  struct ethtool_stats *stats, u64 *data)
{
	struct lkd_priv *p = netdev_priv(dev);

	data[0] = READ_ONCE(p->irqs);
	data[1] = READ_ONCE(p->polls);
	data[2] = READ_ONCE(p->full_polls);
	data[3] = READ_ONCE(p->tx_stops);
	data[4] = READ_ONCE(p->tx_wakes);
}

static const struct ethtool_ops lkd_ethtool_ops = {
	.get_drvinfo		= lkd_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_ringparam		= lkd_get_ringparam,
	.get_sset_count		= lkd_get_sset_count,
	.get_strings		= lkd_get_strings,
	.get_ethtool_stats	= lkd_get_ethtool_stats,
};

static void lkd_setup(struct net_device *dev)
{
	ether_setup(dev);
	dev->netdev_ops = &lkd_netdev_ops;
	dev->ethtool_ops = &lkd_ethtool_ops;
	/* "the card" takes scattered data and computes checksums */
	dev->features |= NETIF_F_SG | NETIF_F_HW_CSUM;
	dev->hw_features |= NETIF_F_SG | NETIF_F_HW_CSUM;
	dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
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
