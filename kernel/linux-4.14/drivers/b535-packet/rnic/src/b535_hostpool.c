#include "delegate173.h"
#include "b535_hostpool.h"

#ifdef B535_HOSTPOOL_USER
#include <stddef.h>
#include "host_skb.h"
#else
#include <linux/skbuff.h>
#include <linux/dma-mapping.h>
#include <linux/errno.h>
#endif

/* Kernel 86 defines g_ipf_ctx. This module only reads it.
 * Pointer identity with the probed platform device, plus regs and status.
 * The zeroed ADS embedded struct device is a different pointer.
 * status non-NULL is the staged resource record, not DMA ownership.
 */
static int b535_ipf_dev_match(struct device *dev)
{
	return dev && dev == g_ipf_ctx.dev && g_ipf_ctx.regs && g_ipf_ctx.status;
}

int b535_hostpool_resource_bound(void)
{
	return g_ipf_ctx.dev && g_ipf_ctx.regs && g_ipf_ctx.status;
}

#define B535_HOSTPOOL_CAP 32

struct b535_hostpool_slot {
	struct sk_buff *skb;
	unsigned int len;
	struct device *dev;
	dma_addr_t dma;
	unsigned int foreign;
	int to_device;
};

static struct b535_hostpool_slot b535_hostpool_slots[B535_HOSTPOOL_CAP];
static unsigned int b535_hostpool_used;
static unsigned int b535_hostpool_mode_sel;
static unsigned int b535_hostpool_maps;
static unsigned int b535_hostpool_unmaps;
static unsigned int b535_hostpool_kfrees;
static unsigned int b535_hostpool_pool_excluded;

int b535_hostpool_select(unsigned int mode)
{
	/* Delegated CONFIG uses the native policy selector, never legacy DMA. */
	if (mode != B535_HOSTPOOL_DATAFLOW_DISABLED &&
	    (mode != B535_HOST_DMA_POLICY || !b535173_delegate_selected() ||
	     b535173_delegate_config()))
		return -EOPNOTSUPP;

	if (mode != B535_HOSTPOOL_DATAFLOW_DISABLED && mode != B535_HOST_DMA_POLICY)
		return -1;
	b535_hostpool_mode_sel = mode;
	return 0;
}

unsigned int b535_hostpool_mode(void)
{
	return b535_hostpool_mode_sel;
}

int b535_hostpool_spe_pools_excluded(void)
{
	return 1;
}

struct device *b535_hostpool_dma_dev(void)
{
	if (!b535_ipf_dev_match(g_ipf_ctx.dev))
		return NULL;
	return g_ipf_ctx.dev;
}

static int b535_hostpool_find(const struct sk_buff *skb)
{
	unsigned int i;

	for (i = 0; i < b535_hostpool_used; i++) {
		if (b535_hostpool_slots[i].skb == skb)
			return (int)i;
	}
	return -1;
}

static void b535_hostpool_remove_at(unsigned int index)
{
	unsigned int i;

	for (i = index + 1; i < b535_hostpool_used; i++)
		b535_hostpool_slots[i - 1] = b535_hostpool_slots[i];
	b535_hostpool_used--;
	__builtin_memset(&b535_hostpool_slots[b535_hostpool_used], 0, sizeof(b535_hostpool_slots[0]));
}

unsigned int b535_hostpool_slots_free(void)
{
	return B535_HOSTPOOL_CAP - b535_hostpool_used;
}

unsigned int b535_hostpool_slots_used(void)
{
	return b535_hostpool_used;
}

struct sk_buff *b535_hostpool_slot_skb(unsigned int index)
{
	if (index >= b535_hostpool_used)
		return NULL;
	return b535_hostpool_slots[index].skb;
}

unsigned int b535_hostpool_slot_len(unsigned int index)
{
	if (index >= b535_hostpool_used)
		return 0;
	return b535_hostpool_slots[index].len;
}

int b535_hostpool_map(struct sk_buff *skb, void *cpu, unsigned int len, int to_device)
{
	struct device *dev;
	dma_addr_t dma;
	struct b535_hostpool_slot *slot;

	if (b535173_delegate_selected())
		return -EOPNOTSUPP;
	if (!skb || !cpu || !len)
		return -EINVAL;
	if (b535_hostpool_mode_sel == B535_HOSTPOOL_UNSELECTED)
		return -EOPNOTSUPP;
	if (b535_hostpool_mode_sel == B535_HOSTPOOL_DATAFLOW_DISABLED)
		return -ENODEV;
	if (skb->spe_own)
		return -EPERM;
	if (b535_hostpool_find(skb) >= 0)
		return -EBUSY;
	if (b535_hostpool_used >= B535_HOSTPOOL_CAP)
		return -ENOSPC;
	dev = b535_hostpool_dma_dev();
	if (!dev)
		return -ENODEV;
	dma = dma_map_single(dev, cpu, len, to_device ? DMA_TO_DEVICE : DMA_FROM_DEVICE);
	if (dma_mapping_error(dev, dma))
		return -EIO;
	slot = &b535_hostpool_slots[b535_hostpool_used++];
	slot->skb = skb;
	slot->len = len;
	slot->dev = dev;
	slot->dma = dma;
	slot->foreign = 0;
	slot->to_device = to_device ? 1 : 0;
	skb->dma = dma;
	skb->b535_spe_reserved_124 = len;
	skb->b535_spe_reserved_bits = 1;
	b535_hostpool_maps++;
	return 0;
}

int b535_hostpool_unmap(struct sk_buff *skb, unsigned int len, int to_device)
{
	int index;
	struct b535_hostpool_slot *slot;

	if (!skb || !len)
		return -EINVAL;
	index = b535_hostpool_find(skb);
	if (index < 0)
		return -ENOENT;
	slot = &b535_hostpool_slots[index];
	if (slot->foreign)
		return -EPERM;
	if (slot->len != len || slot->to_device != (to_device ? 1 : 0))
		return -EINVAL;
	if (!skb->b535_spe_reserved_bits)
		return -EINVAL;
	dma_unmap_single(slot->dev, slot->dma, slot->len,
			 slot->to_device ? DMA_TO_DEVICE : DMA_FROM_DEVICE);
	skb->dma = 0;
	skb->b535_spe_reserved_bits = 0;
	skb->b535_spe_reserved_124 = 0;
	b535_hostpool_unmaps++;
	b535_hostpool_remove_at((unsigned int)index);
	return 0;
}

int b535_hostpool_park_foreign(struct sk_buff *skb)
{
	struct b535_hostpool_slot *slot;

	if (!skb || !skb->spe_own)
		return -EINVAL;
	if (b535_hostpool_find(skb) >= 0)
		return 0;
	if (b535_hostpool_used >= B535_HOSTPOOL_CAP)
		return -ENOSPC;
	slot = &b535_hostpool_slots[b535_hostpool_used++];
	__builtin_memset(slot, 0, sizeof(*slot));
	slot->skb = skb;
	slot->foreign = 1;
	return 0;
}

int b535_hostpool_release(struct sk_buff *skb)
{
	if (!skb)
		return -EINVAL;
	if (b535_hostpool_find(skb) >= 0)
		return -EBUSY;
	if (skb->spe_own || skb->b535_spe_reserved_bits)
		return -EPERM;
	kfree_skb(skb);
	b535_hostpool_kfrees++;
	return 0;
}

unsigned int b535_hostpool_stat_map(void) { return b535_hostpool_maps; }
unsigned int b535_hostpool_stat_unmap(void) { return b535_hostpool_unmaps; }
unsigned int b535_hostpool_stat_kfree(void) { return b535_hostpool_kfrees; }
unsigned int b535_hostpool_stat_pool_excluded(void) { return b535_hostpool_pool_excluded; }

void b535_hostpool_count_pool_excluded(void)
{
	b535_hostpool_pool_excluded++;
}

int b535_hostpool_test_reset(void)
{
	if (b535_hostpool_used)
		return -1;
	b535_hostpool_mode_sel = B535_HOSTPOOL_UNSELECTED;
	b535_hostpool_maps = 0;
	b535_hostpool_unmaps = 0;
	b535_hostpool_kfrees = 0;
	b535_hostpool_pool_excluded = 0;
	return 0;
}
