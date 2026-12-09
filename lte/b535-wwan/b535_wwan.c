// SPDX-License-Identifier: GPL-2.0
/*
 * B535 LTE data path for the own 4.14 kernel (replaces the stubbed ADS/RNIC
 * DMA paths). Raw-IP netdev "wwan0":
 *   DL: own AD rings programmed into PSAM ADQ0/1, IPF CH1 RD ring polled.
 *   UL: BDs written into the IPF CH0 BD ring (shared DDR), freed on RPTR.
 * Polling only (IPF/PSAM AP IRQs stay disabled). Control: /proc/b535_wwan.
 * Hardware layout verified on the device 05.12.2026 (ipf ver 0x31333061).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/netdevice.h>
#include <linux/if_arp.h>
#include <linux/ip.h>
#include <linux/skbuff.h>
#include <linux/dma-mapping.h>
#include <linux/hrtimer.h>
#include <asm/unaligned.h>

struct mem_ctrl {
	void *sram_virt_addr;
	void *sram_phy_addr;
	unsigned int sram_mem_size;
	void *sddr_virt_addr;
	void *sddr_phy_addr;
	unsigned int sddr_mem_size;
};
extern struct mem_ctrl g_mem_ctrl;
extern bool b535_ipf_resources_ready(void);
extern bool b535_psam_resources_ready(void);
extern int b535_ipf164_prepare(struct platform_device *pdev);
extern int b535_psam164_prepare(struct platform_device *pdev);
extern int b535_ipf164_resources(struct device **dev, void __iomem **regs);
extern int b535_psam164_resources(void __iomem **regs);

#define IPF_PHYS	0x91003000
#define PSAM_PHYS	0x91040000
#define SDDR_PHYS	0xa6180000UL
#define SDDR_SIZE	0x380000UL

/* IPF registers */
#define IPF_CH_EN	0x008
#define IPF_VERSION	0x020
#define IPF_PKT_LEN	0x048
#define CH0_BDQ_BADDR	0x108
#define CH0_BDQ_SIZE	0x10c
#define CH0_BDQ_WPTR	0x110
#define CH0_BDQ_RPTR	0x114
#define CH0_DQ_DEPTH	0x138
#define CH1_RDQ_BADDR	0x170
#define CH1_RDQ_SIZE	0x174
#define CH1_RDQ_WPTR	0x178
#define CH1_RDQ_RPTR	0x17c
#define CH1_DQ_DEPTH	0x188
/* PSAM registers */
#define ADQ_CTRL	0x284
static const u32 adq_base[2] = { 0x290, 0x2a0 };
static const u32 adq_wptr[2] = { 0x298, 0x2a8 };
static const u32 adq_rptr[2] = { 0x29c, 0x2ac };

#define BD_COUNT	64
#define RD_COUNT	64
#define AD_COUNT	128
#define DESC_SIZE	24
#define AD_POST		96	/* buffers kept posted per queue */
#define BUF_SIZE	2048
#define HEADROOM	64
#define COOKIE_MAGIC	0xb5350000u

struct dlslot {
	struct sk_buff *skb;
	dma_addr_t dma;
	u8 posted;
};

struct ulslot {
	struct sk_buff *skb;
	dma_addr_t dma;
};

static struct {
	struct device *dev;
	void __iomem *ipf, *psam;
	void __iomem *bdq, *rdq;
	u32 *ad[2];
	dma_addr_t ad_dma[2];
	struct dlslot dl[2][AD_COUNT];
	struct ulslot ul[BD_COUNT];
	u32 ul_w, ul_free_idx;
	struct net_device *ndev;
	struct napi_struct napi;
	struct hrtimer timer;
	spinlock_t tx_lock;
	int started, fault, tx_ok;
	u8 rab;
	u32 ad_start[2];
	u64 rx_pkts, rx_drop_usr, rx_drop_res, rx_drop_cd, rx_bad_cookie, rx_nomem;
	u64 tx_pkts, tx_busy, tx_drop, ad_recycled, rx_noout;
	u32 stale_rd_run;
	u16 last_res, last_usr, last_attr;
	u32 rab_seen;
} w;

static DEFINE_MUTEX(wlock);
static int prepare_rc = -EAGAIN;

/* ------------------------------------------------------------------ */
static struct platform_device *find_engine(const char *compat, resource_size_t addr)
{
	struct device_node *np;
	struct platform_device *found = NULL;

	for_each_compatible_node(np, NULL, compat) {
		struct platform_device *pd;
		struct resource *r;

		if (!of_device_is_available(np))
			continue;
		pd = of_find_device_by_node(np);
		if (!pd)
			continue;
		r = platform_get_resource(pd, IORESOURCE_MEM, 0);
		if (r && r->start == addr && !found) {
			found = pd;
			continue;
		}
		put_device(&pd->dev);
	}
	return found;
}

static int do_prepare(void)
{
	struct platform_device *ipf, *psam;
	int r = 0;

	ipf = find_engine("hisilicon,ipf_balong_app", IPF_PHYS);
	psam = find_engine("hisilicon,psam_balong_app", PSAM_PHYS);
	if (!ipf || !psam) {
		r = -ENODEV;
		goto out;
	}
	if (!b535_ipf_resources_ready())
		r = b535_ipf164_prepare(ipf);
	if (!r && !b535_psam_resources_ready())
		r = b535_psam164_prepare(psam);
	if (!r)
		r = b535_ipf164_resources(&w.dev, &w.ipf);
	if (!r)
		r = b535_psam164_resources(&w.psam);
out:
	if (psam)
		put_device(&psam->dev);
	if (ipf)
		put_device(&ipf->dev);
	return r;
}

static void __iomem *sddr(u32 phys, u32 len)
{
	if (!g_mem_ctrl.sddr_virt_addr ||
	    (unsigned long)g_mem_ctrl.sddr_phy_addr != SDDR_PHYS ||
	    g_mem_ctrl.sddr_mem_size != SDDR_SIZE ||
	    phys < SDDR_PHYS || phys + len > SDDR_PHYS + SDDR_SIZE)
		return NULL;
	return (void __iomem *)((unsigned long)g_mem_ctrl.sddr_virt_addr + (phys - SDDR_PHYS));
}

/* Terminal: close DL engines; buffers stay allocated (hardware may hold them). */
static void contain(int reason)
{
	if (!w.fault)
		w.fault = reason;
	w.started = 0;
	w.tx_ok = 0;
	writel(readl(w.ipf + IPF_CH_EN) & ~2u, w.ipf + IPF_CH_EN);
	writel(readl(w.psam + ADQ_CTRL) & ~3u, w.psam + ADQ_CTRL);
	(void)readl(w.psam + ADQ_CTRL);
	if (w.ndev)
		netif_carrier_off(w.ndev);
	pr_err("b535_wwan: contained reason=%d\n", reason);
}


/* DL CD ring (shared DDR): CP source chain per RD; AP must clear and advance RPTR. */
static void __iomem *cd_ring, *cd_rptr_reg;

#define CD_RD32(off)		readl(cd_ring + (off))
#define CD_WR16(off, v)		writew((v), cd_ring + (off))
#define CD_WR32(off, v)		writel((v), cd_ring + (off))
#define CD_RPTR_RD()		readl(cd_rptr_reg)
#define CD_RPTR_WR(v)		writel((v), cd_rptr_reg)
#define CD_RMB()		dma_rmb()
#define CD_WMB()		dma_wmb()
#include "b535_cd.h"

static struct cd_state cd;

/* Fault-23 diagnostics (read-only); why codes are documented in b535_cd.h. */
#define CD_HIST		8
static struct { u32 start, count; unsigned long t; } cd_hist[CD_HIST];
static u32 cd_hist_n;
static u64 rab_changes;
static unsigned long rab_change_t;

static int cd_release(u32 input, u32 rd_len)
{
	u32 count, old_rptr = cd.rptr;
	u64 old_skips = cd.wrap_skips;
	int r = cd_release_core(&cd, input, rd_len, &count);

	if (r)
		return r;
	if (cd.wrap_skips != old_skips && cd.wrap_skips <= 16)
		pr_info("b535_wwan: CD wrap skip tail=%u..%u kept, chain=0..%u len=%u (#%llu)\n",
			old_rptr, CD_COUNT - 1, count - 1, rd_len, cd.wrap_skips);
	cd_hist[cd_hist_n % CD_HIST].start = (input - CD_PHYS) / 8;
	cd_hist[cd_hist_n % CD_HIST].count = count;
	cd_hist[cd_hist_n % CD_HIST].t = jiffies;
	cd_hist_n++;
	return 0;
}

static void cd_diag_entry(const char *tag, u32 idx)
{
	idx %= CD_COUNT;
	pr_err("b535_wwan: diag %s cd[%u]=%08x %08x\n", tag, idx,
	       readl(cd_ring + idx * 8), readl(cd_ring + idx * 8 + 4));
}

/* One-shot read-only dump after containment has stopped the AP DMA engines. */
static void cd_diag_dump(int r, u32 input, const u8 *rd, u32 rp, u32 depth)
{
	static bool dumped;
	u32 start, ahead, behind, k, idx, gap_read, gap_nz = 0, last = 0, repeat = 0;

	if (dumped)
		return;
	dumped = true;
	pr_err("b535_wwan: diag r=%d why=%u local=%u shared_at_check=%u shared_now=%u rd[%u]=%*ph\n",
	       r, cd.why, cd.rptr, cd.why >= 2 ? cd.shared : ~0u,
	       readl(cd_rptr_reg), rp, DESC_SIZE, rd);
	pr_err("b535_wwan: diag chains=%llu straddle=%llu end_exact=%llu wrap_skips=%llu max_count=%u last_ms=%u rab_changes=%llu rab_change_ms=%u\n",
	       cd.chains, cd.straddle, cd.end_exact, cd.wrap_skips, cd.max_count,
	       cd_hist_n ? jiffies_to_msecs(jiffies - cd_hist[(cd_hist_n - 1) % CD_HIST].t) : ~0u,
	       rab_changes, rab_changes ? jiffies_to_msecs(jiffies - rab_change_t) : ~0u);
	for (k = 0; k < CD_HIST && k < cd_hist_n; k++) {
		idx = (cd_hist_n - 1 - k) % CD_HIST;
		pr_err("b535_wwan: diag hist-%u start=%u count=%u age_ms=%u\n", k,
		       cd_hist[idx].start, cd_hist[idx].count, jiffies_to_msecs(jiffies - cd_hist[idx].t));
	}
	if (cd.why == 3 || cd.why == 5)
		pr_err("b535_wwan: diag %s cd[%u] expect=%08x %08x now=%08x %08x\n",
		       cd.why == 3 ? "reread" : "tail", cd.idx, cd.old0, cd.old1, cd.new0, cd.new1);
	if (cd.why == 6)
		pr_err("b535_wwan: diag chain_len_sum=%u rd_len=%u\n", cd.len_sum, cd.rd_len);

	if (input >= CD_PHYS && input < CD_PHYS + CD_COUNT * 8 && !((input - CD_PHYS) & 7)) {
		start = (input - CD_PHYS) / 8;
		ahead = (start + CD_COUNT - cd.rptr) % CD_COUNT;
		behind = (cd.rptr + CD_COUNT - start) % CD_COUNT;
		if (cd_hist_n) {
			idx = (cd_hist_n - 1) % CD_HIST;
			repeat = (start + CD_COUNT - cd_hist[idx].start) % CD_COUNT < cd_hist[idx].count;
		}
		/* Bound the fault-path reads. A large gap is only sampled. */
		gap_read = min_t(u32, ahead, 16);
		for (k = 0; k < gap_read; k++) {
			idx = (cd.rptr + k) % CD_COUNT;
			if (readl(cd_ring + idx * 8) | readl(cd_ring + idx * 8 + 4))
				gap_nz++;
		}
		pr_err("b535_wwan: diag start=%u ahead=%u behind=%u tail=%u gap_read=%u gap_nonzero=%u repeat_last=%u\n",
		       start, ahead, behind, CD_COUNT - cd.rptr, gap_read, gap_nz, repeat);
		/* Normally zeroed by us on release. Nonzero: rewritten by the CP, or a
		 * wrap-skip tail slot that is deliberately left as found. */
		cd_diag_entry("prev", cd.rptr + CD_COUNT - 2);
		cd_diag_entry("prev", cd.rptr + CD_COUNT - 1);
		for (k = 0; k < gap_read; k++)
			cd_diag_entry("gap", cd.rptr + k);
		/* The chain the RD points at, up to the terminator (attr==1) or 16. */
		for (k = 0; k < 16 && !last; k++) {
			idx = (start + k) % CD_COUNT;
			last = (readl(cd_ring + idx * 8) & 0xffff) == 1;
			cd_diag_entry("chain", idx);
		}
		cd_diag_entry("after", start + k);
	} else {
		pr_err("b535_wwan: diag in=%08x outside CD ring\n", input);
	}

	/* RD ring as seen now; pending RDs behind the failing one (not consumed). */
	pr_err("b535_wwan: diag rdq hw_w=%u hw_r=%u depth_reg=%08x depth_local=%u\n",
	       readl(w.ipf + CH1_RDQ_WPTR), readl(w.ipf + CH1_RDQ_RPTR),
	       readl(w.ipf + CH1_DQ_DEPTH), depth);
	for (k = 1; k < depth && k <= 8; k++) {
		u8 nrd[DESC_SIZE];
		u32 nin;

		memcpy_fromio(nrd, w.rdq + ((rp + k) % RD_COUNT) * DESC_SIZE, DESC_SIZE);
		nin = get_unaligned_le32(nrd + 4);
		pr_err("b535_wwan: diag rd+%u attr=%04x in=%08x%s out=%08x usr=%04x cookie=%08x\n", k,
		       nrd[0] | nrd[1] << 8, nin, nin == CD_PHYS + cd.rptr * 8 ? "(=local)" : "",
		       get_unaligned_le32(nrd + 8), nrd[14] | nrd[15] << 8, get_unaligned_le32(nrd + 20));
	}
}

/* ------------------------------------------------------------------ */
/* DL */
static int dl_alloc(int q, int i)
{
	struct dlslot *s = &w.dl[q][i];
	struct sk_buff *skb = netdev_alloc_skb(w.ndev, BUF_SIZE + HEADROOM);

	if (!skb)
		return -ENOMEM;
	skb_reserve(skb, HEADROOM);
	s->dma = dma_map_single(w.dev, skb->data, BUF_SIZE, DMA_FROM_DEVICE);
	if (dma_mapping_error(w.dev, s->dma)) {
		dev_kfree_skb_any(skb);
		return -EIO;
	}
	s->skb = skb;
	return 0;
}

/* Keep the ring full (WPTR up to RPTR-1). The ring position owns its slot.
 * A slot still marked posted at WPTR was fetched by PSAM a full ring ago but
 * no RD came back (hardware dropped it): the buffer is still ours and mapped,
 * so it is simply re-posted. No buffer is ever freed while hardware may hold it. */
static void dl_refill(int q)
{
	u32 wp = readl(w.psam + adq_wptr[q]), rp = readl(w.psam + adq_rptr[q]);
	u32 free;

	if (wp >= AD_COUNT || rp >= AD_COUNT) {
		contain(20);
		return;
	}
	free = (AD_COUNT + rp - wp - 1) % AD_COUNT;
	while (free) {
		struct dlslot *s = &w.dl[q][wp];

		if (s->posted) {
			/* PSAM fetched (free - 1) ADs after this one without returning it.
			 * Only a slot far older than the prefetch cache depth is lost. */
			if (free - 1 < 32)
				break;
			w.ad_recycled++;
			dma_sync_single_for_device(w.dev, s->dma, BUF_SIZE, DMA_FROM_DEVICE);
		} else if (!s->skb && dl_alloc(q, wp)) {
			w.rx_nomem++;
			break;
		}
		w.ad[q][wp * 2] = (u32)s->dma;
		w.ad[q][wp * 2 + 1] = COOKIE_MAGIC | (q << 8) | wp;
		s->posted = 1;
		free--;
		wp = (wp + 1) % AD_COUNT;
	}
	dma_wmb();
	writel(wp, w.psam + adq_wptr[q]);
}

static struct dlslot *dl_find(u32 cookie, u32 outptr)
{
	u32 q = (cookie >> 8) & 0xff, i = cookie & 0xff;

	if ((cookie & 0xffff0000u) != COOKIE_MAGIC || q > 1 || i >= AD_COUNT)
		return NULL;
	if (!w.dl[q][i].posted || !w.dl[q][i].skb || (u32)w.dl[q][i].dma != outptr)
		return NULL;
	return &w.dl[q][i];
}

static int dl_poll(int budget)
{
	u32 rp = readl(w.ipf + CH1_RDQ_RPTR);
	u32 depth = (readl(w.ipf + CH1_DQ_DEPTH) >> 16) & 0x3ff;
	int done = 0;

	if (rp >= RD_COUNT || depth > RD_COUNT) {
		contain(21);
		return 0;
	}
	while (depth && done < budget) {
		u8 rd[DESC_SIZE];
		u16 attr, len, res, usr;
		u32 outptr, cookie;
		struct dlslot *s;
		struct sk_buff *skb;

		dma_rmb();
		memcpy_fromio(rd, w.rdq + rp * DESC_SIZE, DESC_SIZE);
		attr = rd[0] | rd[1] << 8;
		len = rd[2] | rd[3] << 8;
		outptr = get_unaligned_le32(rd + 8);
		res = rd[12] | rd[13] << 8;
		usr = rd[14] | rd[15] << 8;
		cookie = get_unaligned_le32(rd + 20);
		w.last_attr = attr;
		w.last_res = res;
		w.last_usr = usr;

		if (attr & 8) {
			int r = cd_release(get_unaligned_le32(rd + 4), len);

			if (r) {
				w.rx_drop_cd++;
				pr_err("b535_wwan: CD release %d attr=%04x in=%08x cd_rptr=%u shared=%u\n", r,
				       attr, get_unaligned_le32(rd + 4), cd.rptr, readl(cd_rptr_reg));
				contain(23);
				cd_diag_dump(r, get_unaligned_le32(rd + 4), rd, rp, depth);
				return done;
			}
		}
		/* mode 0 (attr 0x38/0x39): data at out, in = CD chain.
		 * mode 1 (attr 0x32/0x33, no CD): out = 0, data placed at in. */
		if (!outptr && !(attr & 8)) {
			outptr = get_unaligned_le32(rd + 4);
			w.rx_noout++;
		}
		s = dl_find(cookie, outptr);
		if (!s) {
			const u32 stock_start = 0xade00000u;
			const u32 stock_end = 0xadf10000u;
			bool stock_range = outptr >= stock_start && outptr < stock_end &&
					   len && len <= stock_end - outptr;

			w.rx_bad_cookie++;
			/* Skip only a bounded run in the reserved stock DMA pool. */
			if (!stock_range || ++w.stale_rd_run > 64) {
				pr_err("b535_wwan: RX ownership fault: pool=%u streak=%u total=%llu rd=%u depth=%u cookie=%08x out=%08x in=%08x len=%u attr=%04x res=%04x usr=%04x\n",
				       stock_range, w.stale_rd_run, w.rx_bad_cookie, rp, depth,
				       cookie, outptr, get_unaligned_le32(rd + 4), len, attr, res, usr);
				contain(22);
				return done;
			}
			if (w.rx_bad_cookie <= 32)
				pr_info("b535_wwan: skipped stock RD len=%u out=%08x\n", len, outptr);
			rp = (rp + 1) % RD_COUNT;
			dma_wmb();
			writel(rp, w.ipf + CH1_RDQ_RPTR);
			depth--;
			done++;
			continue;
		}
		w.stale_rd_run = 0;
		dma_unmap_single(w.dev, s->dma, BUF_SIZE, DMA_FROM_DEVICE);
		skb = s->skb;
		s->skb = NULL;
		s->posted = 0;
		if ((usr & 0xff) >= 5 && (usr & 0xff) <= 15) {
			if (w.rab_seen && w.rab_seen != (usr & 0xff)) {
				rab_changes++;	/* diagnostics only */
				rab_change_t = jiffies;
			}
			w.rab_seen = usr & 0xff;
		}

		if (!len || len > BUF_SIZE || (usr >> 8)) {
			w.rx_drop_usr++;
			dev_kfree_skb_any(skb);
		} else if (res & 0x7c00) {
			w.rx_drop_res++;
			dev_kfree_skb_any(skb);
		} else {
			skb_put(skb, len);
			switch (skb->data[0] >> 4) {
			case 4:
				skb->protocol = htons(ETH_P_IP);
				break;
			case 6:
				skb->protocol = htons(ETH_P_IPV6);
				break;
			default:
				skb->protocol = 0;
			}
			if (!skb->protocol) {
				w.rx_drop_res++;
				dev_kfree_skb_any(skb);
			} else {
				skb->dev = w.ndev;
				skb_reset_mac_header(skb);
				skb_reset_network_header(skb);
				w.ndev->stats.rx_packets++;
				w.ndev->stats.rx_bytes += len;
				w.rx_pkts++;
				napi_gro_receive(&w.napi, skb);
			}
		}
		rp = (rp + 1) % RD_COUNT;
		dma_wmb();
		writel(rp, w.ipf + CH1_RDQ_RPTR);
		depth--;
		done++;
	}
	return done;
}

/* ------------------------------------------------------------------ */
/* UL */
static void ul_reclaim(void)
{
	u32 rp = readl(w.ipf + CH0_BDQ_RPTR) & 0x3ff;

	if (rp >= BD_COUNT)
		return;
	while (w.ul_free_idx != rp) {
		struct ulslot *s = &w.ul[w.ul_free_idx];

		if (s->skb) {
			dma_unmap_single(w.dev, s->dma, s->skb->len, DMA_TO_DEVICE);
			dev_kfree_skb_any(s->skb);
			s->skb = NULL;
		}
		w.ul_free_idx = (w.ul_free_idx + 1) % BD_COUNT;
	}
}

static netdev_tx_t wwan_xmit(struct sk_buff *skb, struct net_device *ndev)
{
	unsigned long flags;
	struct ulslot *s;
	dma_addr_t dma;
	u8 bd[DESC_SIZE];
	u32 next;

	if (!w.tx_ok || !w.started || skb->len < 20 || skb->len > 1500 || skb_linearize(skb)) {
		w.tx_drop++;
		ndev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	spin_lock_irqsave(&w.tx_lock, flags);
	ul_reclaim();
	next = (w.ul_w + 1) % BD_COUNT;
	if (next == w.ul_free_idx) {
		w.tx_busy++;
		netif_stop_queue(ndev);
		spin_unlock_irqrestore(&w.tx_lock, flags);
		return NETDEV_TX_BUSY;
	}
	dma = dma_map_single(w.dev, skb->data, skb->len, DMA_TO_DEVICE);
	if (dma_mapping_error(w.dev, dma)) {
		spin_unlock_irqrestore(&w.tx_lock, flags);
		w.tx_drop++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	s = &w.ul[w.ul_w];
	s->skb = skb;
	s->dma = dma;
	memset(bd, 0, sizeof(bd));
	/* attr: int off, mode FILTERANDTRANS(0), filter chain head modem0 */
	bd[2] = skb->len & 0xff;
	bd[3] = skb->len >> 8;
	put_unaligned_le32((u32)dma, bd + 4);
	bd[14] = w.rab & 0x0f;	/* usr1: modem0, pkt type IP, RAB */
	memcpy_toio(w.bdq + w.ul_w * DESC_SIZE, bd, DESC_SIZE);
	w.ul_w = next;
	wmb();
	writel(w.ul_w, w.ipf + CH0_BDQ_WPTR);
	w.tx_pkts++;
	ndev->stats.tx_packets++;
	ndev->stats.tx_bytes += skb->len;
	spin_unlock_irqrestore(&w.tx_lock, flags);
	return NETDEV_TX_OK;
}

/* ------------------------------------------------------------------ */
static int wwan_napi(struct napi_struct *napi, int budget)
{
	unsigned long flags;
	int done = 0;

	if (w.started) {
		done = dl_poll(budget);
		if (w.started) {
			dl_refill(0);
			dl_refill(1);
		}
	}
	spin_lock_irqsave(&w.tx_lock, flags);
	ul_reclaim();
	if (netif_queue_stopped(w.ndev) && (w.ul_w + 1) % BD_COUNT != w.ul_free_idx)
		netif_wake_queue(w.ndev);
	spin_unlock_irqrestore(&w.tx_lock, flags);
	if (done < budget)
		napi_complete_done(napi, done);
	return done;
}

static enum hrtimer_restart wwan_tick(struct hrtimer *t)
{
	napi_schedule(&w.napi);
	if (!w.started && w.ul_w == w.ul_free_idx)
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, ms_to_ktime(2));
	return HRTIMER_RESTART;
}

static int wwan_open(struct net_device *ndev)
{
	netif_start_queue(ndev);
	return 0;
}

static int wwan_stop(struct net_device *ndev)
{
	netif_stop_queue(ndev);
	return 0;
}

static const struct net_device_ops wwan_ops = {
	.ndo_open = wwan_open,
	.ndo_stop = wwan_stop,
	.ndo_start_xmit = wwan_xmit,
};

static void wwan_setup(struct net_device *ndev)
{
	ndev->netdev_ops = &wwan_ops;
	ndev->type = ARPHRD_NONE;
	ndev->flags = IFF_POINTOPOINT | IFF_NOARP;
	ndev->mtu = 1500;
	ndev->min_mtu = 576;
	ndev->max_mtu = 1500;
	ndev->hard_header_len = 0;
	ndev->addr_len = 0;
	ndev->tx_queue_len = 500;
	ndev->needs_free_netdev = false;
}

/* ------------------------------------------------------------------ */
static int do_start(unsigned int rab)
{
	int q, i, r;
	u32 ctrl;

	if (w.started || w.fault)
		return -EALREADY;
	if (rab < 5 || rab > 15)
		return -EINVAL;
	if (prepare_rc)
		return -EAGAIN;
	/* Sanity: the exact layout seen on the device. */
	if (readl(w.ipf + IPF_VERSION) != 0x31333061 ||
	    readl(w.ipf + CH1_RDQ_BADDR) != 0xa640be00 ||
	    readl(w.ipf + CH1_RDQ_SIZE) != RD_COUNT - 1 ||
	    readl(w.ipf + CH0_BDQ_BADDR) != 0xa640ec00 ||
	    readl(w.ipf + CH0_BDQ_SIZE) != BD_COUNT - 1)
		return -ENODEV;
	if (readl(w.ipf + IPF_CH_EN) & 2)
		return -EBUSY;	/* DL already open by someone */
	if (((readl(w.ipf + IPF_PKT_LEN) >> 16) & 0x3fff) > BUF_SIZE)
		return -ERANGE;
	/* Stale stock ADs (PSAM prefetch) DMA into the stock DL pool: it must be
	 * reserved no-map in our DT (region@ade00000), never live kernel memory. */
	if (pfn_valid(0xade20000 >> PAGE_SHIFT) || pfn_valid(0xadf08000 >> PAGE_SHIFT))
		return -EXDEV;
	ctrl = readl(w.psam + ADQ_CTRL);
	if (ctrl & 3)
		return -EBUSY;
	if ((ctrl & 0x3c) != 0x28)
		return -EPROTONOSUPPORT;	/* ADQ size selectors != 128 entries */
	for (q = 0; q < 2; q++)
		if (readl(w.psam + adq_rptr[q]) >= AD_COUNT)
			return -ESTALE;
	w.bdq = sddr(0xa640ec00, BD_COUNT * DESC_SIZE);
	w.rdq = sddr(0xa640be00, RD_COUNT * DESC_SIZE);
	if (!w.bdq || !w.rdq)
		return -ENXIO;
	cd_ring = sddr(CD_PHYS, CD_COUNT * 8);
	cd_rptr_reg = sddr(CD_RPTR_PHYS, 4);
	if (!cd_ring || !cd_rptr_reg)
		return -ENXIO;
	cd.rptr = readl(cd_rptr_reg);
	if (cd.rptr >= CD_COUNT)
		return -ERANGE;

	w.ndev = alloc_netdev(0, "wwan%d", NET_NAME_UNKNOWN, wwan_setup);
	if (!w.ndev)
		return -ENOMEM;
	netif_napi_add(w.ndev, &w.napi, wwan_napi, 64);
	r = register_netdev(w.ndev);
	if (r)
		return r;	/* netdev leaked on purpose: start is one-shot */

	for (q = 0; q < 2; q++) {
		w.ad[q] = dma_alloc_coherent(w.dev, AD_COUNT * 8, &w.ad_dma[q], GFP_KERNEL);
		if (!w.ad[q])
			return -ENOMEM;
		memset(w.ad[q], 0, AD_COUNT * 8);
		for (i = 0; i < AD_COUNT; i++) {
			r = dl_alloc(q, i);
			if (r)
				return r;
		}
	}
	spin_lock_init(&w.tx_lock);
	w.rab = rab;
	/* UL ring: continue at the hardware cursors. */
	w.ul_w = readl(w.ipf + CH0_BDQ_WPTR) & 0x3ff;
	w.ul_free_idx = readl(w.ipf + CH0_BDQ_RPTR) & 0x3ff;
	if (w.ul_w >= BD_COUNT || w.ul_free_idx != w.ul_w)
		return -EBUSY;

	/* DL: replace stock AD rings (closed, RPTR 0) with ours, then post. */
	for (q = 0; q < 2; q++) {
		u32 rp;

		writel((u32)w.ad_dma[q], w.psam + adq_base[q]);
		rp = readl(w.psam + adq_rptr[q]);	/* empty ring: WPTR = RPTR */
		writel(rp, w.psam + adq_wptr[q]);
		w.ad_start[q] = rp;
		if (readl(w.psam + adq_base[q]) != (u32)w.ad_dma[q] ||
		    readl(w.psam + adq_wptr[q]) != rp || rp >= AD_COUNT) {
			contain(10);
			return -EIO;
		}
	}
	/* Drain anything already sitting in the DL RD ring: must be empty. */
	if ((readl(w.ipf + CH1_DQ_DEPTH) >> 16) & 0x3ff) {
		contain(11);
		return -EBUSY;
	}
	w.started = 1;
	dl_refill(0);
	dl_refill(1);
	if (!w.started)
		return -EIO;
	napi_enable(&w.napi);
	hrtimer_init(&w.timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	w.timer.function = wwan_tick;
	wmb();
	writel(ctrl | 2, w.psam + ADQ_CTRL);
	writel(readl(w.ipf + IPF_CH_EN) | 2, w.ipf + IPF_CH_EN);
	netif_carrier_on(w.ndev);
	w.tx_ok = 1;
	hrtimer_start(&w.timer, ms_to_ktime(2), HRTIMER_MODE_REL);
	pr_info("b535_wwan: started %s rab=%u ad0=%pad ad1=%pad\n", w.ndev->name, rab,
		&w.ad_dma[0], &w.ad_dma[1]);
	return 0;
}

/* ------------------------------------------------------------------ */
static char *outbuf;
static int outlen;

static int status_fmt(char *b)
{
	int n = 0;

	n += scnprintf(b + n, PAGE_SIZE - n,
		       "prepare_rc=%d started=%d fault=%d rab=%u rab_seen=%u cd_rptr=%u cd_released=%llu cd_chains=%llu\n"
		       "rx=%llu drop_usr=%llu drop_res=%llu drop_cd=%llu bad_cookie=%llu nomem=%llu\n"
		       "noout=%llu recycled=%llu tx=%llu busy=%llu drop=%llu last_attr=%04x last_res=%04x last_usr=%04x\n",
		       prepare_rc, w.started, w.fault, w.rab, w.rab_seen, cd.rptr, cd.released, cd.chains,
		       w.rx_pkts, w.rx_drop_usr, w.rx_drop_res, w.rx_drop_cd, w.rx_bad_cookie, w.rx_nomem,
		       w.rx_noout, w.ad_recycled, w.tx_pkts, w.tx_busy, w.tx_drop, w.last_attr, w.last_res, w.last_usr);
	if (w.ipf && w.psam)
		n += scnprintf(b + n, PAGE_SIZE - n,
			       "ipf ch_en=%08x bd w=%u r=%u depth0=%08x rd w=%u r=%u depth1=%08x\n"
			       "psam ctrl=%08x ad0 b=%08x w=%u r=%u ad1 b=%08x w=%u r=%u\n",
			       readl(w.ipf + IPF_CH_EN), readl(w.ipf + CH0_BDQ_WPTR),
			       readl(w.ipf + CH0_BDQ_RPTR), readl(w.ipf + CH0_DQ_DEPTH),
			       readl(w.ipf + CH1_RDQ_WPTR), readl(w.ipf + CH1_RDQ_RPTR),
			       readl(w.ipf + CH1_DQ_DEPTH), readl(w.psam + ADQ_CTRL),
			       readl(w.psam + adq_base[0]), readl(w.psam + adq_wptr[0]),
			       readl(w.psam + adq_rptr[0]), readl(w.psam + adq_base[1]),
			       readl(w.psam + adq_wptr[1]), readl(w.psam + adq_rptr[1]));
	/* Appended last so existing parsers of the lines above keep working. */
	n += scnprintf(b + n, PAGE_SIZE - n,
		       "cd wrap_skips=%llu skipped_slots=%llu straddle=%llu end_exact=%llu max_count=%u last_why=%u"
		       " len_mismatch=%llu last_len_sum=%u last_rd_len=%u\n",
		       cd.wrap_skips, cd.skipped_slots, cd.straddle, cd.end_exact, cd.max_count, cd.why,
		       cd.len_mismatch, cd.len_sum, cd.rd_len);
	return n;
}

static ssize_t proc_write(struct file *f, const char __user *ubuf, size_t n, loff_t *pos)
{
	char cmd[64];
	unsigned int v;
	int r;

	if (n >= sizeof(cmd))
		return -EINVAL;
	if (copy_from_user(cmd, ubuf, n))
		return -EFAULT;
	cmd[n] = 0;
	strim(cmd);
	mutex_lock(&wlock);
	if (!strcmp(cmd, "prepare"))
		r = prepare_rc = do_prepare();
	else if (sscanf(cmd, "start %u", &v) == 1)
		r = do_start(v);
	else if (!strcmp(cmd, "stop")) {
		if (w.ipf && w.psam)
			contain(99);
		r = 0;
	} else if (!strcmp(cmd, "oldrings")) {
		/* Dump stock AD rings (in our lowmem) to learn the stale target range. */
		static const u32 oldb[2] = { 0xae1e8000, 0xae21d000 };
		int q, i, k = 0;
		u32 lo = ~0u, hi = 0;

		for (q = 0; q < 2; q++) {
			u32 *p32;

			if (!pfn_valid(oldb[q] >> PAGE_SHIFT))
				continue;
			p32 = phys_to_virt(oldb[q]);
			for (i = 0; i < AD_COUNT; i++) {
				u32 d = p32[i * 2], c = p32[i * 2 + 1];

				if (d >= 0xa6c00000 && d < 0xaf600000) {
					lo = min(lo, min(d, c));
					hi = max(hi, max(d, c));
					k++;
				}
			}
			pr_info("b535_wwan: oldring%d [0]=%08x %08x [64]=%08x %08x [127]=%08x %08x\n", q,
				p32[0], p32[1], p32[128], p32[129], p32[254], p32[255]);
		}
		pr_info("b535_wwan: oldrings plausible=%d range=%08x..%08x\n", k, lo, hi);
		r = 0;
	} else if (sscanf(cmd, "rab %u", &v) == 1 && v >= 5 && v <= 15) {
		w.rab = v;
		r = 0;
	} else
		r = -EINVAL;
	mutex_unlock(&wlock);
	return r ? r : n;
}

/* outbuf/outlen are shared by all readers: serialise fill and copy-out. */
static ssize_t proc_read(struct file *f, char __user *ubuf, size_t n, loff_t *pos)
{
	ssize_t r;

	mutex_lock(&wlock);
	if (!*pos)
		outlen = status_fmt(outbuf);
	r = simple_read_from_buffer(ubuf, n, pos, outbuf, outlen);
	mutex_unlock(&wlock);
	return r;
}

static const struct file_operations proc_fops = {
	.owner = THIS_MODULE,
	.write = proc_write,
	.read = proc_read,
};

static int __init wwan_init(void)
{
	outbuf = kzalloc(PAGE_SIZE, GFP_KERNEL);
	if (!outbuf)
		return -ENOMEM;
	if (!proc_create("b535_wwan", 0600, NULL, &proc_fops)) {
		kfree(outbuf);
		return -ENOMEM;
	}
	return 0;
}
module_init(wwan_init);
/* No module_exit: once started, hardware may hold our buffers until cold reset. */

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 LTE raw-IP data path (IPF/PSAM polling)");
