// SPDX-License-Identifier: GPL-2.0-only
/*
 * The Ethernet of a WebAssembly kernel: frames go to the host and come from
 * it without a queue in between.
 *
 * Transmit is one call with the addresses of the pieces of the frame; the
 * host has read them when the call returns. The host keeps what it has for
 * the kernel and raises the interrupt; the poll function asks for the
 * length of the next frame and lets the host write it into the buffers of
 * an skb.
 *
 * The host is the other end of a connection, or it passes the packets on to
 * the kernel of another pod. Nothing is lost or damaged on the way: checksums
 * are left out in both directions, and a segment of TCP may be as large as an
 * IP packet in both directions, whatever the MTU is (TSO, and the like of
 * LRO).
 */

#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <net/ip.h>
#include <net/tcp.h>
#include <asm/hostdev.h>

/* a piece of a frame; the layout is that of the host */
struct wasm_net_seg {
	__le64 addr;
	__le32 len;
	__le32 pad;
};

#define WASM_NET_NEEDS_CSUM	1	/* from csum_start, stored at csum_offset */
#define WASM_NET_TSO		2	/* more than one segment of TCP */

/*
 * net_open: writes the MAC address and the MTU, 0 or a negative errno
 * (no network). net_tx: the frame in @n pieces. net_rx_len: the length of
 * the next frame for the kernel, 0 if there is none. net_rx: writes that
 * frame into the pieces and drops it.
 */
WASM_HOSTDEV(net_open) int wasm_host_net_open(u8 *mac, u32 *mtu);
WASM_HOSTDEV(net_tx) int wasm_host_net_tx(const struct wasm_net_seg *segs,
		unsigned int n, unsigned int flags, unsigned int csum_start,
		unsigned int csum_offset);
WASM_HOSTDEV(net_rx_len) int wasm_host_net_rx_len(void);
WASM_HOSTDEV(net_rx) int wasm_host_net_rx(const struct wasm_net_seg *segs,
		unsigned int n);

/* the headers of a frame are in the linear part of its skb */
#define WASM_NET_HEAD	128

struct wasm_net {
	struct napi_struct napi;
};

static void wasm_net_seg(struct wasm_net_seg *seg, const void *addr,
			 unsigned int len)
{
	seg->addr = cpu_to_le64((unsigned long)addr);
	seg->len = cpu_to_le32(len);
	seg->pad = 0;
}

static unsigned int wasm_net_segs(struct wasm_net_seg *segs,
				  struct sk_buff *skb)
{
	unsigned int i, n = 0;

	wasm_net_seg(&segs[n++], skb->data, skb_headlen(skb));
	for (i = 0; i < skb_shinfo(skb)->nr_frags; i++) {
		const skb_frag_t *frag = &skb_shinfo(skb)->frags[i];

		wasm_net_seg(&segs[n++], skb_frag_address(frag),
			     skb_frag_size(frag));
	}
	return n;
}

static netdev_tx_t wasm_net_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct wasm_net_seg segs[MAX_SKB_FRAGS + 1];
	unsigned int flags = 0, start = 0, offset = 0;

	if (skb_has_frag_list(skb) && skb_linearize(skb)) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	if (skb->ip_summed == CHECKSUM_PARTIAL) {
		flags |= WASM_NET_NEEDS_CSUM;
		start = skb_checksum_start_offset(skb);
		offset = skb->csum_offset;
	}
	if (skb_is_gso(skb))
		flags |= WASM_NET_TSO;

	wasm_host_net_tx(segs, wasm_net_segs(segs, skb), flags, start, offset);
	dev->stats.tx_packets++;
	dev->stats.tx_bytes += skb->len;
	dev_consume_skb_any(skb);
	return NETDEV_TX_OK;
}

/*
 * A packet of TCP that is larger than the MTU is several segments in one:
 * TCP and a bridge or a tunnel behind it want to know their size.
 */
static void wasm_net_rx_gso(struct sk_buff *skb, const struct net_device *dev)
{
	const struct iphdr *ip = (const struct iphdr *)skb->data;
	const struct tcphdr *th;
	unsigned int hlen;

	if (skb->len <= dev->mtu || skb->protocol != htons(ETH_P_IP) ||
	    ip->protocol != IPPROTO_TCP || ip_is_fragment(ip))
		return;
	hlen = ip->ihl * 4;
	if (hlen < sizeof(*ip) || skb_headlen(skb) < hlen + sizeof(*th))
		return;
	th = (const struct tcphdr *)(skb->data + hlen);
	hlen += th->doff * 4;
	if (hlen >= dev->mtu)
		return;
	skb_shinfo(skb)->gso_size = dev->mtu - hlen;
	skb_shinfo(skb)->gso_segs = DIV_ROUND_UP(skb->len - hlen,
						 dev->mtu - hlen);
	skb_shinfo(skb)->gso_type = SKB_GSO_TCPV4;
}

static int wasm_net_poll(struct napi_struct *napi, int budget)
{
	struct net_device *dev = napi->dev;
	struct wasm_net_seg segs[MAX_SKB_FRAGS + 1];
	int done = 0;

	while (done < budget) {
		int len = wasm_host_net_rx_len();
		struct sk_buff *skb;

		if (len <= 0)
			break;
		if (len <= WASM_NET_HEAD) {
			skb = napi_alloc_skb(napi, len);
			if (skb)
				skb_put(skb, len);
		} else {
			int err;

			skb = alloc_skb_with_frags(NET_IP_ALIGN + WASM_NET_HEAD,
						   len - WASM_NET_HEAD,
						   PAGE_ALLOC_COSTLY_ORDER,
						   &err, GFP_ATOMIC);
			if (skb) {
				skb_reserve(skb, NET_IP_ALIGN);
				skb_put(skb, WASM_NET_HEAD);
				skb->data_len = len - WASM_NET_HEAD;
				skb->len += skb->data_len;
			}
		}
		if (!skb) {
			/* the host drops the frame */
			wasm_host_net_rx(segs, 0);
			dev->stats.rx_dropped++;
			done++;
			continue;
		}
		wasm_host_net_rx(segs, wasm_net_segs(segs, skb));
		skb->protocol = eth_type_trans(skb, dev);
		skb->ip_summed = CHECKSUM_UNNECESSARY;
		wasm_net_rx_gso(skb, dev);
		dev->stats.rx_packets++;
		dev->stats.rx_bytes += len;
		napi_gro_receive(napi, skb);
		done++;
	}
	if (done < budget)
		napi_complete_done(napi, done);
	return done;
}

static irqreturn_t wasm_net_interrupt(int irq, void *data)
{
	struct net_device *dev = data;
	struct wasm_net *net = netdev_priv(dev);

	napi_schedule(&net->napi);
	return IRQ_HANDLED;
}

static int wasm_net_up(struct net_device *dev)
{
	struct wasm_net *net = netdev_priv(dev);

	napi_enable(&net->napi);
	netif_carrier_on(dev);
	netif_start_queue(dev);
	/* what came before */
	napi_schedule(&net->napi);
	return 0;
}

static int wasm_net_down(struct net_device *dev)
{
	struct wasm_net *net = netdev_priv(dev);

	netif_stop_queue(dev);
	netif_carrier_off(dev);
	napi_disable(&net->napi);
	return 0;
}

static const struct net_device_ops wasm_net_ops = {
	.ndo_open = wasm_net_up,
	.ndo_stop = wasm_net_down,
	.ndo_start_xmit = wasm_net_xmit,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_set_mac_address = eth_mac_addr,
};

/* programs ask who they talk to (the diagnostics of MongoDB, ethtool -i) */
static void wasm_net_get_drvinfo(struct net_device *dev,
				 struct ethtool_drvinfo *info)
{
	strscpy(info->driver, "wasm_net", sizeof(info->driver));
	strscpy(info->bus_info, "host", sizeof(info->bus_info));
}

static const char wasm_net_stat_names[][ETH_GSTRING_LEN] = {
	"rx_packets", "tx_packets", "rx_bytes", "tx_bytes", "rx_dropped", "tx_dropped",
};

static int wasm_net_get_sset_count(struct net_device *dev, int sset)
{
	return sset == ETH_SS_STATS ? ARRAY_SIZE(wasm_net_stat_names) : -EOPNOTSUPP;
}

static void wasm_net_get_strings(struct net_device *dev, u32 sset, u8 *data)
{
	if (sset == ETH_SS_STATS)
		memcpy(data, wasm_net_stat_names, sizeof(wasm_net_stat_names));
}

static void wasm_net_get_stats(struct net_device *dev,
			       struct ethtool_stats *stats, u64 *data)
{
	data[0] = dev->stats.rx_packets;
	data[1] = dev->stats.tx_packets;
	data[2] = dev->stats.rx_bytes;
	data[3] = dev->stats.tx_bytes;
	data[4] = dev->stats.rx_dropped;
	data[5] = dev->stats.tx_dropped;
}

static const struct ethtool_ops wasm_net_ethtool_ops = {
	.get_drvinfo		= wasm_net_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_sset_count		= wasm_net_get_sset_count,
	.get_strings		= wasm_net_get_strings,
	.get_ethtool_stats	= wasm_net_get_stats,
};

static int __init wasm_net_init(void)
{
	struct net_device *dev;
	struct wasm_net *net;
	u8 mac[ETH_ALEN];
	u32 mtu = ETH_DATA_LEN;
	int err;

	if (wasm_host_net_open(mac, &mtu) < 0)
		return -ENODEV;

	dev = alloc_etherdev(sizeof(*net));
	if (!dev)
		return -ENOMEM;
	net = netdev_priv(dev);
	dev->netdev_ops = &wasm_net_ops;
	dev->ethtool_ops = &wasm_net_ethtool_ops;
	dev->irq = WASM_IRQ_NET;
	eth_hw_addr_set(dev, mac);
	dev->min_mtu = ETH_MIN_MTU;
	dev->max_mtu = ETH_MAX_MTU;
	dev->mtu = clamp_t(u32, mtu, ETH_MIN_MTU, ETH_MAX_MTU);
	dev->hw_features = NETIF_F_SG | NETIF_F_HW_CSUM | NETIF_F_TSO |
			   NETIF_F_FRAGLIST;
	dev->features = dev->hw_features | NETIF_F_RXCSUM;
	netif_set_tso_max_size(dev, GSO_LEGACY_MAX_SIZE);
	netif_napi_add(dev, &net->napi, wasm_net_poll);

	err = request_irq(dev->irq, wasm_net_interrupt, 0, "net", dev);
	if (!err) {
		err = register_netdev(dev);
		if (err)
			free_irq(dev->irq, dev);
	}
	if (err)
		free_netdev(dev);
	return err;
}
device_initcall(wasm_net_init);

MODULE_DESCRIPTION("Ethernet to the host of a WebAssembly kernel");
MODULE_LICENSE("GPL");
