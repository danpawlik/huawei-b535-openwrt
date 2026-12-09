#ifndef B535_HOSTPOOL_H
#define B535_HOSTPOOL_H

#define B535_HOSTPOOL_UNSELECTED 0u
#define B535_HOSTPOOL_DATAFLOW_DISABLED 1u
/* Explicit host DMA policy. Selection is not device readiness, not DMA
 * ownership, and not an NV enable.
 */
#define B535_HOST_DMA_POLICY 2u

/* Distinct from VOS_OK (0). Unselected is not "dataflow disabled". */
#define B535_HOSTPOOL_UNSUPPORTED 0x505E0001u
#define B535_HOSTPOOL_DATAFLOW 0x505E0002u

#define B535_HOSTPOOL_SLOTS 32u

struct sk_buff;
struct device;

/* Through status, same member order as ipf_ctx_t. IPF_AD_MAX is 2. */
struct b535_ipf_res_view {
	void *regs;
	unsigned int irq;
	struct device *dev;
	void *clk;
	void *bd_phy;
	void *bd_virt;
	void *cd_virt;
	void *cd_phy;
	void *rd_virt;
	void *rd_phy;
	void *ad_phy[2];
	void *ad_virt[2];
	unsigned int ipf_version;
	void *limit_addr;
	unsigned int *memblock_show;
	void *status;
};
extern struct b535_ipf_res_view g_ipf_ctx;

/* Accepts only DATAFLOW_DISABLED or HOST_DMA_POLICY. Any other value leaves
 * the previous mode unchanged and returns -1. Default mode is UNSELECTED.
 * This does not read or invent an NV image.
 */
int b535_hostpool_select(unsigned int mode);
unsigned int b535_hostpool_mode(void);

/* g_ipf_ctx.dev matches, and regs and status are non-NULL.
 * That is resource-bound only. It does not mean this module owns DMA
 * or that the engine is activated.
 */
int b535_hostpool_resource_bound(void);

/* Non-zero when SPE pool allocation must not run. */
int b535_hostpool_spe_pools_excluded(void);

struct device *b535_hostpool_dma_dev(void);

/* 0 mapped and stored. Negative: no map was added and no stored pointer
 * was dropped. -EOPNOTSUPP unselected, -ENODEV dataflow disabled or no
 * IPF platform device, -EBUSY already mapped, -ENOSPC ledger full,
 * -EPERM spe_own buffer, -EINVAL bad args, -EIO dma_mapping_error.
 */
int b535_hostpool_map(struct sk_buff *skb, void *cpu, unsigned int len, int to_device);
int b535_hostpool_unmap(struct sk_buff *skb, unsigned int len, int to_device);
/* 0 freed. Negative: caller still owns skb. Never kfree of a slotted
 * or spe_own buffer.
 */
int b535_hostpool_release(struct sk_buff *skb);
/* Park a spe_own skb the caller already holds. -ENOSPC leaves the array
 * unchanged. Does not dma_map and does not free.
 */
int b535_hostpool_park_foreign(struct sk_buff *skb);

unsigned int b535_hostpool_slots_free(void);
unsigned int b535_hostpool_slots_used(void);
struct sk_buff *b535_hostpool_slot_skb(unsigned int index);
unsigned int b535_hostpool_slot_len(unsigned int index);

unsigned int b535_hostpool_stat_map(void);
unsigned int b535_hostpool_stat_unmap(void);
unsigned int b535_hostpool_stat_kfree(void);
unsigned int b535_hostpool_stat_pool_excluded(void);
void b535_hostpool_count_pool_excluded(void);

/* Test-only. Fails (-1) while any slot is occupied. */
int b535_hostpool_test_reset(void);

#endif
