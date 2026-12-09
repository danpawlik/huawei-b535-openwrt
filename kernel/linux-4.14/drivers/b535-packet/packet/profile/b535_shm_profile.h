#ifndef B535_SHM_PROFILE_H
#define B535_SHM_PROFILE_H
/*
 * B535-only shared-window correction for the isolated IPF/PSAM copies.
 *
 * The ME919 product header computes SHM_OFFSET_ICC as
 * SHM_OFFSET_TENCILICA_MULT_BAND + SHM_SIZE_TENCILICA_MULT_BAND (0x2A000).
 * Stock B535 ipf_init uses ICC at 0x22A000, so the IPF slot is
 * 0x22A000 + SHM_SIZE_ICC (0x61800) = 0x28B800, length SHM_SIZE_IPF 0x10000.
 *
 * This header is included only by those copies, after bsp_shared_ddr.h.
 * It does not edit that header, product_config_drv.h, or any other product.
 * NAND, WiFi, and the published g_mem_ctrl window (phys 0xA6180000,
 * size 0x380000) are unchanged. No second DDR reservation is added.
 * Later shared-slot macros stay at their ME919 values in every translation
 * unit that does not include this file.
 */
#undef SHM_OFFSET_ICC
#define SHM_OFFSET_ICC 0x22A000u

int b535_shm_published(void);
int b535_shm_span_ok(unsigned long virt, unsigned long len);
int b535_ipf_slot_ok(unsigned long virt, unsigned long len);
int b535_phys_span_ok(unsigned long phys, unsigned long len);
#endif
