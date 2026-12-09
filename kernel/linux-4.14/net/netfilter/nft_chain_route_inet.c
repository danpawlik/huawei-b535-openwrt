/*
 * nft_chain_route_inet.c - `type route hook output` for the nf_tables inet family.
 * B535-4.14 backport. Per-family hook bodies are the ones of net/ipv{4,6}/netfilter/nft_chain_route_ipv{4,6}.c of
 * THIS tree (linux 4.14.280); only the inet dispatcher + chain type registration are new.
 * Upstream later merged this into net/netfilter/nft_chain_route.c (v5.x). GPL-2.0.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/list.h>
#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/netfilter/nfnetlink.h>
#include <linux/netfilter/nf_tables.h>
#include <net/netfilter/nf_tables.h>
#include <net/netfilter/nf_tables_ipv4.h>
#include <net/netfilter/nf_tables_ipv6.h>
#include <net/route.h>
#include <net/ip.h>

static unsigned int nft_route_inet_hook4(void *priv,
					struct sk_buff *skb,
					const struct nf_hook_state *state)
{
	unsigned int ret;
	struct nft_pktinfo pkt;
	u32 mark;
	__be32 saddr, daddr;
	u_int8_t tos;
	const struct iphdr *iph;
	int err;

	/* root is playing with raw sockets. */
	if (skb->len < sizeof(struct iphdr) ||
	    ip_hdrlen(skb) < sizeof(struct iphdr))
		return NF_ACCEPT;

	nft_set_pktinfo_ipv4(&pkt, skb, state);

	mark = skb->mark;
	iph = ip_hdr(skb);
	saddr = iph->saddr;
	daddr = iph->daddr;
	tos = iph->tos;

	ret = nft_do_chain(&pkt, priv);
	if (ret != NF_DROP && ret != NF_STOLEN) {
		iph = ip_hdr(skb);

		if (iph->saddr != saddr ||
		    iph->daddr != daddr ||
		    skb->mark != mark ||
		    iph->tos != tos) {
			err = ip_route_me_harder(state->net, skb, RTN_UNSPEC);
			if (err < 0)
				ret = NF_DROP_ERR(err);
		}
	}
	return ret;
}

static unsigned int nft_route_inet_hook6(void *priv,
					struct sk_buff *skb,
					const struct nf_hook_state *state)
{
	unsigned int ret;
	struct nft_pktinfo pkt;
	struct in6_addr saddr, daddr;
	u_int8_t hop_limit;
	u32 mark, flowlabel;
	int err;

	nft_set_pktinfo_ipv6(&pkt, skb, state);

	/* save source/dest address, mark, hoplimit, flowlabel, priority */
	memcpy(&saddr, &ipv6_hdr(skb)->saddr, sizeof(saddr));
	memcpy(&daddr, &ipv6_hdr(skb)->daddr, sizeof(daddr));
	mark = skb->mark;
	hop_limit = ipv6_hdr(skb)->hop_limit;

	/* flowlabel and prio (includes version, which shouldn't change either */
	flowlabel = *((u32 *)ipv6_hdr(skb));

	ret = nft_do_chain(&pkt, priv);
	if (ret != NF_DROP && ret != NF_STOLEN &&
	    (memcmp(&ipv6_hdr(skb)->saddr, &saddr, sizeof(saddr)) ||
	     memcmp(&ipv6_hdr(skb)->daddr, &daddr, sizeof(daddr)) ||
	     skb->mark != mark ||
	     ipv6_hdr(skb)->hop_limit != hop_limit ||
	     flowlabel != *((u_int32_t *)ipv6_hdr(skb)))) {
		err = ip6_route_me_harder(state->net, skb);
		if (err < 0)
			ret = NF_DROP_ERR(err);
	}

	return ret;
}

static unsigned int nft_route_inet_hook(void *priv, struct sk_buff *skb,
					const struct nf_hook_state *state)
{
	switch (state->pf) {
	case NFPROTO_IPV4:
		return nft_route_inet_hook4(priv, skb, state);
	case NFPROTO_IPV6:
		return nft_route_inet_hook6(priv, skb, state);
	}
	return NF_ACCEPT;
}

static const struct nf_chain_type nft_chain_route_inet = {
	.name		= "route",
	.type		= NFT_CHAIN_T_ROUTE,
	.family		= NFPROTO_INET,
	.owner		= THIS_MODULE,
	.hook_mask	= (1 << NF_INET_LOCAL_OUT),
	.hooks		= {
		[NF_INET_LOCAL_OUT]	= nft_route_inet_hook,
	},
};

static int __init nft_chain_route_inet_init(void)
{
	return nft_register_chain_type(&nft_chain_route_inet);
}

static void __exit nft_chain_route_inet_exit(void)
{
	nft_unregister_chain_type(&nft_chain_route_inet);
}

module_init(nft_chain_route_inet_init);
module_exit(nft_chain_route_inet_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("nf_tables inet route chain (B535 4.14 backport)");
/* family must be the numeric value: __stringify() does not expand the NFPROTO_INET enum (NFPROTO_INET == 1) */
MODULE_ALIAS_NFT_CHAIN(1, "route");
