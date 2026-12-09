/*
 * nft_nat_inet.c - NAT chain type + redir/masq expressions for the nf_tables inet family.
 * B535-4.14 backport of the semantics added upstream in v5.2, built from the ip/ip6 modules of this 4.14.280 tree. GPL-2.0.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/skbuff.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/netfilter/nf_tables.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_nat.h>
#include <net/netfilter/nf_nat_core.h>
#include <net/netfilter/nf_nat_l3proto.h>
#include <net/netfilter/nf_nat_redirect.h>
#include <net/netfilter/nf_tables.h>
#include <net/netfilter/nf_tables_ipv4.h>
#include <net/netfilter/nf_tables_ipv6.h>
#include <net/netfilter/nft_redir.h>
#include <net/netfilter/nft_masq.h>
#include <net/netfilter/ipv4/nf_nat_masquerade.h>
#include <net/netfilter/ipv6/nf_nat_masquerade.h>

/* ---- nat chain type ---- */
static unsigned int nft_nat_inet_do_chain(void *priv, struct sk_buff *skb,
					  const struct nf_hook_state *state,
					  struct nf_conn *ct)
{
	struct nft_pktinfo pkt;

	switch (state->pf) {
	case NFPROTO_IPV4:
		nft_set_pktinfo_ipv4(&pkt, skb, state);
		break;
	case NFPROTO_IPV6:
		nft_set_pktinfo_ipv6(&pkt, skb, state);
		break;
	default:
		return NF_ACCEPT;
	}
	return nft_do_chain(&pkt, priv);
}

#define NFT_NAT_INET_HOOK(name)							\
static unsigned int nft_nat_inet_##name(void *priv, struct sk_buff *skb,	\
					const struct nf_hook_state *state)	\
{										\
	switch (state->pf) {							\
	case NFPROTO_IPV4:							\
		return nf_nat_ipv4_##name(priv, skb, state, nft_nat_inet_do_chain);\
	case NFPROTO_IPV6:							\
		return nf_nat_ipv6_##name(priv, skb, state, nft_nat_inet_do_chain);\
	}									\
	return NF_ACCEPT;							\
}
NFT_NAT_INET_HOOK(in)
NFT_NAT_INET_HOOK(out)
NFT_NAT_INET_HOOK(local_fn)
NFT_NAT_INET_HOOK(fn)

static const struct nf_chain_type nft_chain_nat_inet = {
	.name		= "nat",
	.type		= NFT_CHAIN_T_NAT,
	.family		= NFPROTO_INET,
	.owner		= THIS_MODULE,
	.hook_mask	= (1 << NF_INET_PRE_ROUTING) |
			  (1 << NF_INET_POST_ROUTING) |
			  (1 << NF_INET_LOCAL_OUT) |
			  (1 << NF_INET_LOCAL_IN),
	.hooks		= {
		[NF_INET_PRE_ROUTING]	= nft_nat_inet_in,
		[NF_INET_POST_ROUTING]	= nft_nat_inet_out,
		[NF_INET_LOCAL_OUT]	= nft_nat_inet_local_fn,
		[NF_INET_LOCAL_IN]	= nft_nat_inet_fn,
	},
};

/* ---- redir ---- */
static void nft_redir_inet_eval(const struct nft_expr *expr,
				struct nft_regs *regs,
				const struct nft_pktinfo *pkt)
{
	struct nft_redir *priv = nft_expr_priv(expr);

	switch (nft_pf(pkt)) {
	case NFPROTO_IPV4: {
		struct nf_nat_ipv4_multi_range_compat mr;

		memset(&mr, 0, sizeof(mr));
		if (priv->sreg_proto_min) {
			mr.range[0].min.all = (__force __be16)nft_reg_load16(
				&regs->data[priv->sreg_proto_min]);
			mr.range[0].max.all = (__force __be16)nft_reg_load16(
				&regs->data[priv->sreg_proto_max]);
			mr.range[0].flags |= NF_NAT_RANGE_PROTO_SPECIFIED;
		}
		mr.range[0].flags |= priv->flags;
		regs->verdict.code = nf_nat_redirect_ipv4(pkt->skb, &mr, nft_hook(pkt));
		break;
	}
	case NFPROTO_IPV6: {
		struct nf_nat_range range;

		memset(&range, 0, sizeof(range));
		if (priv->sreg_proto_min) {
			range.min_proto.all = (__force __be16)nft_reg_load16(
				&regs->data[priv->sreg_proto_min]);
			range.max_proto.all = (__force __be16)nft_reg_load16(
				&regs->data[priv->sreg_proto_max]);
			range.flags |= NF_NAT_RANGE_PROTO_SPECIFIED;
		}
		range.flags |= priv->flags;
		regs->verdict.code = nf_nat_redirect_ipv6(pkt->skb, &range, nft_hook(pkt));
		break;
	}
	default:
		regs->verdict.code = NFT_BREAK;
	}
}

static void nft_redir_inet_destroy(const struct nft_ctx *ctx, const struct nft_expr *expr)
{
	nf_ct_netns_put(ctx->net, NFPROTO_INET);
}

static struct nft_expr_type nft_redir_inet_type;
static const struct nft_expr_ops nft_redir_inet_ops = {
	.type		= &nft_redir_inet_type,
	.size		= NFT_EXPR_SIZE(sizeof(struct nft_redir)),
	.eval		= nft_redir_inet_eval,
	.init		= nft_redir_init,
	.destroy	= nft_redir_inet_destroy,
	.dump		= nft_redir_dump,
	.validate	= nft_redir_validate,
};

static struct nft_expr_type nft_redir_inet_type __read_mostly = {
	.family		= NFPROTO_INET,
	.name		= "redir",
	.ops		= &nft_redir_inet_ops,
	.policy		= nft_redir_policy,
	.maxattr	= NFTA_REDIR_MAX,
	.owner		= THIS_MODULE,
};

/* ---- masq ---- */
static void nft_masq_inet_eval(const struct nft_expr *expr,
			       struct nft_regs *regs,
			       const struct nft_pktinfo *pkt)
{
	struct nft_masq *priv = nft_expr_priv(expr);
	struct nf_nat_range range;

	memset(&range, 0, sizeof(range));
	range.flags = priv->flags;
	if (priv->sreg_proto_min) {
		range.min_proto.all = (__force __be16)nft_reg_load16(
			&regs->data[priv->sreg_proto_min]);
		range.max_proto.all = (__force __be16)nft_reg_load16(
			&regs->data[priv->sreg_proto_max]);
	}
	switch (nft_pf(pkt)) {
	case NFPROTO_IPV4:
		regs->verdict.code = nf_nat_masquerade_ipv4(pkt->skb, nft_hook(pkt),
							    &range, nft_out(pkt));
		break;
	case NFPROTO_IPV6:
		regs->verdict.code = nf_nat_masquerade_ipv6(pkt->skb, &range, nft_out(pkt));
		break;
	default:
		regs->verdict.code = NFT_BREAK;
	}
}

static void nft_masq_inet_destroy(const struct nft_ctx *ctx, const struct nft_expr *expr)
{
	nf_ct_netns_put(ctx->net, NFPROTO_INET);
}

static struct nft_expr_type nft_masq_inet_type;
static const struct nft_expr_ops nft_masq_inet_ops = {
	.type		= &nft_masq_inet_type,
	.size		= NFT_EXPR_SIZE(sizeof(struct nft_masq)),
	.eval		= nft_masq_inet_eval,
	.init		= nft_masq_init,
	.destroy	= nft_masq_inet_destroy,
	.dump		= nft_masq_dump,
	.validate	= nft_masq_validate,
};

static struct nft_expr_type nft_masq_inet_type __read_mostly = {
	.family		= NFPROTO_INET,
	.name		= "masq",
	.ops		= &nft_masq_inet_ops,
	.policy		= nft_masq_policy,
	.maxattr	= NFTA_MASQ_MAX,
	.owner		= THIS_MODULE,
};

static int __init nft_nat_inet_init(void)
{
	int err;

	err = nf_nat_masquerade_ipv4_register_notifier();
	if (err < 0)
		return err;
	err = nf_nat_masquerade_ipv6_register_notifier();
	if (err < 0)
		goto err_notifier4;
	err = nft_register_chain_type(&nft_chain_nat_inet);
	if (err < 0)
		goto err_notifier6;
	err = nft_register_expr(&nft_redir_inet_type);
	if (err < 0)
		goto err_chain;
	err = nft_register_expr(&nft_masq_inet_type);
	if (err < 0)
		goto err_redir;
	return 0;
err_redir:
	nft_unregister_expr(&nft_redir_inet_type);
err_chain:
	nft_unregister_chain_type(&nft_chain_nat_inet);
err_notifier6:
	nf_nat_masquerade_ipv6_unregister_notifier();
err_notifier4:
	nf_nat_masquerade_ipv4_unregister_notifier();
	return err;
}

static void __exit nft_nat_inet_exit(void)
{
	nft_unregister_expr(&nft_masq_inet_type);
	nft_unregister_expr(&nft_redir_inet_type);
	nft_unregister_chain_type(&nft_chain_nat_inet);
	nf_nat_masquerade_ipv6_unregister_notifier();
	nf_nat_masquerade_ipv4_unregister_notifier();
}

module_init(nft_nat_inet_init);
module_exit(nft_nat_inet_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("nf_tables inet nat chain + redir/masq (B535 4.14 backport)");
/* numeric family on purpose: __stringify() does not expand the NFPROTO_INET enum (NFPROTO_INET == 1) */
MODULE_ALIAS_NFT_CHAIN(1, "nat");
MODULE_ALIAS_NFT_AF_EXPR(1, "redir");
MODULE_ALIAS_NFT_AF_EXPR(1, "masq");
