#ifdef B535_GATE_HOST
struct mem_ctrl {
	void *sram_virt_addr;
	void *sram_phy_addr;
	unsigned int sram_mem_size;
	void *sddr_virt_addr;
	void *sddr_phy_addr;
	unsigned int sddr_mem_size;
};
struct mem_ctrl g_mem_ctrl;
#else
#include <bsp_s_memory.h>
#endif

#define B535_SDDR_PHYS 0xa6180000UL
#define B535_SDDR_SIZE 0x380000UL
#define B535_IPF_OFF   0x28b800UL
#define B535_IPF_LEN   0x10000UL

int b535_shm_published(void)
{
	if (!g_mem_ctrl.sddr_virt_addr || !g_mem_ctrl.sddr_phy_addr)
		return 0;
	if ((unsigned long)g_mem_ctrl.sddr_phy_addr != B535_SDDR_PHYS)
		return 0;
	if (g_mem_ctrl.sddr_mem_size != B535_SDDR_SIZE)
		return 0;
	return 1;
}

int b535_shm_span_ok(unsigned long virt, unsigned long len)
{
	unsigned long base;
	unsigned long off;
	unsigned long size;

	if (!b535_shm_published() || !len)
		return 0;
	base = (unsigned long)g_mem_ctrl.sddr_virt_addr;
	if (virt < base)
		return 0;
	size = g_mem_ctrl.sddr_mem_size;
	off = virt - base;
	if (off >= size || len > size - off)
		return 0;
	return 1;
}

int b535_ipf_slot_ok(unsigned long virt, unsigned long len)
{
	unsigned long slot;
	unsigned long off;

	if (!b535_shm_span_ok(virt, len))
		return 0;
	slot = (unsigned long)g_mem_ctrl.sddr_virt_addr + B535_IPF_OFF;
	if (virt < slot)
		return 0;
	off = virt - slot;
	if (off >= B535_IPF_LEN || len > B535_IPF_LEN - off)
		return 0;
	return 1;
}

int b535_phys_span_ok(unsigned long phys, unsigned long len)
{
	unsigned long off;

	if (!b535_shm_published() || !len)
		return 0;
	if (phys < B535_SDDR_PHYS)
		return 0;
	off = phys - B535_SDDR_PHYS;
	if (off >= B535_SDDR_SIZE || len > B535_SDDR_SIZE - off)
		return 0;
	if (off < B535_IPF_OFF)
		return 0;
	off -= B535_IPF_OFF;
	if (off >= B535_IPF_LEN || len > B535_IPF_LEN - off)
		return 0;
	return 1;
}
